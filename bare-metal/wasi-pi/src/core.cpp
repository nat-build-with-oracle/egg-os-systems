// Core 1 as core 0 sees it: wakes it, says what it can see, starts and stops the program there
#include "core.h"
#include <circle/bcm2836.h>
#include <circle/memio.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <string.h>

extern "C" char core1_begin[], core1_vectors[], _etext[], _end[];

// ---- its page tables: 39 bits, three levels, pieces of 4 KB or 2 MB. Arm ARM (DDI 0487), D8.3

enum : uint64_t {
    TABLE = 3, BLOCK = 1, PAGE = 3, NORMAL = 0 << 2, DEVICE = 1 << 2, COLLECTS = 3 << 2,           // the kinds of memory as Circle has them in MAIR
    EL0 = 1 << 6, READ_ONLY = 1 << 7, INNER = 3 << 8, OUTER = 2 << 8, USED = 1 << 10,
    SIXTEEN = 1ull << 52, EL1_NEVER = 1ull << 53, EL0_NEVER = 1ull << 54,
    ADDRESS = 0xfffffff000, SMALL = 4096, LARGE = 2 << 20
};
enum { TABLES = 40 };
static uint64_t tables[TABLES][512] __attribute__((aligned(4096)));            // the first one is where it begins
static int used = 1;

static uint64_t *below(uint64_t *entry)                        // the table that this entry leads to
{
    if ((*entry & 3) == TABLE) return (uint64_t *)(*entry & ADDRESS);
    if (used == TABLES) return NULL;
    uint64_t *table = tables[used++];
    if (*entry & 1) for (int i = 0; i < 512; i++) table[i] = (*entry | PAGE) + (uint64_t)i * SMALL;       // it was one large piece
    *entry = (uintptr_t)table | TABLE;
    return table;
}

static void map(uint64_t at, uint64_t physical, size_t n, uint64_t bits)       // bits 0: nothing there
{
    for (uint64_t step; n; at += step, physical += step, n -= step) {
        uint64_t *const second = &below(&tables[0][at >> 30 & 511])[at >> 21 & 511];
        const uint64_t both = at | physical;
        if (both % LARGE == 0 && n >= LARGE && (*second & 3) != TABLE) {
            *second = bits ? physical | bits | BLOCK : 0;
            step = LARGE;
            continue;
        }
        uint64_t *const page = &below(second)[at >> 12 & 511];
        const int count = both % (16 * SMALL) == 0 && n >= 16 * SMALL ? 16 : 1;                    // sixteen that belong together need only one place in the TLB
        if (count == 1) for (uint64_t *p = &below(second)[at >> 12 & 496], *end = p + 16; p < end; p++) *p &= ~SIXTEEN;       // these no longer do
        for (int i = 0; i < count; i++) page[i] = bits ? (physical + (uint64_t)i * SMALL) | bits | PAGE | (count == 16 ? (uint64_t)SIXTEEN : 0) : 0;
        step = (uint64_t)count * SMALL;
    }
}

void core_map(uint64_t at, uintptr_t physical, size_t n, enum may may)
{
    static const uint64_t bits[] = {
        0,
        NORMAL | INNER | USED | EL0 | READ_ONLY | EL1_NEVER | EL0_NEVER,
        NORMAL | INNER | USED | EL0 | EL1_NEVER | EL0_NEVER,
        NORMAL | INNER | USED | EL0 | READ_ONLY | EL1_NEVER,
        COLLECTS | OUTER | USED | EL0 | EL1_NEVER | EL0_NEVER,
    };
    map(at, physical, (n + SMALL - 1) & ~(size_t)(SMALL - 1), bits[may]);
    DataSyncBarrier();
}

// ---- wakes it

bool core_wake(void)
{
    // What it sees of the kernel, and only with privileges: the code, constants, its own few KB, and the registers of the mailboxes. The same addresses as here
    const uintptr_t from = 0x80000, text = (uintptr_t)_etext & ~(uintptr_t)(SMALL - 1), own = (uintptr_t)&core1, end = ((uintptr_t)_end + SMALL - 1) & ~(uintptr_t)(SMALL - 1);
    map(from, from, text + SMALL - from, NORMAL | INNER | USED | READ_ONLY | EL0_NEVER);
    map(text + SMALL, text + SMALL, end - text - SMALL, NORMAL | INNER | USED | READ_ONLY | EL0_NEVER | EL1_NEVER);
    map(own, own, (sizeof core1 + SMALL - 1) & ~(size_t)(SMALL - 1), NORMAL | INNER | USED | EL0_NEVER | EL1_NEVER);
    map(ARM_LOCAL_BASE, ARM_LOCAL_BASE, SMALL, DEVICE | OUTER | USED | EL0_NEVER | EL1_NEVER);

    asm volatile("mrs %0, mair_el1" : "=r"(core1.mair));
    core1.tcr = 25 | 1 << 8 | 1 << 10 | 3 << 12 | 1 << 23;     // 39 bits; the tables come through the caches; nothing in the upper half
    core1.table = (uintptr_t)tables;
    core1.vectors = (uintptr_t)core1_vectors;
    core1.stack = (uintptr_t)core1.stack_room + sizeof core1.stack_room;
    CleanAndInvalidateDataCacheRange((uintptr_t)&core1, sizeof core1);
    CleanAndInvalidateDataCacheRange((uintptr_t)tables, sizeof tables);

    write32(ARM_LOCAL_MAILBOX0_CLR1, ~0u);
    write32(ARM_LOCAL_MAILBOX_INT_CONTROL1, 1);                // mailbox 0 interrupts it
    write32(ARM_LOCAL_TIMER_INT_CONTROL1, 1 << 3);             // and its virtual timer
    asm volatile("str %0, [%1]" : : "r"(core1_begin), "r"(0xe0ul) : "memory");  // where core 1 looks for an address: armstub8.S of the firmware
    CleanAndInvalidateDataCacheRange(0xe0, 8);
    DataSyncBarrier();
    for (int ms = 0; ms < 200; ms++) {
        asm volatile("sev");
        CTimer::SimpleMsDelay(1);
        if (core1.awake) return true;
    }
    return false;
}

// ---- the program

void core_go(uint64_t pc, uint64_t sp, uint64_t x0)
{
    memset(&core1.frame, 0, sizeof core1.frame);
    core1.frame.pc = pc, core1.frame.sp = sp, core1.frame.x[0] = x0;           // state 0: EL0, 64 bits, interrupts on
    write32(ARM_LOCAL_MAILBOX0_CLR1, ~0u);
    __atomic_store_n(&core1.go, 1, __ATOMIC_RELEASE);
    core_nudge();
}

bool core_runs(void) { return __atomic_load_n(&core1.go, __ATOMIC_ACQUIRE); }
void core_nudge(void) { DataSyncBarrier(); write32(ARM_LOCAL_MAILBOX0_SET1, NUDGE); }
void core_stop(void) { DataSyncBarrier(); write32(ARM_LOCAL_MAILBOX0_SET1, STOP); }
