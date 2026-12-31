#include "base.h"
#include "plan.h"
#include <SDCard/emmc.h>
#include <arrived.h>
#include <circle/actled.h>
#include <circle/bcm2835.h>
#include <circle/bcmpropertytags.h>
#include <circle/bcmrandom.h>
#include <circle/bcmwatchdog.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/gpiopin.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/memio.h>
#include <circle/netdevice.h>
#include <circle/serial.h>
#include <circle/spinlock.h>
#include <circle/startup.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/usb/usbdevice.h>
#include <circle/usb/usbfunction.h>
#include <circle/usb/usbhcidevice.h>
#include <fatfs/ff.h>
#include <string.h>

enum { BUTTON_PIN = 17, SURE = 20, HOLD = 3000 };              // that of the ReSpeaker 2-Mics HAT, to ground. ms that it has to stay the same; ms until the restart
enum { EACH_PICTURE = 200, EACH_LOOK = 2000, STUCK = 30000, WATCHDOG = 15 };                    // ms; the last one s
enum { ANSWER = 5000, NEW_HERE = 120000 };                     // ms: black has to answer an order to install; an app that was just installed has to get to the broker

static struct settings settings;
static CNetSubSystem *net;
static CSerialDevice *port;
static u64 zero;                                               // the clock of the chip at our start

uint32_t now(void) { return (uint32_t)((CTimer::GetClockTicks64() - zero) / 1000); }

// ---- the black box, and the log that goes into it. It lies between the pieces of the loader (up to 0x62000) and the program (from 0x80000). A restart leaves the memory as it is

static uintptr place = 0x62000;
static struct box *box;
static struct box last;                                        // what the start before has left, taken out before ours goes in
static bool noted;                                             // there was a good note in it
static uint32_t run, lines;
static CSpinLock lock;                                         // a driver may say something in an interrupt

static void keep(const void *what, size_t n) { CleanAndInvalidateDataCacheRange((u32)(uintptr)what, (u32)n); }           // what is still in the cache is gone after a restart

static void note(enum left how, const char *words)
{
    note_write(&box->note, run, how, now() / 1000, app_name, VERSION, words);
    keep(&box->note, sizeof box->note);
}

static void box_open(void)
{
    box = (struct box *)place;
    memcpy(&last, box, sizeof last);
    noted = note_good(&last.note);
    run = noted ? last.note.run + 1 : CBcmRandomNumberGenerator().GetNumber();                 // what is left of an older run must not look like ours
    note(LEFT_RUNNING, "");
    memset(box->lines, 0, sizeof box->lines);
    keep(box->lines, sizeof box->lines);
}

static void out(char *line, size_t n)                          // with room for two more
{
    lock.Acquire();
    struct line *l = &box->lines[lines % BOX_LINES];
    line_write(l, run, lines++, line, n);
    keep(l, sizeof *l);
    lock.Release();
    line[n++] = '\r';
    line[n++] = '\n';
    port->Write(line, n);
}

void say(const char *format, ...)
{
    char line[300];
    const uint32_t ms = now();
    va_list a;
    va_start(a, format);
    size_t n = (size_t)text(line, sizeof line - 2, "[%4u.%u] ", ms / 1000, ms / 100 % 10);
    n += (size_t)text_list(line + n, sizeof line - n - 2, format, a);
    va_end(a);
    out(line, n);
}

static char driver_line[160];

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
        say("%s", driver_line);
        return (int)n;
    }
};

static void panic(void)                                        // Circle has found a fault, and would stop here for good. The last line says which
{
    static bool twice;
    if (twice) reboot();
    twice = true;
    note(LEFT_CRASH, driver_line);
    screen(13, 0, COLUMNS, RED, "CRASH. It restarts by itself");
    screen(14, 0, COLUMNS, RED, "%s", driver_line);
    screen(15, 0, COLUMNS, RED, "%s", strlen(driver_line) > COLUMNS ? driver_line + COLUMNS : "");
    CTimer::SimpleMsDelay(3000);
    reboot();
}

void restart(enum left how, const char *words)
{
    say("restart: %s", words);
    screen(13, 0, COLUMNS, TITLE, "RESTART: %s", words);
    broker_bye();
    note(how, words);
    let_others(50);                                            // for the serial port
    reboot();
}

// ---- why have we started, and is the supply strong enough? What the firmware says

static char started[BROKER_TEXT], power[80] = "good";

static bool firmware(u32 tag, u32 *value)                      // false: it does not know this question
{
    CBcmPropertyTags tags;
    TPropertyTagSimple t;
    t.nValue = *value;
    if (!tags.GetTag(tag, &t, sizeof t, 0)) return false;      // 0, as Linux does it. With 4, an unknown question looks as if it were answered
    *value = t.nValue;
    return true;
}

static unsigned lost_starts(void)                              // the loader counts how often it has started something since the last one said that it arrived. Its mark is that of ../net-boot-pi/src/start.cpp
{
    struct { char what[8]; struct { char system[NAME_LONGEST + 1]; unsigned times; } was; uint32_t sum; } mark;
    memcpy(&mark, (const void *)0x61000, sizeof mark);         // net_boot_arrived() wipes it out
    return !memcmp(mark.what, "NETBOOT", 8) && mark.sum == box_sum(&mark, sizeof mark - sizeof mark.sum) && mark.was.times ? mark.was.times - 1 : 0;
}

static void look_at_start(void)
{
    enum { GET_RSTS = 0x00040011 };                            // the register loses its bits when somebody reads it, and the firmware is the first to do so. It keeps what it has read
    u32 chip = 0, weak = 0;
    const u32 bare = read32(ARM_PM_RSTS);
    const bool says = firmware(GET_RSTS, &chip), knows = firmware(PROPTAG_GET_THROTTLED, &weak);
    char kept[20], rest[20];
    text(kept, sizeof kept, says ? "%x" : "no answer", chip);
    text(rest, sizeof rest, knows ? "%x" : "no answer", weak);
    const unsigned lost = lost_starts();
    const size_t n = !lost ? 0 : (size_t)text(started, sizeof started, "watchdog: %u start%s failed. Before: ", lost, lost == 1 ? "" : "s");      // of something that has left no note
    why(started + n, sizeof started - n, noted ? &last.note : NULL, says || bare, says ? chip : bare);
    say("started by: %s", started);
    say("the chip says: reset %s, now %x, under-voltage %s", kept, bare, rest);
    broker_fact("started", "%s", started);
    broker_fact("started/chip", "reset %s, now %x, under-voltage %s", kept, bare, rest);
}

static void look_at_power(void)                                // the firmware remembers each dip until it is asked, so none gets lost between two questions
{
    enum { WEAK_NOW = 1, WAS_WEAK = 1 << 16, FORGET = 0xffff };
    static unsigned dips;
    static bool low, asked, silent;
    static uint32_t at;
    u32 v = FORGET;
    if (silent) return;
    if (!firmware(PROPTAG_GET_THROTTLED, &v)) {
        silent = !asked;
        if (silent) text(power, sizeof power, "the firmware does not say"), broker_fact("power", "%s", power);
        return;
    }
    asked = true;
    const bool before = low, dip = v & (WEAK_NOW | WAS_WEAK) && !before;
    low = v & WEAK_NOW;
    if (dip) dips++, at = now() / 1000;
    if (low) text(power, sizeof power, "LOW now, %u time%s so far", dips, dips == 1 ? "" : "s");
    else if (dips) text(power, sizeof power, "good, was low %u time%s, last at %u s", dips, dips == 1 ? "" : "s", at);
    if (dip || low != before) say("power: %s", power);
    broker_fact("power", "%s", power);
}

// ---- the card: only boot.txt, only once, only for reading. In "server" is the computer that has sent us, and its broker

static const char *card_settings(void)                         // NULL, or what is wrong
{
    static CEMMCDevice card(CInterruptSystem::Get(), CTimer::Get());
    static FATFS files;
    static char all[4096];
    FIL f;
    UINT n = 0;
    if (!card.Initialize() || f_mount(&files, "SD:", 1) != FR_OK) return "the card cannot be read";
    if (f_open(&f, "SD:/boot.txt", FA_READ) != FR_OK) return "there is no boot.txt on the card";
    const bool ok = f_read(&f, all, sizeof all, &n) == FR_OK;
    f_close(&f);
    f_mount(NULL, "SD:", 0);
    if (ok) settings_read(&settings, all, n);
    memset(all, 0, sizeof all);
    memset(settings.wifi_password, 0, sizeof settings.wifi_password);          // not for us
    return !ok ? "boot.txt cannot be read" : !*settings.host ? "boot.txt has no server" : NULL;
}

// ---- USB, and the network adapter in it

static bool usb_dead;
static char stranger[12];                                      // something is in the socket that no driver knows

CUSBFunction *OwnUSBDevice(CUSBFunction *f, const char *name)
{
    const TUSBDeviceDescriptor *d = f->GetDevice()->GetDeviceDescriptor();
    if (d) text(stranger, sizeof stranger, "%04x:%04x", d->idVendor, d->idProduct);
    return NULL;
}

class Ports : public CTask
{
public:
    Ports(void) { SetName("usb"); }
    void Run(void) override
    {
        CUSBHCIDevice usb(CInterruptSystem::Get(), CTimer::Get(), TRUE);
        if (!usb.Initialize()) {
            usb_dead = true;
            for (;;) let_others(1000);                         // and not return: that would take the driver apart
        }
        for (;; let_others(50)) usb.UpdatePlugAndPlay();
    }
};

static char plugged[COLUMNS] = "looks at the USB port";        // the adapter and its cable, in words
static bool linked;

static void look_at_cable(void)
{
    char words[sizeof plugged];
    const bool there = CNetDevice::GetNetDevice(NetDeviceTypeEthernet);
    linked = there && net->GetNetDeviceLayer()->IsRunning();
    if (usb_dead) text(words, sizeof words, "the USB of the Pi does not start");
    else if (linked) text(words, sizeof words, "connected");
    else if (there) text(words, sizeof words, "not connected");
    else if (*stranger) text(words, sizeof words, "%s is no adapter that I know", stranger);
    else if (now() < 3000) return;                             // it may still be coming
    else text(words, sizeof words, "no adapter");
    if (there) *stranger = 0;
    if (!strcmp(words, plugged)) return;
    strcpy(plugged, words);
    say("cable: %s", plugged);
}

// ---- what comes from the broker. In its task: what takes longer, or ends the task, is left for the main one

static const char *wants_restart;                              // the reason. NULL: no
static uint32_t asked;                                         // black has to answer an order to install since then. 0: no
static char installs[COLUMNS - 11 + 1];                        // what it says about it
static int64_t before_at = -2;                                 // the lines of the run before: up to this one they have gone out. -2: all, -1: none
static unsigned refused;

static void answer(const char *name, const char *what)
{
    static uint32_t told;
    char words[100];
    size_t n = (size_t)text(words, sizeof words, "%.32s: %s", name, what);
    for (size_t i = 0; i < n; i++) if (words[i] < ' ' || words[i] > '~') words[i] = '?';
    broker_event("answer", true, words, n);
    if (told && ago(told) < 1000) return;                      // somebody may send a thousand a second. The serial port can not
    told = now() | 1;
    say("an order: %s", what);                                 // not which one: that is what somebody has said
}

void letters(char *to, size_t size, const char *from, size_t n)
{
    size_t used = 0;
    for (size_t i = 0; i < n && used < size - 1; i++) {
        const unsigned char c = (unsigned char)from[i];
        if (c < 0x80 || c >= 0xc0) to[used++] = c >= ' ' && c < 127 ? (char)c : c < ' ' ? ' ' : '?';       // what is left out are the other bytes of the same letter
    }
    to[used] = 0;
}

void broker_heard(const char *topic, const char *words, size_t n, size_t whole, bool old)
{
    if (!strcmp(topic, "install/state")) {                     // from ../shelf on black
        letters(installs, sizeof installs, words, n);
        if (!old) asked = 0;
        return;
    }
    if (strncmp(topic, "cmd/", 4)) {
        app_heard(topic, words, n, whole);
        return;
    }
    const char *const name = topic + 4;
    if (old) refused++, answer(name, "refused, because it is retained");       // it comes again at each connection. A restart would then never end
    else if (!n && (!strcmp(name, "reboot") || !strcmp(name, "install"))) refused++, answer(name, "refused, because it is empty");       // so it comes when somebody clears a retained one (found by voice-pi)
    else if (!strcmp(name, "reboot")) answer(name, "now"), wants_restart = n == 7 && !memcmp(words, "install", 7) ? "install" : "reboot";
    else if (!strcmp(name, "install")) {
        if (!asked) say("an order: install. Black hears it, too, and has to do it");       // one line, however many come at once
        asked = now() | 1;
    }
    else if (!strcmp(name, "before")) {
        answer(name, noted ? "here it comes" : "the run before has left nothing");
        if (noted) before_at = -1;
    }
#if LAB
    else if (!strcmp(name, "lab-hang")) for (;;) { }
    else if (!strcmp(name, "lab-crash")) *(volatile u32 *)~7ul = 0;
    else if (!strcmp(name, "lab-stuck")) for (;;) let_others(1000);
#endif
    else if (!app_heard(topic, words, n, whole)) refused++, answer(name, "refused, I do not know it");
}

static void send_lines(void)                                   // the log of this run, and what the one before has left. Not retained: whoever wants them has to listen, or to ask with cmd/before
{
    enum { ROOM = 4 };                                         // for all that is more important
    static int64_t log_at = -1;
    char words[BROKER_TEXT];
    const struct line *l;
    while (broker_room() > ROOM && (l = line_after(box, run, log_at))) {
        const size_t n = (size_t)text(words, sizeof words, "%u %s", l->number, l->text);
        if (!broker_event("log", false, words, n)) return;
        log_at = l->number;
    }
    while (before_at > -2 && broker_room() > ROOM) {
        if (before_at == -1) {
            const struct note *b = &last.note;
            const size_t n = (size_t)text(words, sizeof words, "%s %s had run for %u s. Its last lines:", b->who, b->version, b->seconds);
            broker_event("before", false, words, n);
        }
        l = line_after(&last, last.note.run, before_at);
        if (!l) { before_at = -2; return; }
        const size_t n = (size_t)text(words, sizeof words, "%u %s", l->number, l->text);
        broker_event("before", false, words, n);
        before_at = l->number;
    }
}

// ---- the monitor

static void picture(const char *trouble)
{
    static const char *const nth[] = { "", ", 1st time", ", 2nd time", ", 3rd time" };
    const uint32_t s = now() / 1000;
    screen(0, 0, 28, TITLE, "%s", app_name);
    screen(0, 29, COLUMNS, GREY, "%21s", VERSION);
    screen(1, 0, COLUMNS, GREY, "%s%s", *broker.id ? "pi/" : "no name yet: that is in the adapter", broker.id);
    screen(2, 0, 11, linked ? GREEN : RED, "CABLE");
    screen(2, 11, COLUMNS, WHITE, "%s", plugged);
    screen(3, 0, 11, *broker.address ? GREEN : linked ? TITLE : GREY, "ADDRESS");
    screen(3, 11, COLUMNS, WHITE, "%s", *broker.address ? broker.address : linked ? "asks for one (DHCP)" : "");
    const bool in = broker.state == broker::CONNECTED;
    const enum colour good = in ? GREEN : trouble || *broker.why ? RED : GREY;
    screen(4, 0, 11, good, "BROKER");
    screen(4, 11, COLUMNS, WHITE, "%s", settings.host);
    screen(5, 0, 11, good, "STATE");
    if (trouble) screen(5, 11, COLUMNS, WHITE, "%s", trouble);
    else if (in) screen(5, 11, COLUMNS, WHITE, "connected%s", broker.times < 4 ? nth[broker.times] : ", again and again");
    else screen(5, 11, COLUMNS, WHITE, "%s", *broker.why ? broker.why : broker.state == broker::CONNECTS ? "connects" : "");
    screen(6, 0, 11, GREY, "MESSAGES");
    screen(6, 11, COLUMNS, WHITE, "%u in, %u out, %u of %u confirmed", broker.heard, broker.said, broker.confirmed, broker.sure);
    app_picture();
    screen(12, 0, 11, *installs ? TITLE : GREY, "%s", *installs ? "INSTALL" : "");
    screen(12, 11, COLUMNS, WHITE, "%s", installs);
    screen(13, 0, 11, GREY, "STARTED BY");
    screen(13, 11, COLUMNS, WHITE, "%s", started);
    screen(14, 11, COLUMNS, WHITE, "%s", strlen(started) > COLUMNS - 11 ? started + COLUMNS - 11 : "");
    screen(15, 0, 11, strncmp(power, "good", 4) ? RED : strlen(power) > 4 ? TITLE : GREY, "POWER");
    screen(15, 11, COLUMNS, WHITE, "%s", power);
    screen(16, 0, 11, GREY, "RUNS FOR");
    screen(16, 11, COLUMNS, WHITE, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
}

int main(void)
{
    zero = CTimer::GetClockTicks64();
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
    box_open();
    if (!serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;    // the watchdog brings the loader back
    serial.SetOptions(0);
    logger.Initialize(&drivers);
    logger.RegisterPanicHandler(panic);
    say("%s on a %s", app_says + 8, CMachineInfo::Get()->GetMachineName());
    if (!screen_start()) say("there is no monitor: the firmware gives no memory for a picture");
    broker_fact("version", "%s", app_says + 8);
    look_at_start();
    look_at_power();
    if (noted) before_at = -1;
    CGPIOPin button(BUTTON_PIN, GPIOModeInputPullUp);          // nothing there, or not pressed: high
    app_start();
    const char *trouble = card_settings();
    if (trouble) say("card: %s", trouble);
    picture(trouble);

    if (settings.slow_usb) options.SetUSBFullSpeed();          // what was good for the loader is good for us
    new Ports;
    net = new CNetSubSystem(0, 0, 0, 0, app_name, NetDeviceTypeEthernet);
    static const char *const filters[] = { "say", "cmd/+", "install/state", NULL };
    if (!net->Initialize(FALSE)) trouble = "the network does not start";
    if (!trouble) broker_start(net, settings.host, LAB == 2 ? 1 : BROKER_PORT, filters);
    net_boot_arrived();
    CBcmWatchdog watchdog;                                     // from here on our own: if we hang, the loader comes back

    bool down = false, was = false, is_new = noted && last.note.left == LEFT_ORDER && !strcmp(last.note.words, "install");
    uint32_t changed = now(), since = 0, fed = 0, drawn = 0, looked = now();
    for (;; let_others(2)) {
        if (!fed || ago(fed) >= 1000) watchdog.Start(WATCHDOG), fed = now() | 1, note(LEFT_RUNNING, "");
        if (wants_restart) let_others(100), restart(LEFT_ORDER, wants_restart);
        if (!trouble && ago(broker.alive) > STUCK) restart(LEFT_STUCK, "the connection to the broker");
        if (broker.times) is_new = false;
        else if (is_new && now() > NEW_HERE) restart(LEFT_STUCK, "new here, and no way to the broker");        // black has heard nothing from us, and by now it has given our place back
        if (asked && ago(asked) > ANSWER) asked = 0, answer("install", "nobody on black has answered"), text(installs, sizeof installs, "nobody on black has answered");
        if (ago(looked) >= EACH_LOOK) looked = now(), look_at_power();
        look_at_cable();
        const bool is = button.Read() == LOW;
        if (is != was) was = is, changed = now();
        if (is != down && ago(changed) >= SURE) {
            down = is;
            if (down) since = now();
            app_button(down);
        }
        if (down && ago(since) >= HOLD) restart(LEFT_BUTTON, "held for 3 s");
        app_turn();
        send_lines();
        if (broker.state == broker::CONNECTED) led.On();
        else led.Off();
        if (ago(drawn) >= EACH_PICTURE) drawn = now(), picture(trouble);
    }
}
