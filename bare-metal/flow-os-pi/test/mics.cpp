// Which microphone counts? src/pi/mic.cpp on a normal computer. One in a USB socket comes first, and somebody pulls it out and puts it back at
// any moment. The two on the HAT need a second and a half to start. Some seconds later the right one has to count, and only its sound comes.
//     mics [STORMS [SEED [talk]]]      talk: also what the kernel says. Of Circle there is nothing but what stands here
#define _circle_spinlock_h
#define _circle_devicenameservice_h
#define _circle_sched_scheduler_h
#define _circle_usb_usbsoundbasedevice_h
#define _circle_usb_usbaudiostreaming_h
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "net/fiber.h"

typedef int16_t s16;
typedef bool boolean;
#define FALSE false

static uint64_t dice;
static unsigned chance(unsigned n) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return n ? (unsigned)(dice >> 20) % n : 0; }
static bool one_in(unsigned n) { return !chance(n); }

// ---- the parts of Circle

class CSpinLock { public: void Acquire(void) { } void Release(void) { } };

static struct task { class CTask *it; uint64_t wakes; } tasks[3], *me;                 // Sockets, Quiet, Hat
static uint64_t ms;                                            // the time

class CTask
{
public:
    CTask(void) { for (auto &t : tasks) if (!t.it) { t.it = this; return; } }
    virtual void Run(void) = 0;
    void SetName(const char *) { }
};

class CDevice
{
public:
    enum { PropertyVendor, PropertyProduct };
    const char *GetProperty(int which) { return which == PropertyVendor ? "Samson Technologies" : "Samson Go Mic"; }
};

static unsigned plugged;                                       // that somebody touched the plug. Odd: it is in the socket

class CUSBAudioStreamingDevice : public CDevice
{
public:
    struct info { bool IsOutput; unsigned SampleRateRanges; struct { unsigned Min, Max; } SampleRateRange[1]; };
    struct info GetDeviceInfo(void) const { return { false, 1, { { 48000, 48000 } } }; }
    void RegisterRemovedHandler(void (*what)(CDevice *, void *)) { removed = what; }
    unsigned plug = plugged;
    void (*removed)(CDevice *, void *) = 0;
};
static CUSBAudioStreamingDevice *device;                       // the one that Circle knows of

class CDeviceNameService
{
public:
    static CDeviceNameService *Get(void) { static CDeviceNameService it; return &it; }
    CDevice *GetDevice(const char *name, boolean) { return strcmp(name, "uaudio1-1") ? 0 : device; }
};

static int refuses;                                            // so many times it does not start

class CUSBSoundBaseDevice
{
public:
    enum { DeviceModeRXOnly };
    CUSBSoundBaseDevice(unsigned, int, unsigned) { }
    virtual ~CUSBSoundBaseDevice(void) { if (active) puts("FAILED deleted, and its sound still comes"), exit(1); }
    virtual void PutChunk(const s16 *from, unsigned words) = 0;
    boolean Start(void);
    boolean IsActive(void) { return active; }
    unsigned GetHWRXChannels(void) { return 2; }
    bool active = false;
};
static CUSBSoundBaseDevice *sounds;

#include "../src/pi/mic.cpp"

boolean CUSBSoundBaseDevice::Start(void)
{
    let_others(chance(60));                                    // it asks the device this and that
    if (refuses > 0) return refuses--, false;
    sounds = this;
    return active = true;
}

// ---- the parts of our own kernel

struct settings settings;
volatile struct look look;
void flip_look(void) { }
struct drawn picture(void) { return { }; }
uint32_t now(void) { return (uint32_t)ms; }
uint32_t ago(uint32_t when) { uint32_t so_long = now() - when; return so_long > UINT32_MAX - 1000 ? 0 : so_long; }

static bool talks;
void say(const char *fmt, ...)
{
    if (!talks) return;
    va_list ap;
    va_start(ap, fmt);
    printf("%8.3f ", (double)ms / 1000), vprintf(fmt, ap), puts("");
    va_end(ap);
}

void let_others(unsigned long_)                                // and now and then the others take longer
{
    me->wakes = ms + long_ + (one_in(4) ? chance(30) : 0);
    fiber_switch(NULL, NULL);
}

static hat_put *hat_sound;
static unsigned moments;                                       // in which a plug can do most harm: so many so far
bool hat_find(char *name, size_t size) { let_others(chance(300)); text(name, size, "the HAT"); return true; }
bool hat_listen(hat_put *put)
{
    hat_sound = NULL;
    moments++;
    let_others(100), let_others(800), let_others(300);
    moments++;
    let_others(200);
    hat_sound = put;
    return true;
}
void hat_stop(void) { hat_sound = NULL, moments++; let_others(chance(5)); }
bool hat_button(void) { return false; }
void hat_lights(const uint32_t *) { }
void speaker_start(void) { }
void speaker_rest(void) { }

class Sockets : public CTask                                   // as Ports in src/pi/usb.cpp
{
    void Run(void) override { for (;; let_others(50)) mic_look(something_new()); }
    bool something_new(void)
    {
        if (device && device->plug != plugged) {
            let_others(chance(200));                           // for its last request
            if (sounds) sounds->active = false;
            sounds = 0;
            if (device->removed) device->removed(device, 0);
            delete device;
            device = 0;
            return true;
        }
        const unsigned plug = plugged;
        if (device || !(plug & 1)) return false;
        let_others(100 + chance(600));                         // it says what it is
        if (plug != plugged) return false;                       // and is gone already
        device = new CUSBAudioStreamingDevice;
        return true;
    }
};

// ---- the world

static void millisecond(void)                                  // with its interrupts. USB says 1 all the time, the HAT 2
{
    static int16_t one[48 * 2], two[240][2];
    if (!*one) {
        for (int16_t &sample : one) sample = 1;
        for (auto &both : two) both[0] = both[1] = 2;
    }
    ms++;
    if (sounds && sounds->active && device && device->plug == plugged) sounds->PutChunk(one, 96);
    if (hat_sound && ms % 5 == 0) hat_sound(two, 240);
}

static void pass(unsigned long_)
{
    for (uint64_t end = ms + long_; ms < end; millisecond())
        for (int n = 0, first = (int)chance(3); n < 3; n++) {
            me = &tasks[(n + first) % 3];
            if (me->it && me->wakes <= ms) fiber_switch(me->it, [](void *it) { ((CTask *)it)->Run(); });
        }
}

static const char *wrong(void)                                 // NULL: the right one counts
{
    static int16_t last[4800][2];
    const bool usb = plugged & 1 && settings.microphone != settings.MICROPHONE_HAT, pins = !usb && settings.microphone != settings.MICROPHONE_USB;
    const uint64_t before = mic_frames();
    pass(1000);
    const struct mic m = mic();
    const unsigned came = (unsigned)(m.frames - before);
    if (m.there != (usb || pins)) return m.there ? "one counts that is not there" : came ? "its sound comes, and it does not count" : "none counts";
    if (m.there && m.hat != pins) return "it is the other one";
    if (m.there && m.silent) return "it is called silent";
    if (m.there ? came < 47000 || came > 49000 : came) return "not as much sound as there should be";
    if (m.there && !mic_copy(m.frames - 4800, last, 4800)) return "the newest sound is not there";
    for (auto &both : last) for (int16_t sample : both) if (m.there && sample != (pins ? 2 : 1)) return "the sound of the other one";
    return pins == !!hat_sound ? NULL : pins ? "the HAT is off" : "the HAT goes on";
}

static int storms(const char *name, int microphone, int many, uint64_t seed)
{
    settings.microphone = (decltype(settings.microphone))microphone;
    new Sockets;
    mic_start();
    dice = seed * 0x9E3779B97F4A7C15ull + 1;
    plugged = chance(2);
    for (int i = 0; i < many; i++) {
        for (unsigned n = 1 + chance(6); n; n--) {
            const bool aims = !one_in(3);
            if (aims) for (unsigned was = moments; moments == was && !one_in(6000); ) pass(1);
            pass(chance(aims ? 300 : 4000));
            plugged++;
        }
        refuses = one_in(5) ? 1 + (int)chance(2) : 0;
        pass(12000);
        if (const char *what = wrong()) {
            const struct mic m = mic();
            printf("FAILED %s, storm %d, seed %llu: %s (in the USB socket: %u; there %d, hat %d, \"%s\")\n", name, i, (unsigned long long)seed, what, plugged & 1, m.there, m.hat, m.name);
            return 1;
        }
    }
    printf("ok     %s: %d storms, and each time the right one counts\n", name, many);
    return 0;
}

int main(int argc, char **argv)
{
    const int many = argc > 1 ? atoi(argv[1]) : 400;
    const uint64_t seed = argc > 2 ? strtoull(argv[2], 0, 10) : 1;
    talks = argc > 3;
    int bad = 0;
    static const char *names[] = { "microphone = auto", "microphone = usb", "microphone = hat" };
    for (int i = 0; i < 8; i++) {                              // each with a new kernel, all at the same time
        fflush(stdout);
        const int which = i < 6 ? settings::MICROPHONE_AUTO : i == 6 ? settings::MICROPHONE_USB : settings::MICROPHONE_HAT;
        if (!fork()) exit(storms(names[which], which, many, seed + (uint64_t)i));
    }
    for (int status; wait(&status) > 0; ) bad += !!status;
    return !!bad;
}
