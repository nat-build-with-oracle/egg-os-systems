// Core 1, which belongs to the program. Circle runs on core 0 and knows nothing of it. The program, its engine and WASI are on this core without privileges (EL0),
// in an address space of their own: core.cpp says what is in it. A wild pointer or an endless loop there ends the program, and nothing else.
// What core 0 calls is in the lower half; what runs on core 1 with privileges is core1.c and enter.S, and that is little
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct frame { uint64_t x[31], sp, pc, state, why, address; }; // of the program when it left. enter.S knows these places

enum how { ENDED, STOPPED, FAULT };                            // it said so itself; core_stop; it did something that is not allowed
struct core1 {                                                 // the only memory of the kernel that core 1 can write. Of the program's side nobody sees it
    uint64_t mair, tcr, table, vectors, stack;                 // for its first instructions, when it has no caches yet
    volatile uint32_t awake, go, nudged, sleeps;               // go: core 0 makes it 1, core 1 makes it 0 when the program is out
    struct frame frame;
    enum how how;
    uint8_t stack_room[8192] __attribute__((aligned(16)));
};
extern struct core1 core1;
enum { STOP = 1, NUDGE = 2 };                                  // bits of its mailbox 0
enum { SVC_END = 1, SVC_SLEEP = 2 };                           // what the program's side can ask for. SLEEP: x0 is when the counter wakes it; a nudge does it earlier

unsigned core1_enter(struct frame *f);                         // lets the program go on, until something leads back here: 0 an instruction, 1 an interrupt, 2 the memory
void core1_forget(void);                                       // what the last program left in the registers for numbers
[[noreturn]] void core1_main(void);

// ---- for core 0

enum may { NOTHING, READ, WRITE, EXECUTE, PIXELS };            // READ: only that. WRITE: read and write. EXECUTE: read and execute. PIXELS: write, collected, without a cache
bool core_wake(void);                                          // once. false: it does not answer
void core_map(uint64_t at, uintptr_t physical, size_t n, enum may may);        // all of it in pieces of 4 KB. Not while the program runs
void core_go(uint64_t pc, uint64_t sp, uint64_t x0);
bool core_runs(void);
void core_nudge(void);                                         // something that it may wait for has come
void core_stop(void);
#ifdef __cplusplus
}
#endif
