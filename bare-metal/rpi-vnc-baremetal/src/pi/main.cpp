// The start on the bare Pi: the parts of Circle that everything else needs, vnc.txt, and then the viewer.
#include "pi.h"
#include <circle/cputhrottle.h>
#include <circle/devicenameservice.h>
#include <circle/devicetreeblob.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/timer.h>
#include <string.h>

static CSerialDevice *port;

uint32_t now(void) { return CTimer::GetClockTicks64() / 1000; }

void let_others(unsigned ms)
{
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}

void say(const char *fmt, ...)
{
    char line[400];
    uint32_t ms = now();
    int n = text(line, sizeof line, "[%4u.%u] ", ms / 1000, ms / 100 % 10);
    va_list a;
    va_start(a, fmt);
    n += text_list(line + n, sizeof line - 1 - n, fmt, a);
    va_end(a);
    line[n++] = '\n';                                         // the port adds the "\r"
    port->Write(line, n);
}

#ifndef WIFI
// We have no driver for the SD card. The firmware puts vnc.txt into memory, as it would do with the initramfs of Linux (see config.txt),
// and writes into the device tree where it is.
static size_t read_card(char *to, size_t size, bool *found)
{
    const CDeviceTreeBlob *tree = CMachineInfo::Get()->GetDTB();
    const TDeviceTreeNode *node = tree ? tree->FindNode("/chosen") : NULL;
    uint64_t at[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        const TDeviceTreeProperty *p = node ? tree->FindProperty(node, i ? "linux,initrd-end" : "linux,initrd-start") : NULL;
        for (size_t w = 0; p && w < tree->GetPropertyValueLength(p) / 4; w++) at[i] = at[i] << 32 | tree->GetPropertyValueWord(p, w);
    }
    *found = at[0] && at[1] >= at[0];
    size_t n = *found ? at[1] - at[0] : 0;
    if (n > size) n = size;
    memcpy(to, (const void *)at[0], n);
    return n;
}
#endif

int main(void)
{
    static char file[65536];                                   // first of all: this memory is soon used for something else
    bool found;
#ifndef WIFI
    size_t n = read_card(file, sizeof file, &found);
#endif

    CKernelOptions options;
    CDeviceNameService names;
    CSerialDevice serial;
    CExceptionHandler exceptions;
    CInterruptSystem interrupts;
    CTimer timer(&interrupts);
    CLogger logger(LogWarning, &timer);
    CScheduler scheduler;
    CCPUThrottle speed(CPUSpeedMaximum);
    port = &serial;
    if (!serial.Initialize(115200) || !logger.Initialize(&serial) || !interrupts.Initialize() || !timer.Initialize()) return EXIT_HALT;
    say("rpi-vnc-baremetal on a %s", CMachineInfo::Get()->GetMachineName());
    say("processor: up to %u MHz, slower above %u C", speed.GetMaxClockRate() / 1000000, options.GetSoCMaxTemp());

#ifdef WIFI                                                    // the chip needs files from the card, so there is a driver for it
    size_t n = wifi_card(file, sizeof file, &found);
#endif

    static struct settings s;
    settings_read(&s, found ? file : NULL, n);
    if (*s.error) say("%s", s.error);
#ifdef WIFI
    if (s.start) say("start in vnc.txt does nothing in this version");
#else
    if (s.wifi || s.start) say("%s in vnc.txt does nothing in this version", s.wifi ? "wifi" : "start");
#endif
    if (s.idle_dns) say("dns in vnc.txt does nothing, it needs a fixed address");
    view(&s);
}
