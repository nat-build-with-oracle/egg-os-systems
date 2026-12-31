// What core 1 does with privileges. Compiled without registers for numbers: those belong to the program
#include "core.h"

enum { MAILBOX0_CLEAR = 0x400000d0 };                          // of core 1. BCM2836 ARM-local peripherals, 4.8
struct core1 core1 __attribute__((aligned(4096), section(".bss.core1")));

static uint32_t mail(void)                                     // takes it out
{
    volatile uint32_t *const box = (volatile uint32_t *)(uintptr_t)MAILBOX0_CLEAR;
    const uint32_t bits = *box;
    *box = bits;
    asm volatile("dsb sy");
    if (bits & NUDGE) core1.nudged = 1;
    return bits;
}

static uint64_t counter(void) { uint64_t v; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v)); return v; }

static bool sleep_until(uint64_t when)                         // false: it has to stop
{
    bool stop = false;
    core1.sleeps = 1;
    asm volatile("msr cntv_cval_el0, %0; msr cntv_ctl_el0, %1; isb" : : "r"(when), "r"(1ul));
    while (!(stop = mail() & STOP) && !core1.nudged && counter() < when) asm volatile("dsb sy; wfi");        // interrupts are off here, and wake it all the same
    asm volatile("msr cntv_ctl_el0, xzr; isb");
    core1.nudged = 0;
    core1.sleeps = 0;
    return !stop;
}

static enum how run(struct frame *f)
{
    enum { CALL = 0x15 };                                      // class of an exception: svc from 64 bits
    for (;;) {
        const unsigned why = core1_enter(f);
        if (why == 1) {
            if (mail() & STOP) return STOPPED;
            continue;
        }
        if (why || f->why >> 26 != CALL) return FAULT;
        const unsigned what = f->why & 0xffff;
        if (what == SVC_END) return ENDED;
        if (what != SVC_SLEEP) return FAULT;
        if (!sleep_until(f->x[0])) return STOPPED;
    }
}

void core1_main(void)
{
    core1.awake = 1;
    asm volatile("dsb sy; sev");
    for (;;) {
        while (!__atomic_load_n(&core1.go, __ATOMIC_ACQUIRE)) {
            mail();
            if (!__atomic_load_n(&core1.go, __ATOMIC_ACQUIRE)) asm volatile("dsb sy; wfi");
        }
        core1.nudged = 0;
        asm volatile("dsb ish; tlbi vmalle1; ic iallu; dsb nsh; isb");         // another program is somewhere else, and has other code
        core1_forget();
        core1.how = run(&core1.frame);
        core1_forget();
        __atomic_store_n(&core1.go, 0, __ATOMIC_RELEASE);
        asm volatile("dsb sy; sev");
    }
}
