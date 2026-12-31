// Taking turns, as on the bare Pi: each task has a stack of its own, and works until it waits. Then the next one goes on that can.
// When none can, the program sleeps until a key, a mouse, the server or a clock wants something.
#include "linux.h"
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

extern "C" void switch_stacks(void **old, void *next);         // switch.S

#define TASKS 4
static CTask *tasks[TASKS], *running;
static int count;

u64 CTimer::GetClockTicks64(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}

uint32_t now(void) { return CTimer::GetClockTicks64() / 1000; }

static void begin(void)
{
    running->Run();
    abort();                                                   // none of them ever ends
}

CTask::CTask(unsigned size)
{
    if (count == TASKS) abort();
    if (!size) {
        running = this;
    } else {
        const size_t guard = 65536;                            // memory that nobody may touch: a stack that is too small ends the program at once
        auto *low = (uint8_t *)mmap(NULL, guard + size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (low == MAP_FAILED || mprotect(low + guard, size, PROT_READ | PROT_WRITE)) abort();
        auto *top = (void **)(low + guard + size);
#ifdef __aarch64__
        top -= 20;                                             // what switch_stacks takes from there: 20 registers, all 0 ...
        top[1] = (void *)begin;                                // ... but the one with the address where to go on
#else
        top -= 8;
        top[6] = (void *)begin;
#endif
        stack = top;
    }
    tasks[count++] = this;
}

static bool ready(const CTask *t) { return CTimer::GetClockTicks64() >= t->wake || (t->listens && net_waits()); }

static void sleep_until(uint64_t end)                          // or until a key, a mouse, the server, or somebody's clock
{
    struct pollfd lines[INPUTS + 1];
    int n = input_lines(lines);
    const int server = net_line();
    for (int i = 0; i < count; i++) {
        const CTask *t = tasks[i];
        if (t == running) continue;
        if (t->wake < end) end = t->wake;
        if (t->listens && server >= 0) lines[n++] = { server, POLLIN, 0 };
    }
    const uint64_t start = CTimer::GetClockTicks64();
    if (end <= start) return;
    const struct timespec rest = { (time_t)((end - start) / 1000000), (long)((end - start) % 1000000 * 1000) };
    ppoll(lines, n, &rest, NULL);
}

void wait(unsigned ms, bool listens)
{
    CTask *me = running;
    me->wake = ms ? CTimer::GetClockTicks64() + ms * 1000ull : 0;
    me->listens = listens;
    int at = 0;
    while (tasks[at] != me) at++;
    for (;;) {
        for (int i = 1; i <= count; i++) {                     // the others first
            CTask *next = tasks[(at + i) % count];
            if (!ready(next)) continue;
            if (next == me) return;
            running = next;
            switch_stacks(&me->stack, next->stack);
            return;                                            // somebody has seen that this one is ready
        }
        running = NULL;                                        // everybody sleeps, this one too
        sleep_until(~0ull);
        running = me;
    }
}

void let_others(unsigned ms) { wait(ms, false); }

void net_sleep(void) { sleep_until(CTimer::GetClockTicks64() + 10000); }               // the main loop has some clocks of its own

CScheduler *CScheduler::Get(void) { static CScheduler s; return &s; }

boolean CScheduler::EnumerateTasks(boolean (*look)(CTask *, const char *, TTaskState, TTaskFlags, void *), void *ctx)
{
    for (int i = 0; i < count; i++) {
        CTask *t = tasks[i];
        if (!look(t, t->name, ready(t) ? TaskStateReady : TaskStateSleeping, t == running ? TaskFlagRunning : TaskFlagNone, ctx)) return false;
    }
    return true;
}
