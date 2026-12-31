// toywasm's lib/ behind engine.h
#include "engine.h"
#include "cell.h"
#include "exec_context.h"
#include "host_instance.h"
#include "instance.h"
#include "load_context.h"
#include "mem.h"
#include "module.h"
#include "xlog.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const char engine_name[] = "toywasm v76 (0462f000), " WAY;
enum { STACKS = 1 << 20, REST = 32 << 20 };                    // bytes for what calls need, and with a limit for the memory also for all the rest: tables, what it knows about the code

struct link { struct host_instance instance; struct open *open; struct funcinst function; int number; };
struct open {
    struct mem_context all, stacks;                            // its heap counts what a module takes, and has a limit
    struct module *module;
    struct import_object *imports;
    struct link *links;
    struct instance *instance;
    uint64_t work;
    char wrong[120];
};

static uint64_t work_limit;
static size_t memory_limit;
bool engine_limits(uint64_t work, size_t memory) { work_limit = work, memory_limit = memory; return true; }

int clock_gettime(clockid_t id, struct timespec *t)            // it wants to look about 20 times in a second whether it has to stop
{
    uint64_t ticks, hz;
    (void)id;
    asm volatile("mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(ticks), "=r"(hz));
    t->tv_sec = (time_t)(ticks / hz), t->tv_nsec = (long)(ticks % hz * 1000000000 / hz);
    return 0;
}

void xlog_error(const char *format, ...) { (void)format; }     // says nothing that is not in the report, too

int vasprintf(char **to, const char *format, va_list list)     // for the report. That of newlib takes its memory past the malloc that everybody else uses
{
    va_list again;
    va_copy(again, list);
    const int n = vsnprintf(NULL, 0, format, list);
    if (n >= 0 && (*to = malloc((size_t)n + 1))) vsnprintf(*to, (size_t)n + 1, format, again);
    va_end(again);
    return n >= 0 && *to ? n : -1;
}

static const char *wrong(struct open *o, int error, const struct report *r)
{
    if (!error) return NULL;
    if (!r->msg && error == ENOMEM) return "no memory";
    if (r->msg) snprintf(o->wrong, sizeof o->wrong, "%s", r->msg);
    else snprintf(o->wrong, sizeof o->wrong, "error %d", error);
    return o->wrong;
}

// It counts taken branches, calls and returns, not instructions, and looks at *intrp each check_interval of them. A flag that is always set makes a budget of that.
// So many instructions come between two of them: 10 to 19 in coremark, fib, words and hello, 63 to 129 in frame, sha and nbody
enum { ROUND = 1000, INSTRUCTIONS = 16 };
static void begin(struct open *o, struct exec_context *c)
{
    static const atomic_uint always = 1;
    if (!work_limit) return;
    const uint64_t left = o->work / INSTRUCTIONS;
    c->intrp = &always;
    c->check_interval = left < ROUND ? (uint32_t)left + 2 : ROUND;
}

static const char *run(struct open *o, struct exec_context *c, int error)
{
    while (IS_RESTARTABLE(error)) {
        if (error == ETOYWASMUSERINTERRUPT) {
            const uint64_t did = (uint64_t)c->check_interval * INSTRUCTIONS;
            if (o->work <= did) return "out of work";
            o->work -= did;
            begin(o, c);
        }
        error = instance_execute_continue(c);
    }
    if (error == ETOYWASMTRAP && c->trap.trapid == TRAP_VOLUNTARY_EXIT) return HOST_EXIT;
    if (error == ENOMEM && !c->report->msg) return "no memory for the stack";      // STACKS is used up: too many calls in each other
    return wrong(o, error, c->report);
}

static int host(struct exec_context *c, struct host_instance *instance, const struct functype *type, const struct cell *from, struct cell *to)
{
    const struct link *l = (const struct link *)instance;
    struct val v[10] = { };
    uint64_t slots[10];
    size_t size;
    vals_from_cells(v, from, &type->parameter);
    for (uint32_t i = 0; i < type->parameter.ntypes; i++) slots[i] = v[i].u.i64;
    uint8_t *memory = engine_memory(l->open, &size);
    if (size && !memory) return ENOMEM;
    if (!host_call(l->number, memory, size, slots)) return trap_with_id(c, TRAP_VOLUNTARY_EXIT, HOST_EXIT);
    if (type->result.ntypes) v->u.i64 = slots[0], vals_to_cells(v, to, &type->result);
    return 0;
}

static bool is(const struct name *n, const char *s) { return n->nbytes == strlen(s) && !memcmp(n->data, s, n->nbytes); }

static const char *link(struct open *o)
{
    const struct module *m = o->module;
    if (!m->nimports) return NULL;
    if (import_object_alloc(&o->all, m->nimports, &o->imports) || !(o->links = mem_calloc(&o->all, m->nimports, sizeof *o->links))) return "no memory";
    for (uint32_t i = 0; i < m->nimports; i++) {
        const struct import *im = &m->imports[i];
        struct link *l = &o->links[i];
        while (l->number < host_functions_count && !(is(&im->module_name, host_functions[l->number].module) && is(&im->name, host_functions[l->number].name))) l->number++;
        if (im->desc.type != EXTERNTYPE_FUNC || l->number == host_functions_count) return "unknown import";
        const char *t = host_functions[l->number].type;        // "i(iI)", and here "(iI)i"
        char type[24];
        struct functype *ft;
        snprintf(type, sizeof type, "%s%.*s", t + 1, *t != 'v', t);
        if (functype_from_string(&o->all, type, &ft)) return "no memory";
        l->open = o;
        l->function = (struct funcinst){ .is_host = true, .u.host = { .instance = &l->instance, .type = ft, .func = host } };
        o->imports->entries[i] = (struct import_object_entry){ .module_name = &im->module_name, .name = &im->name, .type = EXTERNTYPE_FUNC, .u.func = &l->function };
    }
    return NULL;
}

static const char *bound(struct module *m)                     // each memory may have what it begins with, and its part of what is left
{
    size_t least = 0;
    for (uint32_t i = 0; i < m->nmems; i++) least += (size_t)m->mems[i].lim.min << memtype_page_shift(&m->mems[i]);
    if (least > memory_limit) return "it wants more memory than it may have";
    for (uint32_t i = 0; i < m->nmems; i++) {
        struct limits *l = &m->mems[i].lim;
        const size_t most = l->min + ((memory_limit - least) / m->nmems >> memtype_page_shift(&m->mems[i]));
        if (most < l->max) l->max = (uint32_t)most;
    }
    return NULL;
}

const char *engine_open(void **module, const uint8_t *wasm, size_t n)
{
    struct open *o = calloc(1, sizeof *o);
    if (!(*module = o)) return "no memory";
    o->work = work_limit;
    mem_context_init(&o->all);
    mem_context_init(&o->stacks);
    o->stacks.parent = &o->all;
    if (mem_context_setlimit(&o->stacks, STACKS) || (memory_limit && mem_context_setlimit(&o->all, memory_limit + REST))) return "no memory";
    struct load_context l;
    load_context_init(&l, &o->all);
    const char *no = wrong(o, module_create(&o->module, wasm, wasm + n, &l), &l.report);
    load_context_clear(&l);
    if (no || (memory_limit && (no = bound(o->module))) || (no = link(o))) return no;
    struct report r;
    report_init(&r);
    no = wrong(o, instance_create_no_init(&o->all, o->module, &o->instance, o->imports, &r), &r);
    report_clear(&r);
    if (no) return no;
    struct exec_context c;
    exec_context_init(&c, o->instance, &o->stacks);
    begin(o, &c);
    no = run(o, &c, instance_execute_init(&c));
    exec_context_clear(&c);
    return no;
}

const char *engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count)
{
    struct open *o = module;
    struct name n;
    struct val v[24];
    uint32_t f;
    set_name_cstr(&n, name);
    if (module_find_export(o->module, &n, EXTERNTYPE_FUNC, &f)) return "no function";
    const struct functype *t = module_functype(o->module, f);
    if (t->parameter.ntypes != (uint32_t)count || t->result.ntypes > 16) return "no function with so many arguments or results";
    for (int i = 0; i < count; i++) {
        if (args[i].type != t->parameter.types[i] || (args[i].type == FUNCREF && !args[i].null)) return "no function with such arguments";
        memcpy(&v[i], &args[i].as, sizeof args[i].as < sizeof v[i] ? sizeof args[i].as : sizeof v[i]);
        if (args[i].type == FUNCREF || args[i].type == EXTERNREF) v[i].u.externref = args[i].null ? NULL : (void *)(uintptr_t)(args[i].as.ref + 1);     // 0 is the reference to nothing
    }
    struct exec_context c;
    exec_context_init(&c, o->instance, &o->stacks);
    begin(o, &c);
    const char *no = wrong(o, exec_push_vals(&c, &t->parameter, v), c.report);
    if (!no) no = run(o, &c, instance_execute_func(&c, f, &t->parameter, &t->result));
    if (!no) {
        exec_pop_vals(&c, &t->result, v);
        *results_count = (int)t->result.ntypes;
        for (int i = 0; i < *results_count; i++) {
            results[i].type = t->result.types[i];
            memcpy(&results[i].as, &v[i], sizeof results[i].as < sizeof v[i] ? sizeof results[i].as : sizeof v[i]);
            if (results[i].type == FUNCREF || results[i].type == EXTERNREF) results[i].null = !v[i].u.externref, results[i].as.ref--;
        }
    }
    exec_context_clear(&c);
    return no;
}

const char *engine_global(void *module, const char *name, struct value *result)
{
    struct open *o = module;
    struct name n;
    struct val v;
    uint32_t g;
    set_name_cstr(&n, name);
    if (module_find_export(o->module, &n, EXTERNTYPE_GLOBAL, &g)) return "no global";
    global_get(VEC_ELEM(o->instance->globals, g), &v);
    result->type = module_globaltype(o->module, g)->t;
    memcpy(&result->as, &v, sizeof result->as < sizeof v ? sizeof result->as : sizeof v);
    return NULL;
}

uint8_t *engine_memory(void *module, size_t *n)
{
    const struct open *o = module;
    *n = 0;
    if (!o->instance || !o->instance->mems.lsize) return NULL;
    struct meminst *m = VEC_ELEM(o->instance->mems, 0);
    *n = (size_t)m->size_in_pages << memtype_page_shift(m->type);
    void *last;                                                // it allocates only as far as the program has touched, and somebody else may touch all of it
    if (*n && m->allocated < *n && memory_instance_getptr2(m, (uint32_t)(*n - 1), 0, 1, &last, NULL)) return NULL;
    return m->data;
}

void engine_close(void *module)
{
    struct open *o = module;
    if (o->instance) instance_destroy(o->instance);
    for (uint32_t i = 0; o->links && i < o->module->nimports; i++) if (o->links[i].open) functype_free(&o->all, (struct functype *)o->links[i].function.u.host.type);
    if (o->links) mem_free(&o->all, o->links, o->module->nimports * sizeof *o->links);
    if (o->imports) import_object_destroy(&o->all, o->imports);
    if (o->module) module_destroy(&o->all, o->module);
    mem_context_clear(&o->stacks);
    mem_context_clear(&o->all);
    free(o);
}
