// net-boot-pi: gets an address over a USB network adapter or a Wi-Fi stick, asks a computer in the network for a system, checks it, and starts it from the memory. All that it
// does stands on the monitor. It keeps the system on the card, in a partition of its own, and from then on starts that one, until somebody wants a factory reset. The files on
// the card are only read.
#include "loader.h"
#include "door-task.h"
#include "kept.h"
#include "sha256.h"
#include "wifi.h"
#include <SDCard/emmc.h>
#include <circle/actled.h>
#include <circle/bcmpropertytags.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/gpiopin.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/memory.h>
#include <circle/net/dnsclient.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/netdevice.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/usb/usbdevice.h>
#include <circle/usb/usbfunction.h>
#include <circle/usb/usbhcidevice.h>
#include <fatfs/ff.h>
#include <monocypher-ed25519.h>
#include <string.h>

enum { FIRST_BYTE = 3500, SILENT = 8000, LOST = 120000, AGAIN = 10, AGAIN_LATER = 60 };                   // ms, ms, ms, s, s. FIRST_BYTE: Circle sends a request at 0, 1 and 3 s
static struct settings settings;
static CNetSubSystem *net, *wired;                             // net: the one that is used now
static bool air;                                               // it is the Wi-Fi stick
static CSerialDevice *port;

uint32_t now(void) { return (uint32_t)(CTimer::GetClockTicks64() / 1000); }

// ---- what the serial port gets, and the last line of the drivers for the monitor

static char driver_line[100];
static volatile bool driver_new;

void say(const char *format, ...)
{
    char line[300];
    va_list a;
    va_start(a, format);
    int n = text(line, sizeof line, "[%4u.%u] ", now() / 1000, now() / 100 % 10);
    n += text_list(line + n, sizeof line - (size_t)n - 2, format, a);
    va_end(a);
    line[n++] = '\r';
    line[n++] = '\n';
    port->Write(line, (size_t)n);
}

class Drivers : public CDevice                                 // Circle's own messages, whole lines with colours for a terminal
{
public:
    int Write(const void *from, size_t n) override
    {
        const char *s = (const char *)from;
        size_t used = 0;
        for (size_t i = 0; i < n; i++) {
            if (s[i] == 27) while (i + 1 < n && s[i] != 'm') i++;
            else if (s[i] >= ' ' && used < sizeof driver_line - 1) driver_line[used++] = s[i];
        }
        driver_line[used] = 0;
        driver_new = true;
        port->Write(driver_line, used);
        port->Write("\r\n", 2);
        return (int)n;
    }
};

static void panic(void)                                        // a fault in the loader itself. Circle stops everything after this, and so the watchdog bites
{
    show_note(FAILED, "The loader itself has a fault: %s", driver_line);
}

// ---- time for the others. The main task says that it lives by coming here; if it hangs anywhere for two minutes, the watchdog starts the board again

static volatile uint32_t alive;

void rest(unsigned ms)
{
    alive = now();
    if (driver_new) driver_new = false, show_driver(driver_line);
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}

class Guard : public CTask
{
public:
    Guard(void) { SetName("guard"); }
    void Run(void) override
    {
        for (;; CScheduler::Get()->MsSleep(1000))
            if (now() - alive < LOST) start_fed();
    }
};

// ---- USB

static volatile bool usb_looked, usb_dead;
static char stranger[60];                                      // something is in the socket that no driver knows

CUSBFunction *OwnUSBDevice(CUSBFunction *f, const char *name)
{
    if (CUSBFunction *stick = wifi_stick(f, name)) return stick;
    const TUSBDeviceDescriptor *d = f->GetDevice()->GetDeviceDescriptor();
    if (d) text(stranger, sizeof stranger, "%04x:%04x, %s", d->idVendor, d->idProduct, name);
    return NULL;
}

class Ports : public CTask
{
public:
    Ports(void) { SetName("usb"); }
    void Run(void) override
    {
        start_usb = true;
        CUSBHCIDevice usb(CInterruptSystem::Get(), CTimer::Get(), TRUE);
        if (!usb.Initialize()) {
            usb_dead = true;
            for (;;) CScheduler::Get()->MsSleep(1000);         // and not return: that would take the driver apart
        }
        for (;; CScheduler::Get()->MsSleep(50)) {
            usb.UpdatePlugAndPlay();
            usb_looked = true;
        }
    }
};

static bool with_cable(void) { return CNetDevice::GetNetDevice(NetDeviceTypeEthernet); }
static bool adapter(void) { return air ? wifi_plugged() : with_cable(); }
static bool cable(void)                                        // or in the Wi-Fi: there it may be away for a moment, when the keys change
{
    static uint32_t last;
    static bool was;
    if (!adapter() || !net) return was = false;
    if (net->GetNetDeviceLayer()->IsRunning()) return last = now(), was = true;
    return was = was && air && now() - last < 3000;
}

// ---- the files on the card: only boot.txt and rt2870.bin, only once, and only for reading

static CEMMCDevice *card_there;

static bool card_settings(void)                                // and the program for the Wi-Fi stick
{
    static CEMMCDevice card(CInterruptSystem::Get(), CTimer::Get());
    static FATFS files;
    static char all[4096];
    FIL f;
    UINT n = 0;
    if (!card.Initialize()) return false;
    card_there = &card;
    if (f_mount(&files, "SD:", 1) != FR_OK || f_open(&f, "SD:/boot.txt", FA_READ) != FR_OK) return false;
    const bool ok = f_read(&f, all, sizeof all, &n) == FR_OK;
    const UINT length = n;
    f_close(&f);
    if (f_open(&f, "SD:/firmware/rt2870.bin", FA_READ) == FR_OK) {
        static char program[8192];
        if (f_size(&f) == sizeof program && f_read(&f, program, sizeof program, &n) == FR_OK && n == sizeof program) wifi_program = program;
        f_close(&f);
    }
    f_mount(NULL, "SD:", 0);
    if (ok) settings_read(&settings, all, length);
    memset(all, 0, sizeof all);
    return ok;
}

// ---- one try. Every step ends with NULL, or with what is wrong. A cable that comes out ends each of them

static char trouble[160];
#define WRONG(...) (text(trouble, sizeof trouble, __VA_ARGS__), (const char *)trouble)
static const char cable_out[] = "The cable or the adapter came out.", air_out[] = "The Wi-Fi is gone, or the stick came out.";
#define pulled (air ? air_out : cable_out)

static const char *get_into_wifi(void)
{
    const char *const name = settings.wifi_name, *wrong;
    show_name(CABLE, "WI-FI");
    show(ADAPTER, WORKS, "%s", "Wi-Fi stick, starts");
    if (!*name) {
        show(ADAPTER, DONE, "%s", "Wi-Fi stick 148f:3070");
        show(CABLE, FAILED, "%s", "no wifi_name in boot.txt");
        return "NO WI-FI NAME. Put the card into a computer, and write wifi_name and wifi_password into boot.txt.";
    }
    if ((wrong = wifi_start(&settings))) return show(ADAPTER, FAILED, "%s", "Wi-Fi stick"), wrong;
    net = wifi_net();
    show(ADAPTER, DONE, "%s", "Wi-Fi stick 148f:3070");
    show(CABLE, WORKS, "looks for %s", name);
    for (uint32_t since = now(); !cable(); rest(50)) {
        if (!adapter()) return pulled;
        const struct wifi w = wifi_now();
        if (w.dead) return show(ADAPTER, FAILED, "%s", "Wi-Fi stick"), "The Wi-Fi stick answers no more. Pull it out and plug it in again.";
        if (w.refused) {
            show(CABLE, FAILED, "%s: refused", name);
            show_note(FAILED, "WRONG PASSWORD? The network does not take wifi_password in boot.txt. It keeps trying.");
        } else if (w.seen && w.wpa2 <= 0) {
            show(CABLE, FAILED, "%s: does not fit", name);
            show_note(FAILED, "%s It keeps trying.", !w.wpa2 ? "This network has no WPA2." : w.wpa2 == -1 ? "This network has no WPA2 with AES (CCMP) alone."
                                                                                                          : "This network requires protected frames (PMF, WPA3).");
        } else if (w.seen) {
            show(CABLE, WORKS, "joins %s", name);
            if (now() - since > 5000) show_note(WORKS, "%s", "");
        } else if (now() - since > 15000) {
            show(CABLE, FAILED, "%s: not found", name);
            if (*settings.wifi_password) show_note(FAILED, "NETWORK NOT FOUND. Is the name in boot.txt exact? Is it on, near, and 2.4 GHz? It keeps looking.");
            else show_note(FAILED, "NOT FOUND, or it wants a password: boot.txt has no wifi_password. It keeps looking.");
        }
    }
    const int dbm = wifi_now().dbm;
    if (dbm) show(CABLE, DONE, "%s, %d dBm", name, dbm);
    else show(CABLE, DONE, "%s", name);
    return NULL;
}

static const char *get_connected(void)
{
    show(ADAPTER, WORKS, "looks at the USB socket");
    for (uint32_t since = now(); !(air = !with_cable() && wifi_plugged()) && !with_cable(); rest(50)) {
        if (usb_dead) return "The USB socket does not work.";
        if (!usb_looked || now() - since < 3000) continue;
        if (*stranger) {
            show(ADAPTER, FAILED, "unknown: %s", stranger);
            show_note(FAILED, "No driver here knows this USB device. Try another network adapter; it goes on by itself.");
        } else {
            show(ADAPTER, FAILED, "none");
            show_note(FAILED, "NO ADAPTER. Plug a USB network adapter or a Wi-Fi stick into the Pi; it goes on by itself.");
        }
    }
    *stranger = 0;
    if (air) {
        const char *wrong = get_into_wifi();
        if (wrong) return wrong;
    } else {
    show_name(CABLE, "CABLE");
    net = wired;
    for (uint32_t since = now(); !net->GetNetDeviceLayer()->GetMACAddress() && now() - since < 2000; ) rest(20);
    CString mac;
    if (const CMACAddress *m = net->GetNetDeviceLayer()->GetMACAddress()) m->Format(&mac);
    show(ADAPTER, DONE, "%s", (const char *)mac);

    show(CABLE, WORKS, "waits for the network (about 3 s)");  // so long the adapter needs with the switch. The driver takes silence for a cable after 5 s
    for (uint32_t since = now(); !cable(); rest(50)) {
        if (!adapter()) return pulled;
        if (now() - since < 6000) continue;
        show(CABLE, FAILED, "not connected");
        show_note(FAILED, "NO CABLE. Plug a network cable into the adapter; it goes on by itself.");
    }
    show(CABLE, DONE, "connected");
    }

    show(ADDRESS, WORKS, "asks the network (DHCP)");
    show_note(WORKS, "%s", "");
    for (uint32_t since = now(); !net->IsRunning() || net->GetConfig()->GetIPAddress()->IsNull(); rest(50)) {
        if (!cable()) return pulled;
        if (now() - since < 12000) continue;
        show(ADDRESS, FAILED, "no answer for %u s", (now() - since) / 1000);
        show_note(FAILED, "NO ADDRESS. Nobody in this network gives one (DHCP). It keeps asking.");
    }
    CString ip;
    net->GetConfig()->GetIPAddress()->Format(&ip);
    show(ADDRESS, DONE, "%s", (const char *)ip);
    return NULL;
}

// GET /SYSTEM/WHAT, of "exact" bytes, or 0: until it ends. The answer goes to "to", which has room for a whole packet behind "most". n: how much has come. "sum" and the percents only for a large one.
// On the real board it happened that a connection opened and nothing more of it arrived, and that the next one worked. So the first two of three turns do not wait long
static const char *fetch(const char *what, char *to, size_t most, size_t exact, size_t *n, struct sha256 *sum, uint64_t before, uint64_t all, int turn = 1)
{
    static char head[2048 + FRAME_BUFFER_SIZE];
    static CIPAddress address;                                 // the next turns take it from the first
    CDNSClient names(net);
    const auto again = [&] {
        show_note(WORKS, "NO ANSWER. It asks again (%d of 3) for the %s.", turn + 1, what);
        return fetch(what, to, most, exact, n, sum, before, all, turn + 1);
    };
    *n = 0;
    if (turn == 1 && !names.Resolve(settings.host, &address)) return WRONG("Nobody in this network knows the name %s.", settings.host);
    CSocket s(net, IPPROTO_TCP);
    if (s.Connect(address, (u16)settings.port) < 0)               // the server was there for the first turn, so a second one that does not open is not the end
        return !cable() ? pulled : turn == 2 ? again() : WRONG("NO SERVER. Nobody answers at %s:%u.", settings.host, settings.port);
    const int asks = text(head, sizeof head, "GET /%s/%s HTTP/1.0\r\nHost: %s\r\n\r\n", settings.system, what, settings.host);
    s.SetOptionSendTimeout(SILENT * 1000);
    if (s.Send(head, (unsigned)asks, 0) != asks) return WRONG("The server at %s does not listen.", settings.host);

    size_t got = 0;
    bool body = false;
    int percent = -1;
    uint32_t last = now(), begin = last, shown = 0;
    while (!body || !exact || *n < exact) {
        const int came = s.Receive(body ? to + *n : head + got, FRAME_BUFFER_SIZE, MSG_DONTWAIT);
        if (came < 0) break;                                   // the other side has ended it: after all, or too early
        if (!came) {
            if (!cable()) return pulled;
            const bool early = !got && turn < 3;               // the third one is patient: the server may only be slow
            if (now() - last > (early ? FIRST_BYTE : air ? SILENT + 6000 : SILENT)) {
                s.Abort();                                     // otherwise the request goes out for two more minutes, and all of the answer may still come, for nobody
                if (early) return again();
                return WRONG("The server has stopped sending after %u KB of the %s.", (unsigned)(*n >> 10), what);
            }
            rest(0);
            continue;
        }
        last = now();
        size_t fresh = (size_t)came;
        if (!body) {
            got += fresh;
            char *end = NULL;
            for (size_t i = 0; i + 4 <= got && !end; i++)
                if (!memcmp(head + i, "\r\n\r\n", 4)) end = head + i + 4;
            if (!end) {
                if (got > 2048) return WRONG("What answers at %s:%u is no net-boot server.", settings.host, settings.port);
                continue;
            }
            if (got < 12 || memcmp(head, "HTTP/1.", 7)) return WRONG("What answers at %s:%u is no net-boot server.", settings.host, settings.port);
            if (!memcmp(head + 9, "404", 3)) return WRONG("The server has no system called \"%s\" (%s).", settings.system, what);
            if (memcmp(head + 9, "200", 3)) return WRONG("The server says %c%c%c instead of sending the %s.", head[9], head[10], head[11], what);
            body = true;
            show_note(WORKS, "%s", "");
            fresh = (size_t)(head + got - end);
            if (fresh > most) return WRONG("The %s is longer than the plan says.", what);
            memcpy(to, end, fresh);
        }
        if (sum) sha256_more(sum, to + *n, fresh);
        *n += fresh;
        if (*n > most) return WRONG("The %s is longer than the plan says.", what);
        if (all && now() - shown >= 100) {
            shown = now();
            percent = (int)((before + *n) * 100 / all);
            show_part(percent);
            show(DOWNLOAD, WORKS, "%s %d%%, %u KB/s", what, percent, (unsigned)(*n / (now() - begin + 1)));
        }
        rest(0);
    }
    if (!body) return cable() ? WRONG("The server at %s:%u has hung up.", settings.host, settings.port) : pulled;
    if (exact && *n < exact) return cable() ? WRONG("CUT OFF: only %u of %u bytes of the %s have come.", (unsigned)*n, (unsigned)exact, what) : pulled;
    return NULL;
}

// ---- a system, wherever it is from: may it start, where does it go, and off it goes

static struct keeper keeper;
static bool card_busy;                                         // the main task reads or writes a system just now
static bool from_the_card, kept_now;                           // the one that starts

static const char *trusted(const struct plan *plan, const char *paper)          // NULL, or why not
{
    if (strcmp(plan->system, settings.system)) return "another system";
    if (!settings.has_key) return NULL;
    if (!plan->is_signed) return "not signed";
    return crypto_ed25519_check(plan->signature, settings.key, (const uint8_t *)paper, plan->is_signed) ? "wrong signature" : NULL;
}

// The tree and the root first, the kernel behind them: a Linux needs more room behind itself than its file says
static const int order[] = { TREE, ROOT, KERNEL };
static const char *lay_out(const struct plan *plan, char *place[PIECES], size_t *behind)             // behind: the room from the kernel on
{
    size_t room, at = 0;
    char *const begin = start_room(&room);
    if (!begin) return "There is not enough memory.";
    for (int i : order) {
        const size_t line = i == KERNEL ? 2 << 20 : 4096;
        at = (at + line - 1) & ~(line - 1);
        place[i] = begin + at;
        at += plan->piece[i].size ? plan->piece[i].size + 2 * FRAME_BUFFER_SIZE : 0;
    }
    if (at > room) return WRONG("%s needs %u MB of memory, and there are %u.", plan->system, (unsigned)(at >> 20), (unsigned)(room >> 20));
    *behind = room - (size_t)(place[KERNEL] - begin);
    return NULL;
}

static const char *start_it(const struct plan *plan, char *const place[PIECES], size_t behind)       // comes back only if it does not fit
{
    const char *wrong;
    if ((wrong = start_fits(plan, place[KERNEL], behind))) return show(CHECK, FAILED, "%s", "does not fit"), WRONG("REFUSED: %s.", wrong);
    if (plan->linux_system) {
        static char words[WORDS_LONGEST + 200];
        size_t used = (size_t)text(words, sizeof words, "%s", plan->words);
        if (!strstr(words, "bcm2708_fb.fbwidth=")) used += (size_t)text(words + used, sizeof words - used, " bcm2708_fb.fbwidth=%d bcm2708_fb.fbheight=%d", show_width, show_height);
        const struct tree_values v = { (uint32_t)CMemorySystem::Get()->GetMemSize(), plan->piece[ROOT].size ? (uint32_t)(uintptr_t)place[ROOT] : 0,
                                       plan->piece[ROOT].size ? (uint32_t)(uintptr_t)place[ROOT] + plan->piece[ROOT].size : 0, words };
        if ((wrong = tree_fill((uint8_t *)place[TREE], plan->piece[TREE].size, &v))) return show(CHECK, FAILED, "%s", "device tree"), WRONG("REFUSED: %s.", wrong);
    }
    static struct note note;
    memset(&note, 0, sizeof note);
    note.first = keeper.card.first;
    note.number = keeper.newest;
    note.has_key = settings.has_key;
    memcpy(note.key, settings.key, sizeof note.key);
    memcpy(note.sum, plan->piece[KERNEL].sum, sizeof note.sum);
    note.from_card = from_the_card;
    note.kept = kept_now || from_the_card;
    memcpy(note.system, plan->system, sizeof plan->system);
    memcpy(note.version, plan->version, sizeof plan->version);
    note_close(&note);
    const uint8_t *s = note.sum;
    show(CHECK, DONE, "%s", settings.has_key ? "SHA-256 and signature are right" : "SHA-256 is right, no signature");
    show(START, WORKS, "%s", plan->system);
    show_note(settings.has_key ? DONE : WORKS, "FROM THE %s, checksum %02x%02x%02x%02x%s%s. %s%s", from_the_card ? "CARD" : "SERVER", s[0], s[1], s[2], s[3], *plan->version ? ", version " : "",
              plan->version, settings.has_key ? "" : "No key in boot.txt: anybody in this network could have sent this. ",
              plan->watchdog ? "If it hangs, this loader comes back after 15 s." : "If it hangs, pull the plug.");
    rest(1500);                                                // for a person to read it
    card_busy = true;                                          // and no order gets in between any more
    start_go(plan, place[KERNEL], (uintptr_t)place[TREE] * plan->linux_system, &note);
}

// ---- the system that is kept on the card

static void card_part(int percent)
{
    static uint32_t last;
    static int was;
    if (now() - last >= 200 && percent != was) last = now(), show(CARD, WORKS, from_the_card ? "reads it, %d%%" : "keeps it, %d%%", was = percent);
    rest(0);
}

static void card_look(void)                                    // is there a place, and what is in it
{
    keeper.card = { card_there, door_card_read, door_card_write, 0 };
    if (!settings.keep) return show(CARD, WORKS, "%s", "keep = no in boot.txt");
    if (!keep_find(&keeper.card, card_there->GetSize() / SECTOR)) return show(CARD, WORKS, "%s", "has no place to keep a system");
    kept_look(&keeper);
    const int newest = kept_next(&keeper, -1);
    if (newest >= 0) show(CARD, WORKS, "keeps %s", keeper.slot[newest].plan.system);
    else show(CARD, WORKS, "%s", "keeps no system yet");
}

static const char *forget(void)                                // for a factory reset
{
    if (card_busy) return "busy with the card just now, try again";
    if (!keeper.card.first) return NULL;                       // nothing is kept, and the server is asked anyway
    kept_look(&keeper);
    if (keeper.marked && !keep_forget(&keeper.card, keeper.newest)) return "the card does not take it, nothing is forgotten";
    kept_look(&keeper);
    return NULL;
}

// The button of the HAT, held for 3 s from the start on, and then let go. A pin that is always low is no person: whatever is wrong there must not cost the system at each start
static void button_reset(void)
{
    if (kept_next(&keeper, -1) < 0) return;                    // there is nothing to forget
    CGPIOPin button(START_BUTTON, GPIOModeInputPullUp);
    rest(20);
    const uint32_t since = now();
    uint32_t held = 0;
    for (; button.Read() == LOW && held < 10000; rest(20), held = now() - since) {
        if (held < 3000) show_note(WORKS, "BUTTON. Hold it for a FACTORY RESET: %u", 3 - held / 1000);
        else show_note(WORKS, "%s", "LET GO NOW, and it is a FACTORY RESET. After 10 s it does not count any more.");
    }
    if (held >= 10000) say("button: GPIO %u is always low, so it does not count", START_BUTTON);
    else if (held >= 3000) {
        const char *wrong = forget();
        if (wrong) show(CARD, FAILED, "%s", "not forgotten"), show_note(FAILED, "FACTORY RESET did not work: %s.", wrong);
        else show(CARD, DONE, "%s", "forgotten"), show_note(DONE, "FACTORY RESET. It gets the system anew from the server.");
        rest(1500);
    }
    show_note(WORKS, "%s", "");
}

static void from_card(void)                                    // comes back only if there is nothing that can start
{
    for (int i = kept_next(&keeper, -1), next; i >= 0; i = next) {
        next = kept_next(&keeper, i);
        struct slot *const s = &keeper.slot[i];
        char *place[PIECES] = { };
        size_t behind;
        const char *wrong = trusted(&s->plan, s->paper);
        if (wrong) {                                           // whole, but not for this boot.txt. It keeps its slot: the settings may come back
            show(CARD, FAILED, "keeps %s: %s", s->plan.system, wrong);
            continue;
        }
        wrong = lay_out(&s->plan, place, &behind);
        from_the_card = card_busy = true;
        if (!wrong) wrong = kept_read(&keeper, i, place, card_part);
        card_busy = false;
        if (!wrong) {
            show(CARD, DONE, "keeps %s", s->plan.system);
            wrong = start_it(&s->plan, place, behind);
        }
        from_the_card = false;
        const uint32_t number = s->number;
        s->number = 0;                                         // it does not count any more, and the next new one goes there
        show(CARD, FAILED, "%s", "does not count");
        show_note(FAILED, "The system on the card (number %u) does not start: %s.", number, wrong);
        rest(2000);
    }
}

static void keep(const struct plan *plan, const char *paper, size_t n, char *const place[PIECES])     // a system starts, whether this works or not
{
    uint8_t id[8];
    if (!keeper.card.first) return;
    if (plan_on_trial(plan)) return show(CARD, DONE, "%s", "on trial: not kept");       // it goes away by itself, and what is kept has to be good
    card_busy = true;
    const uint32_t since = now();
    const char *wrong = door_random(id, sizeof id) ? kept_write(&keeper, paper, n, plan, place, id, card_part) : "the chip gives no random numbers";
    card_busy = false;
    if (wrong) {
        show(CARD, FAILED, "%s", "not kept");
        show_note(FAILED, "NOT KEPT on the card: %s. It starts all the same.", wrong);
        return rest(2000);
    }
    kept_now = true;
    show(CARD, DONE, "keeps %s", plan->system);
    say("card: number %u is on it and was read back, %u ms", keeper.slot[kept_next(&keeper, -1)].number, now() - since);
}

// ---- orders over the network, as long as the loader waits for something

static int door_state(char *to, size_t size)
{
    const int i = kept_next(&keeper, -1);
    return text(to, size, "state loader\nsystem %s\nversion %s\nfrom server\nkept %s\nloader " VERSION "\n", settings.system, i >= 0 && *keeper.slot[i].plan.version ? keeper.slot[i].plan.version : "-",
                i >= 0 ? "yes" : "no");
}

static void door(CNetSubSystem *n)                             // one for each network
{
    static struct door_host host;
    static CNetSubSystem *has[2];
    CNetSubSystem **const one = &has[air];
    if (*one) return;
    host = { settings.has_key, { }, door_state, forget, [] { reboot(); } };
    memcpy(host.key, settings.key, sizeof host.key);
    new Door(*one = n, &host);
}

static const char *try_it(void)                                // the server. Comes back only if it did not work
{
    static struct plan plan;
    static char paper[PLAN_LONGEST + 1 + FRAME_BUFFER_SIZE];
    const char *wrong;
    size_t n, paper_n, behind;
    show_again();
    if ((wrong = get_connected())) return wrong;
    door(net);

    show(SERVER, WORKS, "%s:%u", settings.host, settings.port);
    if (!*settings.host || !*settings.system) return "boot.txt on the card has no server or no system. Put the card into a computer and write them there.";
    if ((wrong = fetch("plan", paper, PLAN_LONGEST, 0, &paper_n, NULL, 0, 0))) return show(SERVER, FAILED, "%s:%u", settings.host, settings.port), wrong;
    if ((wrong = plan_read(&plan, paper, paper_n))) return show(SERVER, FAILED, "%s", "a bad plan"), WRONG("The server sends no good plan: %s.", wrong);
    if ((wrong = trusted(&plan, paper))) {
        show(SERVER, FAILED, "%s", wrong);
        if (strcmp(plan.system, settings.system)) return WRONG("The plan is for \"%s\", and boot.txt wants \"%s\".", plan.system, settings.system);
        if (!plan.is_signed) return "REFUSED. The plan is not signed, and boot.txt has a key.";
        return "REFUSED. The key in boot.txt has not signed this plan. Somebody else may have sent it.";
    }
    show(SERVER, DONE, "%s has %s", settings.host, plan.system);

    char *place[PIECES] = { };
    uint64_t all = 0;
    if ((wrong = lay_out(&plan, place, &behind))) return wrong;
    for (int i : order) all += plan.piece[i].size;

    uint64_t before = 0;
    const uint32_t since = now();
    uint8_t sums[PIECES][32];
    for (int i : order) {
        const size_t size = plan.piece[i].size;
        if (!size) continue;
        struct sha256 sum;
        sha256_begin(&sum);
        if ((wrong = fetch(piece_name[i], place[i], size, size, &n, &sum, before, all))) return show(DOWNLOAD, FAILED, "%d%%", (int)((before + n) * 100 / all)), wrong;
        sha256_end(&sum, sums[i]);
        before += size;
    }
    show_part(100);
    const uint32_t took = now() - since;
    show(DOWNLOAD, DONE, "%u KB in %u.%u s", (unsigned)(all >> 10), took / 1000, took / 100 % 10);
    say("download: %u bytes in %u ms, %u KB/s", (unsigned)all, took, (unsigned)(all / (took + 1)));

    show(CHECK, WORKS, "%s", "SHA-256");
    for (int i = 0; i < PIECES; i++)
        if (plan.piece[i].size && memcmp(sums[i], plan.piece[i].sum, 32))
            return show(CHECK, FAILED, "wrong: %s", piece_name[i]), WRONG("REFUSED. The %s is not what the plan says (SHA-256). It was damaged or changed on the way.", piece_name[i]);
    keep(&plan, paper, paper_n, place);
    return start_it(&plan, place, behind);
}

static void again_later(const struct before *b, bool ask)      // so that somebody can read it, and a system that always hangs does not go round and round
{
    for (int s = b->times <= 3 ? AGAIN : AGAIN_LATER; s; s--) {
        show_note(FAILED, "BACK AGAIN. \"%s\" was started and has ended or hung (%u times). %s in %d s.", b->system, b->times, ask ? "It asks the server" : "Next try", s);
        rest(1000);
    }
}

#ifdef CARD_UPGRADE
#include "card-upgrade.h"
#endif

int main(void)
{
    CActLED led;
    CKernelOptions options;
    CDeviceNameService names;
    CInterruptSystem interrupts;
    static CSerialDevice serial(&interrupts);
    CExceptionHandler exceptions;
    CTimer timer(&interrupts);
    CLogger logger(LogNotice);
    CScheduler scheduler;
    static Drivers drivers;
    port = &serial;
    if (!serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;
    serial.SetOptions(0);
    logger.Initialize(&drivers);
    logger.RegisterPanicHandler(panic);
    alive = now();
    start_fed();
    const struct before before = start_before();
    say("net-boot-pi " VERSION " on a %s, %u MB", CMachineInfo::Get()->GetMachineName(), (unsigned)(CMemorySystem::Get()->GetMemSize() >> 20));
    const bool screen = show_start();
    if (!screen) say("there is no monitor: the firmware gives no memory for a picture");
    say("screen: %dx%d", show_width, show_height);
    new Guard;
    if (*before.system) say("before this start \"%s\" was started %u times, and has not said that it arrived", before.system, before.times);

    if (!card_settings()) {
        show(SERVER, FAILED, "%s", "boot.txt");
        for (;; rest(500)) show_note(FAILED, "The file boot.txt on the card cannot be read. Look at the card with a computer.");
    }
    if (*settings.wrong) {
        show(SERVER, FAILED, "%s", "boot.txt");
        for (;; rest(500)) show_note(FAILED, "boot.txt on the card has a mistake in %s. Mend it with a computer.", settings.wrong);
    }
#ifdef CARD_UPGRADE
    if (settings.slow_usb) options.SetUSBFullSpeed();
    new Ports;
    net = wired = new CNetSubSystem(0, 0, 0, 0, "net-boot-pi", NetDeviceTypeEthernet);
    if (net->Initialize(FALSE)) upgrade::run();
    for (;; rest(500)) show_note(FAILED, "The network does not start.");
#endif
    card_look();
    button_reset();
    // Three starts in a row, and it never said that it had arrived: the server may have a better one by now
    const bool ask = before.times >= 3 && kept_next(&keeper, -1) >= 0;
    if (ask) show(CARD, FAILED, "%s", "not used: 3 failed starts");
    if (*before.system) again_later(&before, ask);
    if (!ask) from_card();
    if (settings.slow_usb) options.SetUSBFullSpeed();
    new Ports;
    net = wired = new CNetSubSystem(0, 0, 0, 0, "net-boot-pi", NetDeviceTypeEthernet);
    if (!net->Initialize(FALSE))
        for (;; rest(500)) show_note(FAILED, "The network does not start.");

    for (int round = 1;; round++) {
        show_note(WORKS, "%s", "");
        const char *wrong = try_it();
        const bool out = wrong == pulled;
        if (out) show(cable() ? ADDRESS : adapter() ? CABLE : ADAPTER, FAILED, "%s", "came out");
        for (int s = out ? 2 : AGAIN; s; s--) {
            show_note(FAILED, "%s Next try in %d s.", wrong, s);
            rest(1000);
        }
        if (ask && round % 3 == 0) from_card();                // better than nothing: the server does not answer either
    }
}
