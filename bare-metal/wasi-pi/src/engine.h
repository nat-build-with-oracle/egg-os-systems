// What the runner wants from an engine. engine.c has it for the one that was chosen; test/engine-fake.c for one that does what no program could do
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern const char engine_name[];
// Reads, checks and links a module. NULL, or what is wrong. The bytes stay where they are. most: so many bytes of linear memory may it have. All memory comes from malloc
const char *engine_open(void **module, const uint8_t *wasm, size_t n, uint64_t most);
const char *engine_start(void *module);                        // runs _start. NULL: it came back. engine_exit: it has called proc_exit. Otherwise the trap
extern const char engine_exit[];
uint8_t *engine_memory(void *module, size_t *n);               // its linear memory now. module may be NULL

// The functions that a program may import. An engine calls host_call for each of them
struct host_function {
    const char *module, *name;
    const char *type;                                          // "i(iIfF)": what comes back (v: nothing), then what goes in. i I f F: i32 i64 f32 f64
};
extern const struct host_function host_functions[];
extern const int host_functions_count;
// slots: the arguments, each in 64 bits. The result goes to slots[0]. memory: that of the caller. false: the program wants to end, and engine_start has to come back
bool host_call(int number, uint8_t *memory, size_t size, uint64_t *slots);
