// wasmi behind ../../../src/engine.h: so it ran in our kernel on 28 December 2026, as a trial and in the emulator only. Nothing builds this file yet. To do it again:
// 1. Circle as net-boot-pi builds it, but with "--kernel-max-size 3" for its configure.
// 2. The library of this folder has the names of ../../engine.h, and the kernel uses the same ones. So they go out of the way:
//    aarch64-none-elf-objcopy $(printf -- '--redefine-sym engine_%s=c_%s ' open open call call limits limits memory memory close close global global name name) wasmi.a all.a
// 3. This file, compiled with -I src, goes into all.a, too: aarch64-none-elf-ar rcs all.a kernel.o
// 4. make -f src/Makefile, as kernel() in ../../../build does it, with CIRCLEHOME= that Circle and ENGINE= all.a
#include "engine.h"
#include <stdlib.h>
#include <string.h>

struct value { uint32_t type, null; union { uint64_t i64; uint8_t v128[16]; } as; };       // as in ../../engine.h
const char *c_open(void **, const uint8_t *, size_t), *c_call(void *, const char *, const struct value *, int, struct value *, int *);
bool c_limits(uint64_t, size_t);
uint8_t *c_memory(void *, size_t *);
void outside_write(int stream, const char *from, size_t n);

const char engine_name[] = "wasmi 2.0.6", engine_exit[] = "exit";
int host_exit_code;

const char *engine_open(void **module, const uint8_t *wasm, size_t n, uint64_t most) { c_limits(0, most); return c_open(module, wasm, n); }

const char *engine_start(void *module)
{
    struct value results[16];
    int n = 16;
    const char *trap = c_call(module, "_start", NULL, 0, results, &n);
    return trap && !strcmp(trap, "proc_exit") ? engine_exit : trap;
}

uint8_t *engine_memory(void *module, size_t *n) { *n = 0; return module ? c_memory(module, n) : NULL; }

// What Rust's side asks the C library for, and our side of the kernel does not have
void *memalign(size_t to, size_t n) { (void)to, (void)n; abort(); }
long write(int file, const void *from, size_t n) { outside_write(2, from, n); return file ? (long)n : 0; }
