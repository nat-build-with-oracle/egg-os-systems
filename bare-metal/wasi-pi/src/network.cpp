// The way into the network and to the server, as net-boot-pi went a moment before. Made from its main.cpp (2fe6b5b5)
#include "kernel.h"
#include "http.h"
#include "sha256.h"
#include "wifi.h"
#include <SDCard/emmc.h>
#include <circle/bcmrandom.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/net/dnsclient.h>
#include <circle/net/in.h>
#include <circle/net/socket.h>
#include <circle/netdevice.h>
#include <circle/sched/task.h>
#include <circle/timer.h>
#include <circle/usb/usbdevice.h>
#include <circle/usb/usbhcidevice.h>
#include <fatfs/ff.h>
#include <string.h>

enum { SILENT = 8000, HEAD = 2048 };                           // ms, bytes
struct settings settings;
static CNetSubSystem *net, *wired;                             // net: the one that is used now
static bool air;                                               // it is the Wi-Fi stick
uint64_t network_date;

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

// ---- the card: only boot.txt and rt2870.bin, only once, and only for reading

static bool card_settings(void)
{
    static CEMMCDevice card(CInterruptSystem::Get(), CTimer::Get());
    static FATFS files;
    static char all[4096];
    FIL f;
    UINT n = 0;
    if (!card.Initialize() || f_mount(&files, "SD:", 1) != FR_OK || f_open(&f, "SD:/boot.txt", FA_READ) != FR_OK) return false;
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

const char *network_start(void)
{
    static char wrong[160];
    if (!card_settings()) return "The file boot.txt on the card cannot be read";
    if (*settings.wrong) return text(wrong, sizeof wrong, "boot.txt on the card has a mistake in %s", settings.wrong), wrong;
    if (settings.slow_usb) CKernelOptions::Get()->SetUSBFullSpeed();
    new Ports;
    net = wired = new CNetSubSystem(0, 0, 0, 0, "wasi-pi", NetDeviceTypeEthernet);
    return net->Initialize(FALSE) ? NULL : "The network does not start";
}

// ---- how far it is

static bool with_cable(void) { return CNetDevice::GetNetDevice(NetDeviceTypeEthernet); }
static bool joined(void)                                       // in the Wi-Fi it may be away for a moment, when the keys change
{
    static uint32_t last;
    static bool was;
    if (!(air ? wifi_plugged() : with_cable())) return was = false;
    if (net->GetNetDeviceLayer()->IsRunning()) return last = now(), was = true;
    return was = was && air && now() - last < 3000;
}

const char *network_missing(void)
{
    if (usb_dead) return "The USB socket does not work";
    const bool cable = with_cable();
    if (!cable && !wifi_plugged()) {
        if (!usb_looked || now() < 4000) return "Looks at the USB socket";
        static char unknown[100];
        return *stranger ? text(unknown, sizeof unknown, "No driver knows this USB device: %s", stranger), unknown : "NO ADAPTER. Plug the USB network adapter or the Wi-Fi stick in";
    }
    *stranger = 0;
    air = !cable;
    if (air) {
        if (!*settings.wifi_name) return "NO WI-FI NAME in boot.txt on the card";
        if (const char *wrong = wifi_start(&settings)) return wrong;
        net = wifi_net();
        if (!joined()) return wifi_now().refused ? "WRONG PASSWORD? The Wi-Fi does not take the one in boot.txt" : "Joins the Wi-Fi";
    } else {
        net = wired;
        if (!joined()) return "NO CABLE. Plug a network cable into the adapter";
    }
    if (!net->IsRunning() || net->GetConfig()->GetIPAddress()->IsNull()) return "Asks the network for an address (DHCP)";
    return NULL;
}

const char *network_address(void)
{
    static char address[20];
    CString ip;
    net->GetConfig()->GetIPAddress()->Format(&ip);
    text(address, sizeof address, "%s", (const char *)ip);
    return address;
}

// ---- one request

static void learn_date(uint64_t seconds)                       // the server's clock knows only whole seconds, and the answer needs some time. So it stays as it is if it is nearly right
{
    const uint64_t since = seconds * 1000000000 - clock_us() * 1000;
    if (!network_date || since > network_date + 2000000000 || since + 2000000000 < network_date) network_date = since;
}

bool network_get(struct request *r)
{
    #define WRONG(...) (text(r->why, sizeof r->why, __VA_ARGS__), false)
    struct room { char *at = new char[HEAD + FRAME_BUFFER_SIZE]; ~room(void) { delete[] at; } } room;
    char *const head = room.at;
    static const char gone[] = "The network is gone";
    r->n = 0, r->status = 0, *r->why = 0;
    if (network_missing()) return WRONG("%s", gone);
    CIPAddress address;
    CDNSClient names(net);
    if (!names.Resolve(r->host, &address)) return WRONG("Nobody in this network knows the name %s", r->host);
    // Circle begins with the same port at each start. The server still knows it from net-boot-pi, a moment before, and would answer a second later
    static u16 own;
    if (!own) own = (u16)(20000 + CBcmRandomNumberGenerator().GetNumber() % 20000);
    CSocket s(net, IPPROTO_TCP);
    s.Bind(own = own < 40000 ? own + 1 : 20000);
    if (s.Connect(address, (u16)r->port) < 0) return WRONG("NO SERVER. Nobody answers at %s:%u", r->host, r->port);
    const int asks = text(head, HEAD, "GET %s HTTP/1.0\r\nHost: %s:%u\r\n\r\n", r->path, r->host, r->port);
    s.SetOptionSendTimeout(SILENT * 1000);
    if (s.Send(head, (unsigned)asks, 0) != asks) return WRONG("The server at %s does not listen", r->host);

    size_t got = 0, whole = r->exact;                          // whole 0: until it ends
    bool body = false;
    for (uint32_t last = now(); !body || !whole || r->n < whole; ) {
        const int came = s.Receive(body ? r->to + r->n : head + got, FRAME_BUFFER_SIZE, MSG_DONTWAIT);
        if (came < 0) break;                                   // the other side has ended it: after all, or too early
        if (!came) {
            if (!joined()) return WRONG("%s", gone);
            if (now() - last > (air ? SILENT + 6000 : SILENT)) return WRONG("The server has stopped sending after %u bytes", (unsigned)r->n);
            let_others();
            continue;
        }
        last = now();
        size_t fresh = (size_t)came;
        if (!body) {
            got += fresh;
            const size_t end = http_end(head, got);
            if (!end && got <= HEAD) continue;
            struct http h;
            if (!end || !http_read(&h, head, end)) return WRONG("What answers at %s:%u is no web server", r->host, r->port);
            r->status = h.status;
            if (h.date) learn_date(h.date);
            if (r->exact && h.status != 200) return WRONG("The server says %d", h.status);
            if (h.length >= 0 && (uint64_t)h.length > r->most) return WRONG("The answer is too long: %u KB", (unsigned)(h.length >> 10));
            if (r->exact && h.length >= 0 && (uint64_t)h.length != r->exact) return WRONG("It has %u bytes, and not %u", (unsigned)h.length, (unsigned)r->exact);
            if (h.length == 0) return true;
            if (h.length > 0) whole = (size_t)h.length;
            body = true;
            fresh = got - end;
            if (fresh > r->most) return WRONG("The answer is too long");
            memcpy(r->to, head + end, fresh);
        }
        if (r->sum) sha256_more(r->sum, r->to + r->n, fresh);
        r->n += fresh;
        if (r->n > r->most || (whole && r->n > whole)) return WRONG("The answer is longer than it says");
        let_others();
    }
    if (!body) return WRONG("The server at %s:%u has hung up", r->host, r->port);
    if (whole && r->n < whole) return WRONG("CUT OFF: only %u of %u bytes have come", (unsigned)r->n, (unsigned)whole);
    return true;
}
