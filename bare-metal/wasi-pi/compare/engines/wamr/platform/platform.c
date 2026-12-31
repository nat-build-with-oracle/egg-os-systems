// The layer below WAMR for a processor without an operating system: all of its memory comes from malloc, and there is one thread
#include "platform_api_vmcore.h"
#include "platform_api_extension.h"
#include <malloc.h>

extern uint8 heap_end[];                                       // the lowest address of the stack

int bh_platform_init(void) { return 0; }
void bh_platform_destroy(void) { }

void *os_malloc(unsigned n) { return malloc(n); }
void *os_realloc(void *p, unsigned n) { return realloc(p, n); }
void os_free(void *p) { free(p); }

int os_vprintf(const char *format, va_list all) { return vprintf(format, all); }
int os_printf(const char *format, ...)
{
    va_list all;
    va_start(all, format);
    const int n = vprintf(format, all);
    va_end(all);
    return n;
}

uint64 os_time_get_boot_us(void)
{
    uint64 ticks, hz;
    __asm__ volatile("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(ticks), "=r"(hz));
    return ticks / hz * 1000000 + ticks % hz * 1000000 / hz;
}
uint64 os_time_thread_cputime_us(void) { return os_time_get_boot_us(); }

korp_tid os_self_thread(void) { return 1; }
uint8 *os_thread_get_stack_boundary(void) { return heap_end; }
void os_thread_jit_write_protect_np(bool enabled) { (void)enabled; }
int os_mutex_init(korp_mutex *m) { *m = 0; return 0; }
int os_mutex_destroy(korp_mutex *m) { (void)m; return 0; }
int os_mutex_lock(korp_mutex *m) { (void)m; return 0; }
int os_mutex_unlock(korp_mutex *m) { (void)m; return 0; }

// Whole pages, full of zeros. WAMR rounds the size of a linear memory up to a page after it has asked for it (wasm_memory.c), so a shorter block would let a
// program write behind it. Code wants the page's alignment too: only then is it known beforehand where an ADRP will lie in its page
static size_t pages(size_t n) { return (n + 4095) & ~(size_t)4095; }
void *os_mmap(void *hint, size_t n, int prot, int flags, os_file_handle file)
{
    (void)hint, (void)prot, (void)flags, (void)file;
    void *p = pages(n) < n ? NULL : memalign(4096, pages(n));
    return p ? memset(p, 0, pages(n)) : NULL;
}
void os_munmap(void *p, size_t n) { (void)n; free(p); }
int os_mprotect(void *p, size_t n, int prot) { (void)p, (void)n, (void)prot; return 0; }
void *os_mremap(void *old, size_t was, size_t now)             // where it is if there is room behind it
{
    uint8 *p = pages(now) < now ? NULL : realloc(old, pages(now));
    if (p && now > was) memset(p + pages(was), 0, pages(now) - pages(was));
    return p;
}

void os_dcache_flush(void) { }
void os_icache_flush(void *start, size_t n) { __builtin___clear_cache((char *)start, (char *)start + n); }
int os_dumps_proc_mem_info(char *to, unsigned n) { (void)to, (void)n; return -1; }
os_raw_file_handle os_invalid_raw_handle(void) { return -1; }
