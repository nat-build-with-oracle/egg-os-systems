// Random programs: calls their functions and prints what came back, what is in the memory and in the globals. dice.py links it in front of an engine, so that
// "broken FILE FROM" of host.c does this with each module of the file
#include "engine.h"
#include <stdio.h>

const char *__real_engine_open(void **, const uint8_t *, size_t);
const char *__real_engine_call(void *, const char *, const struct value *, int, struct value *, int *);
bool __real_engine_limits(uint64_t, size_t);

bool __wrap_engine_limits(uint64_t work, size_t memory)
{
    (void)work, (void)memory;
    __real_engine_limits(1ull << 40, 0);                       // each program ends by itself. But so an engine takes the code that it can stop, if there are two
    return true;
}

#define I(x) { I32, 0, { .i32 = x } }
#define L(x) { I64, 0, { .i64 = x } }
#define F(x) { F32, 0, { .f32 = x } }
#define D(x) { F64, 0, { .f64 = x } }
static const struct { const char *name; int count; struct value v[4]; } calls[] = {              // the functions of SHAPE in dice.py
    { "a", 4, { I(3), L(5), F(1.5f), D(2.5) } }, { "b", 3, { I(1), I(65535), I(0x80000000u) } }, { "c", 2, { D(-0.0), F(3e9f) } }, { "d", 1, { L(0x8000000000000001u) } }, { "e", 0, { { 0 } } },
    { "a", 4, { I(0xffffffffu), L(0xffffffffffffffffu), F(-7.0f), D(1e300) } }, { "b", 3, { I(100), I(7), I(8) } }, { "c", 2, { D(65536.0), F(0.25f) } }, { "d", 1, { L(64) } }, { "e", 0, { { 0 } } },
};

static unsigned long long bits(const struct value *v) { return v->type == I32 || v->type == F32 ? v->as.i32 : v->as.i64; }

// So that a load finds something: a program whose memory is empty does the same with many a wrong instruction
static void fill(void *module)
{
    size_t size = 0;
    uint64_t *memory = (uint64_t *)engine_memory(module, &size), v = 0;
    for (size_t i = 0; i < size / 8; i++) v += 0x9e3779b97f4a7c15u, memory[i] = v ^ v >> 31;
}

static void call(void *module, int i)
{
    struct value got[16] = { { 0 } };
    int n = 16;
    const char *trap = __real_engine_call(module, calls[i].name, calls[i].v, calls[i].count, got, &n);
    if (trap) printf("%s trap %s\n", calls[i].name, trap);
    else printf("%s ok %llx\n", calls[i].name, n ? bits(got) : 0);

    size_t size = 0;
    const uint64_t *memory = (const uint64_t *)engine_memory(module, &size);
    uint64_t sum = 1469598103934665603u;
    for (size_t j = 0; j < size / 8; j++) sum = (sum ^ memory[j]) * 1099511628211u;
    printf("memory %zu %llx\nglobals", size, (unsigned long long)sum);
    for (const char *g = "ghk"; *g; g++) {
        struct value v = { 0 };
        if (engine_global(module, (const char[]){ *g, 0 }, &v)) printf(" ?");
        else printf(" %llx", bits(&v));
    }
    printf("\n");
    fflush(stdout);
}

// Each call finds a new module: it has all of its fuel, and nothing is left from the call before
const char *__wrap_engine_open(void **module, const uint8_t *wasm, size_t n)
{
    const char *wrong = NULL;
    for (int i = 0; !wrong && i < (int)(sizeof calls / sizeof *calls); i++) {
        if (i) engine_close(*module), *module = NULL;
        if ((wrong = __real_engine_open(module, wasm, n))) printf(i ? "refused, but not the first time: %s\n" : "refused %s\n", wrong);
        else fill(*module), call(*module, i);
    }
    fflush(stdout);
    return wrong;
}

const char *__wrap_engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count)
{
    (void)module, (void)name, (void)args, (void)count, (void)results, (void)results_count;
    return NULL;                                               // that of host.c. Everything has been done when the module was opened
}
