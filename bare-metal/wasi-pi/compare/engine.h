// What an engine has to do in the comparison. engines/NAME/ has it for each of them; host.c and spec.c are the same for all
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { I32 = 0x7f, I64 = 0x7e, F32 = 0x7d, F64 = 0x7c, V128 = 0x7b, FUNCREF = 0x70, EXTERNREF = 0x6f };        // as in a module
struct value {
    uint32_t type;
    uint32_t null;                                             // of a reference: 1 if it is one to nothing
    union { uint32_t i32; uint64_t i64; float f32; double f64; uint8_t v128[16]; uint64_t ref; } as;           // ref of an externref: a number of the test
};

// Before engine_open, for all modules from then on: a program may do so much work, about one for each instruction of WebAssembly, and have so many bytes of
// linear memory. 0: no limit. false: this engine, or this way to run it, cannot stop a program that goes on for ever
bool engine_limits(uint64_t work, size_t memory);

extern const char engine_name[];                               // "wasm3 0.9.2 (28ecb9af), interpreter"

// Reads, checks and links a module, and runs its start function. NULL, or what is wrong. The bytes stay where they are until engine_close.
// All memory comes from malloc and goes back with free
const char *engine_open(void **module, const uint8_t *wasm, size_t n);
// NULL, or the trap. *results: room for 16, then how many there are
const char *engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count);
const char *engine_global(void *module, const char *name, struct value *result);
uint8_t *engine_memory(void *module, size_t *n);               // the first linear memory, or NULL
void engine_close(void *module);                               // also after engine_open has failed, if *module is not NULL

// The functions that a module may import. An engine links each of them by a small function of its own that calls host_call
struct host_function {
    const char *module, *name;
    const char *type;                                          // "i(iIfF)": what comes back (v: nothing), then what goes in. i I f F: i32 i64 f32 f64
};
extern const struct host_function host_functions[];
extern const int host_functions_count;
// slots: the arguments, each in 64 bits (an i32 or f32 in the lower half). The result goes to slots[0]. memory: the linear memory of the caller, NULL if it has none.
// false: the program has called proc_exit; the engine has to stop it, and engine_call returns HOST_EXIT
bool host_call(int number, uint8_t *memory, size_t size, uint64_t *slots);
#define HOST_EXIT "proc_exit"
extern int host_exit_code;

#ifdef __cplusplus
}
#endif
