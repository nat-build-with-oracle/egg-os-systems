// The start on the bare Pi: the parts of Circle that everything else needs, the card with the settings, and then the picture first,
// everything else after it.
#include "pi.h"
#if RASPPI >= 4
#include <circle/bcm2711int.h>
#else
#include <circle/bcm2836.h>
#include <circle/memio.h>
#endif
#include <circle/bcmpropertytags.h>
#include <circle/cputhrottle.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/memory.h>
#include <circle/multicore.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <string.h>

struct settings settings;

uint64_t clock_us(void) { return CTimer::GetClockTicks64(); }
static uint64_t begin;                                         // the clock goes on when the system starts again
uint32_t now(void) { return (uint32_t)((clock_us() - begin) / 1000); }
uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }

void let_others(unsigned ms)
{
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}

void restart(void)
{
    remote_end();
    if (settings.says == settings::VOICE_HAT) hat_stop();      // its codec outlives a restart: it is muted and off before
    let_others(200);                                           // the log gets out
    leaves("reboot");
    reboot();
    for (;;) { }
}

// ---- why it started. The chip knows whether it had power before; a watchdog and an order look the same to it, so an order leaves a note in the memory,
// which outlives a restart. Its place is the last 64 bytes of the 1 KB behind the pieces of the loader (0x62000), where nobody else writes

struct leaving { char mark[8], order[40]; uint32_t seconds, sum; };
static constexpr uintptr_t LEAVING = 0x623c0;
static const char leaving_mark[8] = { 'F', 'L', 'O', 'W', 'L', 'E', 'F', 'T' };
char started[100] = "unknown";

static uint32_t sum_of(const struct leaving *l)
{
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < offsetof(struct leaving, sum); i++) sum = (sum ^ ((const unsigned char *)l)[i]) * 16777619u;
    return sum;
}

static void leaving_write(const struct leaving *l)
{
    memcpy((void *)LEAVING, l, sizeof *l);
    CleanAndInvalidateDataCacheRange(LEAVING, sizeof *l);      // what is still in the cache is gone after a restart
}

void leaves(const char *order)
{
    struct leaving l = { };
    memcpy(l.mark, leaving_mark, sizeof l.mark);
    for (size_t i = 0; order[i] && i < sizeof l.order - 1; i++) l.order[i] = order[i];
    l.seconds = now() / 1000, l.sum = sum_of(&l);
    leaving_write(&l);
}

static void look_at_start(void)
{
    enum { POWER = 1 << 12, WATCHDOG = 1 << 5 };               // PM_RSTS. It loses its bits when it is read. The firmware is the first to do so, keeps them, and tells them
    struct leaving l;
    memcpy(&l, (const void *)LEAVING, sizeof l);
    const struct leaving none = { };
    leaving_write(&none);                                      // for one start only
    const bool order = !memcmp(l.mark, leaving_mark, sizeof l.mark) && l.sum == sum_of(&l);
    uint32_t m[] = { 0x00040011, 4, 0, 0 };
    CBcmPropertyTags firmware;
    const bool says = firmware.GetTags(m, sizeof m) && m[2] & 0x80000000;
    CString s;
    if (order) s.Format("order: %s, after %u s", l.order, l.seconds);
    else if (says && m[3] & WATCHDOG) s = "watchdog, or an order that left no note";
    else if (says && m[3] & POWER) s = "power";
    else s = "unknown: no note";
    strncpy(started, s, sizeof started - 1);
    if (says) say("started by: %s. The chip says %x", started, m[3]);
    else say("started by: %s. The chip does not say", started);
}

// ---- sleeping. Each core has a timer of its own, which Circle leaves alone: the virtual one

static void alarm_off(void *) { asm volatile("msr cntv_ctl_el0, xzr; isb"); }

void sleep_start(void)                                         // its interrupt gets as far as this core
{
    unsigned core = CMultiCoreSupport::ThisCore();
#if RASPPI >= 4
    if (core == 0) CInterruptSystem::Get()->ConnectIRQ(GIC_PPI(11), alarm_off, NULL);  // the handler is the same for all cores
    else CInterruptSystem::EnableIRQ(GIC_PPI(11));
#else
    uintptr_t control = ARM_LOCAL_TIMER_INT_CONTROL0 + 4 * core;
    write32(control, read32(control) | 1 << 3);
#endif
}

void sleep_until(uint64_t us)
{
    uint64_t count, rate, at = clock_us();
    if (at >= us) return;
    asm volatile("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(count), "=r"(rate));
    asm volatile("msr DAIFSet, #2");                           // an interrupt still wakes the core, but only its handler comes later
    asm volatile("msr cntv_cval_el0, %0; msr cntv_ctl_el0, %1; isb; dsb sy; wfi" : : "r"(count + (us - at) * rate / 1000000), "r"(1ul));
    alarm_off(NULL);
    asm volatile("msr DAIFClr, #2; isb");
}

static volatile int waking;
awake::awake(void) { waking = waking + 1; }
awake::~awake(void) { waking = waking - 1; }

// The last in the round of the tasks. If all of them wait, the next thing to happen is an interrupt. Some wait for a time, or for another
// core: they get their turn at least each millisecond.
class Rest : public CTask
{
public:
    Rest(void) : CTask(0x2000) { SetName("rest"); }
    void Run(void) override
    {
        for (;; let_others())
            if (!waking) sleep_until(clock_us() + 1000);
    }
};

// ---- the temperature. From 80 degrees on the firmware slows the processor down by itself, in small steps

static int degrees, mhz, core;                                 // core: of what leads to the memory
static volatile unsigned weak, hot;                            // how often it was held back
int temperature(void) { return degrees; }
int clock_mhz(void) { return mhz; }

// The firmware also slows it down when the power supply is too weak. Nothing else tells that to anybody
static void ask_speed(void)
{
    static uint32_t told;
    uint32_t m[] = {
        0x30047, 8, 4, 3, 0,                                   // 0: the clock of the processor (3), measured
        0x30047, 8, 4, 4, 0,                                   // 5: and that of the other half of the chip (4), with the way to the memory
        0x30046, 4, 4, 0xffff,                                 // 10: what has held it back since the last question
    };
    CBcmPropertyTags firmware;
    if (!firmware.GetTags(m, sizeof m)) return;
    if (m[2] & 0x80000000) mhz = (int)((m[4] + 500000) / 1000000);
    if (m[7] & 0x80000000) core = (int)((m[9] + 500000) / 1000000);
    static bool said;
    if (!said && mhz) said = true, say("processor: %d MHz, and %d MHz for what leads to the memory", mhz, core);
    uint32_t why = m[12] & 0x80000000 ? (m[13] | m[13] >> 16) & 15 : 0;                   // 1: the voltage. 2, 4 or 8 without it: heat
    why = why & 1 ? 1 : why ? 2 : 0;
    if (why & ~told & 1) say("power: too little voltage. The processor gets slower, and the picture coarser. It needs a power supply with %s", BOARD_POWER);
    if (why & ~told & 2) say("processor: %d degrees are too hot, it runs with %d MHz now. It needs a heat sink or a small fan", degrees, mhz);
    told |= why;                                               // once is enough
    if (why & 1) weak = weak + 1;
    if (why & 2) hot = hot + 1;
}

struct processor processor(bool ask)
{
    if (ask) degrees = (int)CCPUThrottle::Get()->GetTemperature(), ask_speed();
    return { mhz, core, degrees, weak, hot };
}

class Watch : public CTask
{
public:
    Watch(CCPUThrottle *t) : throttle(t) { SetName("watch"); }
    void Run(void) override
    {
        for (;; let_others(4000)) {
            degrees = (int)throttle->GetTemperature();
            ask_speed();
        }
    }

private:
    CCPUThrottle *throttle;
};

int main(void)
{
    begin = clock_us();
    CKernelOptions options;
    CDeviceNameService names;
    CInterruptSystem interrupts;                               // the one that Circle has started already
    static CSerialDevice serial(&interrupts);
    CExceptionHandler exceptions;
    CTimer timer(&interrupts);
    CLogger logger(LogNotice);                                 // without a timer: the log has its own times
    CScheduler scheduler;
    CCPUThrottle speed(CPUSpeedMaximum);
    log_start();
    if (!serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;
    sleep_start();
    shell_start(&serial);
    say(SYSTEM " on a %s, %u MB, version " VERSION, CMachineInfo::Get()->GetMachineName(), (unsigned)(CMemorySystem::Get()->GetMemSize() >> 20));

    look_at_start();
    update_start();
    size_t n = 0;
    char *file = card_start() ? card_read("flow.txt", &n) : NULL;
    settings_read(&settings, file, n);
    delete[] file;
    if ((file = card_loader(&n))) {
        if (settings_wifi(&settings, "boot.txt", file, n)) say("card: the Wi-Fi is that of the boot loader, from boot.txt on the card in the socket");
        memset(file, 0, n);                                    // it has a password
        delete[] file;
    }
    if (*settings.error) say("%s", settings.error);
    mic_gain(settings.gain);
    options.SetKeyMap(settings.keyboard);
#if RASPPI <= 3
    if (!settings.usb_fast) options.SetUSBFullSpeed();         // no hub has to translate then, which a microphone would not survive here
#endif

    loops_start();
    let_others(100);                                           // the serial port says all of this. If the Pi hangs where it asks the monitor, these are the last lines
    if (screen_open(settings.width, settings.height)) {
        shell_start(NULL);
        cores_start();
    } else {
        say("screen: the firmware gives no memory for a picture");
    }
    usb_start();
    mic_start();
    net_start();
    wifi_start();
    speech_start();
    new Watch(&speed);
    new Rest;
    for (;;) scheduler.Sleep(1000);
}
