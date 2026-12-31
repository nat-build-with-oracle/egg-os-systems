// The log: the last lines that anybody wrote, with the time. Writing one takes no time: the shells print them when they get to it.
#include "pi.h"
#include <circle/bcm2835.h>
#include <circle/device.h>
#include <circle/logger.h>
#include <circle/memio.h>
#include <circle/multicore.h>
#include <circle/synchronize.h>
#include <string.h>

static char lines[LOG_LINES][LOG_LENGTH];
static unsigned count;
static CSpinLock lock(IRQ_LEVEL);

unsigned log_count(void) { return __atomic_load_n(&count, __ATOMIC_ACQUIRE); }

bool log_line(unsigned n, char *to)
{
    alone me(lock);
    if (n >= count || count - n > LOG_LINES) return false;
    memcpy(to, lines[n % LOG_LINES], LOG_LENGTH);
    return true;
}

static void add(const char *line)
{
    static char last[LOG_LENGTH];
    static uint32_t when;
    uint32_t ms = now();
    alone me(lock);
    if (count && ms - when < 1000 && !strcmp(line, last)) return;                      // again and again: that must not push out all other lines
    when = ms;
    text(last, sizeof last, "%s", line);
    text(lines[count % LOG_LINES], LOG_LENGTH, "[%4u.%u] %s", ms / 1000, ms / 100 % 10, line);
    __atomic_store_n(&count, count + 1, __ATOMIC_RELEASE);
}

void say(const char *fmt, ...)
{
    char line[LOG_LENGTH];
    va_list a;
    va_start(a, fmt);
    text_list(line, sizeof line, fmt, a);
    va_end(a);
    add(line);
}

// Circle's own messages. They come as whole lines, sometimes with colours for a terminal.
class Circle : public CDevice
{
public:
    int Write(const void *from, size_t n) override
    {
        const char *s = (const char *)from;
        char line[LOG_LENGTH];
        size_t used = 0;
        for (size_t i = 0; i < n; i++) {
            if (s[i] == 27) {
                while (i + 1 < n && s[i] != 'm') i++;
            } else if (s[i] == '\n') {
                line[used] = 0;
                add(line);
                used = 0;
            } else if (s[i] >= ' ' && used < sizeof line - 1) {
                line[used++] = s[i];
            }
        }
        line[used] = 0;
        if (used) add(line);
        return (int)n;
    }
};

// Something is broken, and Circle stops everything after this. No task will ever print the last lines, so do it here, by hand: first to
// the serial port, which needs the least, then on the screen.
static void panic(void)
{
    // One core tells it, and nobody disturbs it: no interrupt, which could break as well and stop this in the middle, and no other core.
    // Those often break at the same moment, over the same work, and core 0 writes to the same port.
    asm volatile("msr DAIFSet, #2");
    static int teller = -1;
    int nobody = -1, me = (int)CMultiCoreSupport::ThisCore();
    if (!__atomic_compare_exchange_n(&teller, &nobody, me, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (nobody == me) return;                              // it broke again while it did this
        asm volatile("msr DAIFClr, #2");
        for (;;) asm volatile("wfi");                          // until the call comes to halt
    }
    for (int core = 0; core < CORES; core++)
        if (core != me) CMultiCoreSupport::SendIPI(core, IPI_HALT_CORE);
    char line[LOG_LENGTH];
    int patience = 10000000;                                   // for all of it, if the port takes nothing
    for (unsigned n = log_count() < 24 ? 0 : log_count() - 24; log_line(n, line); n++) {
        for (const char *s = line; ; s++) {
            char c = *s ? *s : '\n';
            for (int part = c == '\n' ? 0 : 1; part < 2; part++) {
                while (read32(ARM_UART0_FR) & 0x20 && patience) patience--;
                write32(ARM_UART0_DR, part ? c : '\r');
            }
            if (!*s) break;
        }
    }
    cores_panic();
}

void log_start(void)
{
    static Circle circle;
    CLogger::Get()->Initialize(&circle);
    CLogger::Get()->RegisterPanicHandler(panic);
}
