// USB keyboards, mice, tablets and touch screens. Circle finds them and brings their reports; what a report means is for ../core.
#include "pi.h"
#include <circle/sched/scheduler.h>
#include <circle/synchronize.h>
#include <circle/usb/usbdevicefactory.h>
#include <circle/usb/usbhcidevice.h>
#include <circle/usb/usbhid.h>
#include <circle/usb/usbhiddevice.h>
#include <string.h>

#define LONGEST 512                                            // bytes of a report
#define REPORTS 4                                              // of one device that point: a touch screen often has two
#define QUEUE 256

// Reports come in interrupts, at any moment. They wait here until the main loop has time for them.
static struct event { bool keyboard; uint8_t device; uint16_t size; uint8_t data[LONGEST]; } queue[QUEUE];
static volatile unsigned written, taken;                       // how many, since the start
static struct hid_pointer pointers[POINTERS][REPORTS];

static void put(bool keyboard, int device, const void *report, size_t n)               // n = 0: it was unplugged, or failed
{
    EnterCritical(IRQ_LEVEL);
    if (written - taken < (n && !keyboard ? QUEUE / 2 : QUEUE)) {                      // there is always room for a key that goes up
        struct event *e = &queue[written % QUEUE];
        e->keyboard = keyboard;
        e->device = device;
        e->size = n;
        memcpy(e->data, report, n);
        written = written + 1;
    }
    LeaveCritical();
}

// ---- one of them

class Input : public CUSBHIDDevice
{
public:
    static Input *keyboards[KEYBOARDS], *others[POINTERS];

    Input(CUSBFunction *f) : CUSBHIDDevice(f) { }
    ~Input(void)
    {
        if (!place) return;
        say("input: %s is gone", name);
        *place = NULL;
        put(keyboard, number, "", 0);
    }
    boolean Configure(void) override;
    void show(uint8_t lights);                                 // on the keyboard: Num Lock, Caps Lock

private:
    void ReportHandler(const u8 *report, unsigned n) override  // in an interrupt; report 0: it failed, Circle tries again in half a second
    {
        if (!report) put(keyboard, number, "", 0);             // whatever is down goes up, as nobody would tell us
        else if (n && n <= LONGEST) put(keyboard, number, report, n);
    }
    size_t describe(struct hid_pointer *list);
    bool take(Input **list, int size);

    Input **place = NULL;
    int number = 0, lights = -1;
    bool keyboard = false;
    char name[80] = "";
};
Input *Input::keyboards[KEYBOARDS], *Input::others[POINTERS];

size_t Input::describe(struct hid_pointer *list)               // asks the device about its reports: the longest; 0: no pointer
{
    auto hid = (const TUSBHIDDescriptor *)GetDescriptor(DESCRIPTOR_HID);
    size_t n = hid && hid->bLength >= sizeof *hid ? hid->wReportDescriptorLength : 0;
    if (!n || n > 4096) return 0;
    u8 *d = new u8[n];
    bool ok = GetHost()->GetDescriptor(GetEndpoint0(), hid->bReportDescriptorType, DESCRIPTOR_INDEX_DEFAULT, d, n,
                                       REQUEST_IN | REQUEST_TO_INTERFACE, GetInterfaceNumber()) == (int)n &&
              hid_parse(list, REPORTS, d, n);
    delete[] d;
    return ok ? list->bytes : 0;
}

bool Input::take(Input **list, int size)
{
    for (number = 0; number < size && list[number]; number++) { }
    if (number == size) {
        say("input: %s is one too many", name);
        return false;
    }
    place = &list[number];
    *place = this;
    return true;
}

boolean Input::Configure(void)
{
    struct hid_pointer list[REPORTS] = { };
    const char *maker = GetProperty(PropertyVendor), *product = GetProperty(PropertyProduct);
    text(name, sizeof name, "%s%s%s", maker, *maker ? " " : "", *product ? product : "USB device");
    keyboard = GetInterfaceSubClass() == 1 && GetInterfaceProtocol() == 1;             // it speaks the simple language of the BIOS
    size_t size = keyboard ? 8 : describe(list);
    if (!size || size > LONGEST) return FALSE;
    if (!ConfigureHID(size) || !take(keyboard ? keyboards : others, keyboard ? KEYBOARDS : POINTERS)) return FALSE;
    if (!keyboard) memcpy(pointers[number], list, sizeof list);
    say("input: %s%s", name, keyboard ? " (keyboard)" : list->absolute ? " (points at a place)" : " (mouse)");
    return StartRequest();
}

void Input::show(uint8_t now)
{
    if (lights == now) return;
    lights = now;
    DMA_BUFFER(u8, report, 1) = { now };
    GetHost()->ControlMessage(GetEndpoint0(), REQUEST_OUT | REQUEST_CLASS | REQUEST_TO_INTERFACE, SET_REPORT, REPORT_TYPE_OUTPUT << 8,
                              GetInterfaceNumber(), report, 1);
}

static CUSBFunction *make(CUSBFunction *f) { return new Input(f); }

// ---- all of them

class Ports : public CTask                                     // plugging in takes a while; everything else goes on meanwhile
{
public:
    Ports(const struct keys *k) : keys(k) { SetName("usb"); }
    void Run(void) override
    {
        CUSBDeviceFactory::RegisterHIDFactory(make);
        CUSBHCIDevice usb(CInterruptSystem::Get(), CTimer::Get(), TRUE);
        if (!usb.Initialize()) {
            say("input: the USB ports do not work");
            for (;;) let_others(1000);                         // and not return: that would take the driver apart
        }
        for (;; let_others(50)) {
            usb.UpdatePlugAndPlay();
            for (Input *i : Input::keyboards)
                if (i) i->show(keys_lights(keys));
        }
    }

private:
    const struct keys *keys;
};

void usb_start(const struct keys *k) { new Ports(k); }

bool usb_events(struct keys *k, struct mouse *m)
{
    if (taken == written) return false;
    for (; taken != written; taken = taken + 1) {
        const struct event *e = &queue[taken % QUEUE];
        if (e->keyboard && !e->size) keys_unplugged(k, e->device);
        else if (e->keyboard && e->size >= 8) keys_report(k, e->device, e->data[0], e->data + 2, now());
        else if (!e->keyboard && !e->size) mouse_unplugged(m, e->device);
        if (e->keyboard || !e->size) continue;
        m->device = e->device;
        for (int i = 0; i < REPORTS && !hid_read(&pointers[e->device][i], e->data, e->size, m); i++) { }
    }
    return true;
}
