// Instead of an engine: "programs" that do what a program in WebAssembly never could. If one of these takes the board down, a fault in a real engine could, too.
// The program is one word: hello, loop, wild, null, kernel, code, stack, register, call, interrupts, sleep, talk, jump
#include "engine.h"
#include "wasi.h"
#include <string.h>

const char engine_name[] = "none: for tests";
const char engine_exit[] = "exit";
static char word[20];

const char *engine_open(void **module, const uint8_t *wasm, size_t n, uint64_t most)
{
    (void)most;
    if (n >= sizeof word) return "this word is too long";
    memcpy(word, wasm, n);
    return *module = word, NULL;
}
uint8_t *engine_memory(void *module, size_t *n) { (void)module; *n = 0; return NULL; }

static void say(const char *text) { outside_write(1, text, strlen(text)); }
static int deep(volatile int n) { volatile char room[400]; room[n % 400] = 1; return n < 0 ? 0 : deep(n + 1) + room[n % 400]; }

const char *engine_start(void *module)
{
    (void)module;
    #define IS(what) !strcmp(word, what)
    if (IS("hello")) return say("Hello from the other side\n"), NULL;
    if (IS("loop")) for (volatile int i = 0;; i++) { }
    if (IS("wild")) *(volatile int *)0x123456780 = 1;
    if (IS("null")) *(volatile int *)0 = 1;
    if (IS("kernel")) return *(volatile int *)0x80000 ? NULL : NULL;           // where the kernel is: only core 1 with privileges sees it
    if (IS("code")) *(volatile int *)(uintptr_t)engine_start = 0;              // its own code
    if (IS("stack")) return deep(0) ? NULL : NULL;
    if (IS("register")) asm volatile("msr ttbr0_el1, xzr");
    if (IS("call")) asm volatile("svc #77");
    if (IS("interrupts")) asm volatile("msr daifset, #2");
    if (IS("jump")) { static uint32_t code[4] = { 0xd65f03c0 }; ((void (*)(void))(uintptr_t)code)(); }        // into its own data
    if (IS("sleep")) {
        for (const uint64_t until = outside_now() + 300000000; outside_now() < until; ) outside_wait(until);
        return say("slept\n"), NULL;
    }
    if (IS("talk")) for (int i = 0;; i++) say("There is no end to this, and nobody stops me from saying it again and again.\n");
    return word;
}
