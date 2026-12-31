// The program's side: runs one program from its beginning to its end, on core 1 without privileges. All that it knows of the board stands in shared.h
#include "engine.h"
#include "core.h"
#include "shared.h"
#include "special.h"
#include "wasi.h"
#include <monocypher.h>
#include <string.h>

static struct shared *const s = (struct shared *)SHARED_AT;
static struct heap *heap;
static struct wasi w;

// ---- the end

static _Noreturn void leave(enum end end, uint32_t code, const char *why)
{
    s->end = end, s->code = code;
    size_t n = why ? strlen(why) : 0;
    if (n >= sizeof s->why) n = sizeof s->why - 1;
    if (n) memcpy(s->why, why, n);
    s->why[n] = 0;
    s->heap_most = heap ? heap_most(heap) : 0;
    asm volatile("dsb ish; svc %0" : : "i"(SVC_END) : "memory");
    __builtin_unreachable();
}
_Noreturn void abort(void) { leave(END_ITSELF, 0, "the engine has given up"); }

// ---- memory for the engine

void *malloc(size_t n) { return heap_get(heap, n); }
void free(void *p) { heap_free(heap, p); }
void *realloc(void *p, size_t n) { return heap_change(heap, p, n); }
void *calloc(size_t n, size_t each)
{
    size_t all;
    void *p = __builtin_mul_overflow(n, each, &all) ? NULL : heap_get(heap, all);
    return p ? memset(p, 0, all) : NULL;
}

// ---- time

static uint64_t ticks(void) { uint64_t v; asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v)); return v; }
static uint64_t each_second(void) { uint64_t v; asm volatile("mrs %0, cntfrq_el0" : "=r"(v)); return v; }
static uint64_t scale(uint64_t v, uint64_t to, uint64_t from) { return v / from * to + v % from * to / from; }

uint64_t outside_now(void) { return scale(ticks(), 1000000000u, each_second()); }
uint64_t outside_date(void) { return s->date + outside_now(); }
uint64_t outside_tick(void) { return (1000000000u + each_second() - 1) / each_second(); }

static void sleep_until(uint64_t when)                         // or until the kernel has something new
{
    register uint64_t x0 asm("x0") = when;
    asm volatile("svc %1" : "+r"(x0) : "i"(SVC_SLEEP) : "memory");
}

void outside_wait(uint64_t until) { sleep_until(until >= INT64_MAX ? INT64_MAX : scale(until, each_second(), 1000000000u) + 1); }

// ---- text, out and in

static void put(const char *from, size_t n)
{
    for (uint32_t at = s->out_put; n; ) {
        const uint32_t there = at - __atomic_load_n(&s->out_got, __ATOMIC_ACQUIRE);
        if (there >= OUT_ROOM) { sleep_until(INT64_MAX); continue; }           // the kernel says when it has taken some
        size_t some = OUT_ROOM - there, line = OUT_ROOM - at % OUT_ROOM;
        some = n < some ? n : some, some = some < line ? some : line;
        memcpy(s->out + at % OUT_ROOM, from, some);
        from += some, n -= some, at += (uint32_t)some;
        __atomic_store_n(&s->out_put, at, __ATOMIC_RELEASE);
    }
}

void outside_write(int stream, const char *from, size_t n)
{
    static int now = 1;
    if (stream != now) put((const char[]){ stream == 2 ? ERRORS : OUTPUT }, 1), now = stream;
    while (n) {
        size_t good = 0;
        while (good < n && from[good] != ERRORS && from[good] != OUTPUT) good++;
        put(from, good);
        if (good < n) put("?", 1), good++;
        from += good, n -= good;
    }
}

int64_t outside_waiting(void)
{
    const uint32_t n = __atomic_load_n(&s->in_put, __ATOMIC_ACQUIRE) - s->in_got;
    return n ? (int64_t)n : -(int64_t)s->in_ended;
}

size_t outside_read(char *to, size_t n)
{
    const int64_t there = outside_waiting();
    if (there <= 0) return 0;
    if (n > (size_t)there) n = (size_t)there;
    const uint32_t at = s->in_got;
    for (size_t i = 0; i < n; i++) to[i] = s->in[(at + i) % IN_ROOM];
    __atomic_store_n(&s->in_got, at + (uint32_t)n, __ATOMIC_RELEASE);
    return n;
}

// ---- chance: ChaCha20 with a key from the generator of the chip. Each piece begins with a new key, so nobody can go back to the ones before

void outside_random(void *to, size_t n)
{
    static uint8_t key[32];
    static bool begun;
    uint8_t both[64];
    if (!begun) memcpy(key, s->chance, sizeof key), crypto_wipe(s->chance, sizeof s->chance), begun = true;
    crypto_chacha20_djb(both, NULL, sizeof both, key, (const uint8_t[8]){ 0 }, 0);
    memcpy(key, both, 32);
    crypto_chacha20_djb(to, NULL, n, both + 32, (const uint8_t[8]){ 0 }, 0);
    crypto_wipe(both, sizeof both);
}

// ---- what a program can call

#define ENTRY(name, type) { WASI_MODULE, #name, type },
#define OURS(name, type) { PI_MODULE, #name, type },
#define ONE(name, type) + 1
enum { OF_WASI = 0 WASI_FUNCTIONS(ONE) };
const struct host_function host_functions[] = { WASI_FUNCTIONS(ENTRY) PI_FUNCTIONS(OURS) };
const int host_functions_count = sizeof host_functions / sizeof *host_functions;

bool host_call(int number, uint8_t *memory, size_t size, uint64_t *slots)
{
    s->calls++, s->memory = size;
    if (number >= OF_WASI) return special_call(number - OF_WASI, memory, size, slots), true;
    w.memory = memory, w.size = size;
    const int error = wasi_functions[number].call(&w, slots);
    slots[0] = (uint32_t)error;
    return error != WASI_EXIT;
}

// ----

_Noreturn void side_main(void)
{
    heap = heap_begin((void *)HEAP_AT, s->heap_size);
    if (!heap || wasi_begin(&w, heap)) leave(END_ITSELF, 0, "there is no memory for a program");
    w.arguments = (struct words){ s->arguments.all, s->arguments.n, s->arguments.count };
    w.environment = (struct words){ s->environment.all, s->environment.n, s->environment.count };
    if (s->has_files) {
        const char *wrong = files_unpack(&w.files, (const uint8_t *)FILES_AT, s->files_size);
        if (!wrong && wasi_folder(&w, w.files.root, "/")) wrong = "there is not enough memory for the files";
        if (wrong) leave(END_REFUSED, 0, wrong);
    }
    void *module = NULL;
    size_t size = 0;
    const char *wrong = engine_open(&module, (const uint8_t *)PROGRAM_AT, s->program_size, s->memory_most);
    const bool opened = !wrong;
    if (opened) wrong = engine_start(module);
    engine_memory(module, &size);
    s->memory = size;
    if (wrong == engine_exit) leave(END_CODE, w.code, NULL);
    leave(!wrong ? END_CODE : opened ? END_TRAP : END_REFUSED, 0, wrong);
}
