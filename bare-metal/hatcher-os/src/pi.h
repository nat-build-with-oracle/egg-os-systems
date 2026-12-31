// What the parts of the program on the board want from the program around them. Flow OS and espnow-pi have the same four functions, so broker.cpp fits there, too
#pragma once
#include "text.h"
#include <circle/sched/scheduler.h>
#include <circle/types.h>

uint32_t now(void);                                            // ms since the start
inline uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }     // 0 if an interrupt writes "when" just now
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));      // a line of the log. Here the whole home network can read it (pi/ID/log): no name, no key, and nothing that somebody has said
inline void let_others(unsigned ms = 0)                        // USB and the network. Whoever waits, waits here
{
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}
