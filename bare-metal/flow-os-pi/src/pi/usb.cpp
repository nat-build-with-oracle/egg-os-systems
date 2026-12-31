// The USB ports: finds what gets plugged in, at any time. Keyboards are Circle's; mice, tablets, touch screens and the volume buttons of
// a microphone are read here. The microphone itself is in mic.cpp.
#include "pi.h"
#include <circle/devicenameservice.h>
#include <circle/interrupt.h>
#include <circle/logger.h>
#include <circle/sched/scheduler.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <circle/usb/usbdevicefactory.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbhid.h>
#include <circle/usb/usbhiddevice.h>
#include <circle/usb/usbkeyboard.h>
#include <string.h>

enum { LONGEST = 512, REPORTS = 4 };                           // bytes of a report; kinds of them that point: a touch screen often has two

// ---- what keys and buttons do to the picture. In interrupts

void flip_look(void) { look.voice = !look.voice; look.outward = look.voice; }  // as in the originals: the bars of the voice box point out
static void flip_bars(void) { look.outward = !look.outward; }

static void pointed(int was_buttons, int was_wheel)            // after a report of a pointer
{
    int down = pointer.buttons & ~was_buttons, steps = pointer.wheel - was_wheel;
    pointer_seen = now();
    if ((pointer.buttons ^ was_buttons) & 1) look.power = pointer.buttons & 1;         // the left one: held, like the Control key
    if (down & 2) flip_look();                                 // the middle one
    if (down & 4) flip_bars();
    if (steps) mic_gain(mic_gain() + steps);
}

// ---- mice, tablets, touch screens, volume buttons

class Input : public CUSBHIDDevice
{
public:
    Input(CUSBFunction *f) : CUSBHIDDevice(f) { }
    ~Input(void)
    {
        if (!number) return;
        CDeviceNameService::Get()->RemoveDevice("input", number, FALSE);
        used &= ~(1u << number);
        if (volume || !(pointer.buttons & 1)) return;
        pointer.buttons = 0;                                   // nobody will tell that it was let go
        look.power = false;
    }
    boolean Configure(void) override;

private:
    void ReportHandler(const u8 *report, unsigned n) override; // in an interrupt; report 0: it did not work this time
    bool describe(void);

    static unsigned used;                                      // numbers, a bit for each
    int number = 0, volume = 0, up = 0, down = 0;              // volume: the report with these buttons, + 1; up, down: their bits in it
    bool pressed = false;
    struct hid_pointer list[REPORTS] = { };
    size_t bytes = 0;
};
unsigned Input::used;

static bool bit(const u8 *report, unsigned n, int at) { return at / 8 < (int)n && report[at / 8] >> at % 8 & 1; }

bool Input::describe(void)                                     // asks the device what its reports mean. false: nothing for us
{
    auto hid = (const TUSBHIDDescriptor *)GetDescriptor(DESCRIPTOR_HID);
    size_t n = hid ? hid->wReportDescriptorLength : 0;
    if (!n || n > 4096) return false;
    u8 *d = new u8[n];
    bool ok = GetHost()->GetDescriptor(GetEndpoint0(), hid->bReportDescriptorType, DESCRIPTOR_INDEX_DEFAULT, d, n,
                                       REQUEST_IN | REQUEST_TO_INTERFACE, GetInterfaceNumber()) == (int)n;
    if (ok && hid_parse(list, REPORTS, d, n)) bytes = list->bytes;
    else if (ok && (volume = hid_volume(d, n, &up, &down))) bytes = hid_longest(d, n);             // more would wait for the next report
    delete[] d;
    return bytes && bytes <= LONGEST;
}

boolean Input::Configure(void)
{
    if (!describe() || !ConfigureHID(bytes)) return FALSE;
    for (number = 1; number < 31 && used >> number & 1; number++) { }
    used |= 1u << number;
    CDeviceNameService::Get()->AddDevice("input", number, this, FALSE);
    SetProperty(PropertyFunction, volume ? "volume buttons" : list->absolute ? "points at a place" : "mouse");
    return StartRequest();
}

void Input::ReportHandler(const u8 *report, unsigned n)
{
    if (!report || !n || n > LONGEST) return;
    if (volume) {
        if (volume > 1 && report[0] != volume - 1) return;     // another one of its reports
        int steps = bit(report, n, up) - bit(report, n, down);
        if (steps && !pressed) mic_gain(mic_gain() + steps);
        pressed = steps;
        return;
    }
    int buttons = pointer.buttons, wheel = pointer.wheel;
    unsigned moves = pointer.moves;
    for (int i = 0; i < REPORTS && !hid_read(&list[i], report, n, &pointer); i++) { }
    if (pointer.moves != moves) pointed(buttons, wheel);
}

static CUSBFunction *make(CUSBFunction *f)
{
    if (f->GetInterfaceSubClass() == 1 && f->GetInterfaceProtocol() == 1) return new CUSBKeyboardDevice(f);
    return new Input(f);
}

// ---- keyboards. In interrupts

static void key(const char *s)                                 // what a terminal would send; a held key comes again and again
{
    if (!strcmp(s, "\x1b[[A") || !strcmp(s, "`")) look.console = !look.console;        // F1
    else if (look.console) shell_key(s);
    else if (*s == ' ') flip_bars();
    else if ((*s | 32) == 'v') flip_look();
    else if ((*s | 32) == 'h') look.words = !look.words;
    else if (*s == '+' || *s == '=') mic_gain(mic_gain() + 1);
    else if (*s == '-') mic_gain(mic_gain() - 1);
}

static bool held;                                              // the Control key
static void keys(unsigned char modifiers, const unsigned char *)
{
    bool now_held = modifiers & (LCTRL | RCTRL) && !look.console;
    if (now_held != held) look.power = held = now_held;        // only a change: "power on" may have been typed on this keyboard
}

static void unplugged(CDevice *, void *known)                  // the next one may well get the same place in memory
{
    *(bool *)known = false;
    if (held) look.power = held = false;                       // nobody will tell that it was let go
}

static void find_keyboards(void)
{
    static bool known[4];
    for (int i = 0; i < 4; i++) {
        auto k = (CUSBKeyboardDevice *)CDeviceNameService::Get()->GetDevice("ukbd", i + 1, FALSE);
        if (!k) continue;
        if (!known[i]) {
            k->RegisterKeyPressedHandler(key);
            k->RegisterKeyStatusHandlerRaw(keys, TRUE);
            k->RegisterRemovedHandler(unplugged, &known[i]);
            known[i] = true;
        }
        k->UpdateLEDs();
    }
}

// ---- all of them

struct devices { char (*to)[100]; int n, max; };

static boolean each(CDevice *d, const char *name, boolean, void *context)              // a device with several functions has several names
{
    auto l = (struct devices *)context;
    const char *maker = d->GetProperty(CDevice::PropertyVendor), *product = d->GetProperty(CDevice::PropertyProduct);
    const char *what = !strncmp(name, "ukbd", 4) ? "keyboard" : !strncmp(name, "uaudio", 6) ? "sound" : !strncmp(name, "uhub", 4) ? "hub" : !strncmp(name, "ueth", 4) ? "network adapter"
                     : d->GetProperty(CDevice::PropertyFunction);
    if (!strncmp(name, "uaudioctl", 9) || (!*maker && !*product)) return TRUE;
    if (l->n < l->max) text(l->to[l->n++], sizeof *l->to, "%s: %s%s%s (%s)", name, maker, *maker ? " " : "", product, what);
    return TRUE;
}

int usb_list(char (*to)[100], int max)
{
    struct devices l = { to, 0, max };
    CDeviceNameService::Get()->EnumerateDevices(each, &l);
    return l.n;
}

static void tell_changes(void)                                 // to the log
{
    enum { MOST = 32 };                                        // more names than these: the oldest one would be "gone"
    static char was[MOST][100];
    static int had;
    char list[MOST][100];
    int n = usb_list(list, MOST);
    for (int i = 0; i < n + had; i++) {
        const char *name = i < n ? list[i] : was[i - n];
        bool other = false;
        for (int j = 0; j < (i < n ? had : n); j++) other |= !strcmp(name, i < n ? was[j] : list[j]);
        if (!other) say("usb: %s%s", name, i < n ? "" : " is gone");
    }
    memcpy(was, list, sizeof was);
    had = n;
}

static volatile bool looked;
bool usb_looked(void) { return looked; }

class Ports : public CTask                                     // plugging in takes a while; everything else goes on meanwhile
{
public:
    Ports(void) { SetName("usb"); }
    void Run(void) override
    {
        CUSBDeviceFactory::RegisterHIDFactory(make);
        CUSBHCIDevice usb(CInterruptSystem::Get(), CTimer::Get(), TRUE);
        if (!usb.Initialize()) {
            say("usb: the ports do not work");
            looked = true;
            for (;;) let_others(1000);                         // and not return: that would take the driver apart
        }
        for (;; let_others(50)) {
            bool changed = usb.UpdatePlugAndPlay();
            if (changed) tell_changes();
            find_keyboards();
            mic_look(changed);
            looked = true;
        }
    }
};

void usb_start(void) { new Ports; }
