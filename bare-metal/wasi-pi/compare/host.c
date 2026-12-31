// The comparison of the engines, on a processor without an operating system: QEMU's machine "virt" with a Cortex-A53. The files come from the computer outside.
//   run FILE.wasm [ARGUMENT ...]    calls _start, and says what it took
//   limited WORK MEMORY FILE.wasm   the same with limits: see engine_limits
//   broken FILE FROM                many broken modules in one file: opens each of them and, if it opens and the engine has limits, runs it. FROM: begins with this one
//   spec FILE                       a script of tools/spec.py, made from the official tests: spec.c
// QEMU runs with -icount shift=0: each instruction takes 1 ns of its time. So the clock of the processor counts instructions, the same number each time
#include "engine.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

long outside(int what, const void *parameters);                // start.S
enum { OPEN = 1, WRITE = 5, READ = 6, LENGTH = 12, COMMAND = 0x15, EXIT = 0x18 };
extern char heap_start[], heap_end[];
int spec(const uint8_t *script, size_t n);

// ---- what the C library wants from below

static long console(void)
{
    static long it;
    static const char tt[] = ":tt";
    if (!it) it = outside(OPEN, (const uint64_t[]){ (uintptr_t)tt, 4, 3 });
    return it;
}
int _write(int fd, const char *from, int n) { (void)fd; outside(WRITE, (const uint64_t[]){ (uint64_t)console(), (uintptr_t)from, (uint64_t)n }); return n; }
void _exit(int code) { for (;;) outside(EXIT, (const uint64_t[]){ 0x20026, (uint64_t)code }); }
void outside_exit(int code) { fflush(stdout); _exit(code); }
void *_sbrk(ptrdiff_t n)
{
    static char *end = heap_start;
    if (n > heap_end - end) return (void *)-1;
    char *was = end;
    end += n;
    return was;
}
int _read(int fd, char *to, int n) { (void)fd, (void)to, (void)n; return 0; }
int _close(int fd) { (void)fd; return 0; }
int _lseek(int fd, int to, int from) { (void)fd, (void)to, (void)from; return 0; }
int _fstat(int fd, struct stat *s) { (void)fd; s->st_mode = S_IFCHR; return 0; }
int _isatty(int fd) { (void)fd; return 1; }
int _getpid(void) { return 1; }
int _kill(int pid, int signal) { (void)pid; printf("CRASH: signal %d\n", signal); outside_exit(3); return 0; }

void crashed(uint64_t why, uint64_t at, uint64_t address, uint64_t stack)
{
    printf("CRASH: esr %#llx at %#llx, address %#llx, stack %#llx\n", (unsigned long long)why, (unsigned long long)at, (unsigned long long)address, (unsigned long long)stack);
    outside_exit(3);
}

// ---- the memory that an engine takes

static size_t used, peak;
void *__real_malloc(size_t), *__real_realloc(void *, size_t), *__real_calloc(size_t, size_t), *__real_memalign(size_t, size_t);
void __real_free(void *);

static void *took(void *p)
{
    if (p && (used += malloc_usable_size(p)) > peak) peak = used;
    return p;
}
void *__wrap_malloc(size_t n) { return took(__real_malloc(n)); }
void *__wrap_calloc(size_t n, size_t m) { return took(__real_calloc(n, m)); }
void *__wrap_memalign(size_t to, size_t n) { return took(__real_memalign(to, n)); }
void *__wrap_aligned_alloc(size_t to, size_t n) { return took(__real_memalign(to, n)); }
int __wrap_posix_memalign(void **p, size_t to, size_t n) { return (*p = took(__real_memalign(to, n))) ? 0 : 12; }
void __wrap_free(void *p) { if (p) used -= malloc_usable_size(p); __real_free(p); }
void *__wrap_realloc(void *p, size_t n)
{
    const size_t old = p ? malloc_usable_size(p) : 0;
    void *q = __real_realloc(p, n);
    if (!q && n) return NULL;
    if (q == p) used -= old, took(q);
    else took(q), used -= old;                                 // for a moment both were there
    return q;
}

// ---- WASI, as far as the programs here need it. The rest answers ENOSYS

#define WASI(F) \
    F(args_get, "i(ii)") F(args_sizes_get, "i(ii)") F(environ_get, "i(ii)") F(environ_sizes_get, "i(ii)") F(clock_res_get, "i(ii)") F(clock_time_get, "i(iIi)") \
    F(fd_advise, "i(iIIi)") F(fd_allocate, "i(iII)") F(fd_close, "i(i)") F(fd_datasync, "i(i)") F(fd_fdstat_get, "i(ii)") F(fd_fdstat_set_flags, "i(ii)") \
    F(fd_fdstat_set_rights, "i(iII)") F(fd_filestat_get, "i(ii)") F(fd_filestat_set_size, "i(iI)") F(fd_filestat_set_times, "i(iIIi)") F(fd_pread, "i(iiiIi)") \
    F(fd_prestat_get, "i(ii)") F(fd_prestat_dir_name, "i(iii)") F(fd_pwrite, "i(iiiIi)") F(fd_read, "i(iiii)") F(fd_readdir, "i(iiiIi)") F(fd_renumber, "i(ii)") \
    F(fd_seek, "i(iIii)") F(fd_sync, "i(i)") F(fd_tell, "i(ii)") F(fd_write, "i(iiii)") F(path_create_directory, "i(iii)") F(path_filestat_get, "i(iiiii)") \
    F(path_filestat_set_times, "i(iiiiIIi)") F(path_link, "i(iiiiiii)") F(path_open, "i(iiiiiIIii)") F(path_readlink, "i(iiiiii)") F(path_remove_directory, "i(iii)") \
    F(path_rename, "i(iiiiii)") F(path_symlink, "i(iiiii)") F(path_unlink_file, "i(iii)") F(poll_oneoff, "i(iiii)") F(proc_exit, "v(i)") F(proc_raise, "i(i)") \
    F(random_get, "i(ii)") F(sched_yield, "i()") F(sock_accept, "i(iii)") F(sock_recv, "i(iiiiii)") F(sock_send, "i(iiiii)") F(sock_shutdown, "i(ii)")
#define NUMBER(name, type) name,
#define ENTRY(name, type) { "wasi_snapshot_preview1", #name, type },
enum { WASI(NUMBER) SPECTEST };
const struct host_function host_functions[] = {
    WASI(ENTRY)
    { "spectest", "print", "v()" }, { "spectest", "print_i32", "v(i)" }, { "spectest", "print_i64", "v(I)" }, { "spectest", "print_f32", "v(f)" }, { "spectest", "print_f64", "v(F)" },
    { "spectest", "print_i32_f32", "v(if)" }, { "spectest", "print_f64_f64", "v(FF)" },
};
const int host_functions_count = sizeof host_functions / sizeof *host_functions;
int host_exit_code = -1;
static bool quiet;
static char *words[32];                                        // the program and its arguments
static int words_count;

static uint64_t clock_now(void)                                // in instructions, and for the program in ns
{
    uint64_t ticks, hz;
    asm volatile("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(ticks), "=r"(hz));
    return ticks * (1000000000 / hz);
}

bool host_call(int number, uint8_t *memory, size_t size, uint64_t *s)
{
    enum { OK = 0, EBADF = 8, EFAULT = 21, EINVAL = 28, ENOSYS = 52, ESPIPE = 70 };
    #define AT(address, n) ({ const uint64_t a = (uint32_t)(address), m = (n); if (a > size || m > size - a) { s[0] = EFAULT; return true; } memory + a; })
    #define PUT(address, type, value) do { const type v = (type)(value); memcpy(AT(address, sizeof v), &v, sizeof v); } while (0)
    static uint64_t dice = 88172645463325252;
    if (number >= SPECTEST) return true;
    uint32_t answer = OK;
    switch (number) {
    case args_sizes_get: {
        size_t n = 0;
        for (int i = 0; i < words_count; i++) n += strlen(words[i]) + 1;
        PUT(s[0], uint32_t, words_count);
        PUT(s[1], uint32_t, n);
        break;
    }
    case args_get: {
        uint32_t to = (uint32_t)s[1];
        for (int i = 0; i < words_count; i++) {
            const size_t n = strlen(words[i]) + 1;
            PUT(s[0] + 4 * (unsigned)i, uint32_t, to);
            memcpy(AT(to, n), words[i], n);
            to += (uint32_t)n;
        }
        break;
    }
    case environ_sizes_get: PUT(s[0], uint32_t, 0); PUT(s[1], uint32_t, 0); break;
    case environ_get: case sched_yield: break;
    case clock_res_get: PUT(s[1], uint64_t, 16); break;
    case clock_time_get: PUT(s[2], uint64_t, 1798416000000000000 + clock_now()); break;
    case random_get:
        for (uint32_t i = 0; i < (uint32_t)s[1]; i++) {
            dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17;
            PUT(s[0] + i, uint8_t, dice);
        }
        break;
    case fd_write: case fd_read: {
        uint32_t all = 0;
        if ((uint32_t)s[0] > 2) { answer = EBADF; break; }
        for (uint32_t i = 0; i < (uint32_t)s[2] && number == fd_write; i++) {
            uint32_t piece[2];
            memcpy(piece, AT(s[1] + 8 * i, 8), 8);
            const char *from = (const char *)AT(piece[0], piece[1]);
            if (!quiet) _write(1, from, (int)piece[1]);
            all += piece[1];
        }
        PUT(s[3], uint32_t, all);
        break;
    }
    case fd_fdstat_get:
        if ((uint32_t)s[0] > 2) { answer = EBADF; break; }
        memset(AT(s[1], 24), 0, 24);
        PUT(s[1], uint8_t, 2);                                 // a terminal
        PUT(s[1] + 8, uint64_t, 1 << 1 | 1 << 6);              // to read and to write
        break;
    case fd_seek: answer = (uint32_t)s[0] > 2 ? EBADF : ESPIPE; break;
    case fd_close: case fd_prestat_get: case fd_prestat_dir_name: answer = EBADF; break;
    case proc_exit: host_exit_code = (int)s[0]; return false;
    default: answer = ENOSYS;
    }
    s[0] = answer;
    return true;
}

// ---- one program

static uint8_t *file(const char *name, size_t *n)
{
    const long f = outside(OPEN, (const uint64_t[]){ (uintptr_t)name, 1, strlen(name) });
    if (f < 0) { printf("there is no file %s\n", name); outside_exit(2); }
    *n = (size_t)outside(LENGTH, (const uint64_t[]){ (uint64_t)f });
    uint8_t *to = __real_malloc(*n + 64);
    outside(READ, (const uint64_t[]){ (uint64_t)f, (uintptr_t)to, *n });
    return to;
}

static int run(const char *name)
{
    size_t n, linear = 0;
    const uint8_t *wasm = file(name, &n);
    void *module = NULL;
    struct value results[16];
    int count = 16;
    used = peak = 0;
    const uint64_t a = clock_now();
    const char *wrong = engine_open(&module, wasm, n);
    const uint64_t b = clock_now();
    const size_t opened = peak;
    if (!wrong) wrong = engine_call(module, "_start", NULL, 0, results, &count);
    const uint64_t c = clock_now();
    if (host_exit_code >= 0) wrong = NULL;
    if (module) engine_memory(module, &linear);
    char say[160] = "";
    for (size_t i = 0; wrong && wrong[i] && i < sizeof say - 1; i++) say[i] = wrong[i] == '"' || wrong[i] == '\\' || wrong[i] < ' ' ? '\'' : wrong[i];
    const size_t top = peak;
    if (module) engine_close(module);
    printf("\nRESULT {\"engine\": \"%s\", \"wrong\": \"%s\", \"exit\": %d, \"open\": %llu, \"run\": %llu, \"opened\": %zu, \"peak\": %zu, \"linear\": %zu, \"left\": %zu}\n",
           engine_name, say, host_exit_code < 0 ? 0 : host_exit_code, (unsigned long long)(b - a), (unsigned long long)(c - b), opened, top, linear, used);
    return wrong != NULL;
}

static int broken(const char *name, unsigned from)
{
    size_t n;
    const uint8_t *at = file(name, &n);
    uint32_t count, size;
    unsigned refused = 0, opened = 0, leaks = 0;
    const bool limits = engine_limits(1000000, 64 << 20);
    memcpy(&count, at, 4);
    at += 4;
    quiet = true;
    used = 0;
    for (unsigned i = 0; i < count; i++, at += size) {
        memcpy(&size, at, 4);
        at += 4;
        if (i < from) continue;
        char where[16];
        _write(1, where, snprintf(where, sizeof where, "AT %u\n", i));
        void *module = NULL;
        const size_t before = used;
        if (engine_open(&module, at, size)) refused++;
        else {
            struct value results[16];
            int k = 16;
            opened++;
            if (limits) engine_call(module, "_start", NULL, 0, results, &k);
        }
        if (module) engine_close(module);
        leaks += used != before;
    }
    printf("\nRESULT {\"engine\": \"%s\", \"refused\": %u, \"opened\": %u, \"ran\": %s, \"leaks\": %u}\n", engine_name, refused, opened, limits ? "true" : "false", leaks);
    return 0;
}

int main(void)
{
    static char line[1024];
    char *all[34];
    int count = 0;
    outside(COMMAND, (const uint64_t[]){ (uintptr_t)line, sizeof line });
    for (char *w = strtok(line, " "); w && count < 34; w = strtok(NULL, " ")) all[count++] = w;
    if (count >= 3 && !strcmp(all[1], "run")) {
        for (int i = 2; i < count; i++) words[words_count++] = all[i];
        outside_exit(run(all[2]));
    }
    if (count == 5 && !strcmp(all[1], "limited")) {
        words[words_count++] = all[4];
        if (!engine_limits(strtoull(all[2], NULL, 10), strtoull(all[3], NULL, 10))) {
            printf("\nRESULT {\"engine\": \"%s\", \"limits\": false}\n", engine_name);
            outside_exit(0);
        }
        outside_exit(run(all[4]));
    }
    if (count == 4 && !strcmp(all[1], "broken")) outside_exit(broken(all[2], (unsigned)atoi(all[3])));
    if (count == 3 && !strcmp(all[1], "spec")) {
        size_t n;
        const uint8_t *script = file(all[2], &n);
        outside_exit(spec(script, n));
    }
    printf("run FILE.wasm [ARGUMENT ...] | limited WORK MEMORY FILE.wasm | broken FILE FROM | spec FILE\n");
    outside_exit(2);
}
