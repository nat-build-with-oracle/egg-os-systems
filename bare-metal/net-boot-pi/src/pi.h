// What the driver of the Wi-Fi stick (../../flow-os-pi/src/pi/ralink*, taken as it is) wants from the program around it
#pragma once
#include "loader.h"
#include <circle/sched/scheduler.h>
#include <circle/spinlock.h>

inline uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }     // 0 if an interrupt writes "when" just now
inline uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
inline void let_others(unsigned ms = 0)                        // not rest(): that one says that the main task lives
{
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}
struct alone {                                                 // interrupts keep out until the end of the block
    alone(CSpinLock &l) : lock(l) { lock.Acquire(); }
    ~alone(void) { lock.Release(); }
    CSpinLock &lock;
};
char *card_read(const char *name, size_t *n);                  // for delete[]; NULL: it is not there
class CBcm4343Device;
void stick_make(void);
CBcm4343Device *stick_look(void);
