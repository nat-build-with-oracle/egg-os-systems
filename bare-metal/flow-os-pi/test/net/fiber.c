// The tasks of Circle on a normal computer: each has a stack of its own, and the address sanitizer gets told
#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/mman.h>
#include <ucontext.h>
#include "fiber.h"

void __sanitizer_start_switch_fiber(void **fake, const void *bottom, size_t size);
void __sanitizer_finish_switch_fiber(void *fake, const void **bottom, size_t *size);
void __lsan_register_root_region(const void *p, size_t size);  // what a sleeping task holds is not lost
void __lsan_unregister_root_region(const void *p, size_t size);

enum { STACK = 256 * 1024 };

struct fiber {
    void *key, *fake;
    ucontext_t at;
    const void *bottom;
    size_t size;
    void (*run)(void *);
    struct fiber *next;
};
static struct fiber first, *current = &first, *before, *all;

static void enter(void)
{
    __sanitizer_finish_switch_fiber(NULL, &before->bottom, &before->size);
    current->run(current->key);
    abort();
}

void fiber_switch(void *key, void (*run)(void *))
{
    struct fiber *to = &first;
    if (key) {
        for (to = all; to && to->key != key; to = to->next);
        if (!to) {
            to = calloc(1, sizeof *to);
            to->key = key;
            to->run = run;
            to->size = STACK;
            to->bottom = mmap(NULL, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (to->bottom == MAP_FAILED) abort();
            __lsan_register_root_region(to->bottom, STACK);
            to->next = all;
            all = to;
            getcontext(&to->at);
            to->at.uc_stack.ss_sp = (void *)to->bottom;
            to->at.uc_stack.ss_size = STACK;
            makecontext(&to->at, enter, 0);
        }
    }
    struct fiber *me = current;
    before = me;
    current = to;
    __sanitizer_start_switch_fiber(&me->fake, to->bottom, to->size);
    swapcontext(&me->at, &to->at);
    __sanitizer_finish_switch_fiber(me->fake, &before->bottom, &before->size);
}

void fiber_end(void *key)
{
    for (struct fiber **p = &all; *p; p = &(*p)->next) {
        if ((*p)->key != key) continue;
        struct fiber *f = *p;
        *p = f->next;
        void *mine;                                            // the sanitizer has a second stack for each of them: it goes, too
        const void *bottom;
        size_t size;
        __sanitizer_start_switch_fiber(&mine, f->bottom, f->size);
        __sanitizer_finish_switch_fiber(f->fake, &bottom, &size);
        __sanitizer_start_switch_fiber(NULL, bottom, size);
        __sanitizer_finish_switch_fiber(mine, NULL, NULL);
        __lsan_unregister_root_region(f->bottom, STACK);
        munmap((void *)f->bottom, STACK);
        free(f);
        return;
    }
}
