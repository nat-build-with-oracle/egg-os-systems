// WAMR behind engine.h
#define V128 WamrV128                                          // a type there, a number in engine.h
#include "wasm_export.h"
#include "wasm_exec_env.h"
#if WASM_ENABLE_AOT != 0
#include "aot_runtime.h"
typedef AOTModule Module;
#else
#include "wasm_runtime.h"
typedef WASMModule Module;
#endif
#undef V128
#include "engine.h"

enum { STACK = 1 << 20 };                                      // for the frames of WebAssembly; compiled code has them on the processor's own
const char engine_name[] = "WAMR 2.4.6 (0fa42119), " WAY;
struct open { uint8_t *bytes; wasm_module_t module; wasm_module_inst_t instance; wasm_exec_env_t env; bool started; };
static char wrong[192];

static uint64_t work_limit;
static size_t memory_limit;
#ifndef CLOCK
bool engine_limits(uint64_t work, size_t memory) { work_limit = work, memory_limit = memory; return WASM_ENABLE_AOT == 0 || !work; }
static void clock_on(void) { }
static bool clock_off(void) { return false; }
#else
// In place of another core that wants the program to end: an interrupt, in the middle of any instruction, sets the flag that WAMR's threads end each other with. The
// loop looks at it at each branch and call. A unit of work: 10 ns, or 10 instructions of QEMU
#define GIC(at) (*(volatile uint32_t *)(0x08000000ul + (at)))  // the interrupts of QEMU's machine "virt"
enum { SET_ENABLE = 0x100, CPU = 0x10000, MASK = 0x10004, WHICH = 0x1000c, DONE = 0x10010, VIRTUAL_TIMER = 27 };
extern const char clock_vectors[];                             // clock.S
uint64_t clock_before;
static uint64_t ticks_left;
static volatile bool rang;

__attribute__((target("general-regs-only"))) void clock_rang(void)
{
    const uint32_t which = GIC(WHICH);
    __asm__ volatile("msr cntv_ctl_el0, xzr; isb");
    GIC(DONE) = which;
    rang = true;
    if (wasm_exec_env_latest) WASM_SUSPEND_FLAGS_FETCH_OR(wasm_exec_env_latest->suspend_flags, WASM_SUSPEND_FLAG_TERMINATE);
}
bool engine_limits(uint64_t work, size_t memory)
{
    work_limit = work, memory_limit = memory;
    if (clock_before) return true;
    __asm__ volatile("mrs %0, vbar_el1; msr vbar_el1, %1; isb" : "=&r"(clock_before) : "r"(clock_vectors));
    GIC(SET_ENABLE) = 1u << VIRTUAL_TIMER, GIC(MASK) = 0xff, GIC(CPU) = 1, GIC(0) = 1;
    return true;
}
static void clock_on(void)
{
    rang = false;
    if (ticks_left) __asm__ volatile("mrs x9, cntvct_el0; add x9, x9, %0; msr cntv_cval_el0, x9; msr cntv_ctl_el0, %1; isb; msr daifclr, #2" : : "r"(ticks_left), "r"(1ul) : "x9", "memory");
}
static bool clock_off(void)                                    // true: it has rung. What is left is for the next call
{
    int64_t left;
    __asm__ volatile("msr daifset, #2; mrs %0, cntv_cval_el0; mrs x9, cntvct_el0; sub %0, %0, x9; msr cntv_ctl_el0, xzr; isb" : "=&r"(left) : : "x9", "memory");
    if (ticks_left) ticks_left = left > 0 ? (uint64_t)left : 1;
    if (rang) strcpy(wrong, "stopped by the clock");
    return rang;
}
#endif

static void host(wasm_exec_env_t env, uint64_t *slots)
{
    const struct host_function *f = wasm_runtime_get_function_attachment(env);
    wasm_module_inst_t instance = wasm_runtime_get_module_inst(env);
    size_t n;
    uint8_t *memory = engine_memory(&(struct open){ .instance = instance }, &n);
    if (!host_call((int)(f - host_functions), memory, n, slots)) wasm_runtime_set_exception(instance, HOST_EXIT);
}

static int users;                                              // modules that are open: with the last one WAMR gives back what it has for all of them
static bool start(void)
{
    static NativeSymbol symbols[80];
    static char types[80][16];
    RuntimeInitArgs all = { .mem_alloc_type = Alloc_With_System_Allocator };                               // os_malloc and so on, in platform.c
    if (users++) return true;
    if (!wasm_runtime_full_init(&all)) { users--; return false; }
    wasm_runtime_set_log_level(WASM_LOG_LEVEL_FATAL);
    for (int i = 0, first = 0; i < host_functions_count; i++) {
        const struct host_function *f = &host_functions[i];
        snprintf(types[i], sizeof *types, "%s%.1s", f->type + 1, *f->type == 'v' ? "" : f->type);
        symbols[i] = (NativeSymbol){ f->name, (void *)host, types[i], (void *)f };
        if (i + 1 < host_functions_count && !strcmp(f->module, f[1].module)) continue;
        if (!wasm_runtime_register_natives_raw(f->module, symbols + first, (uint32_t)(i + 1 - first))) { users--; wasm_runtime_destroy(); return false; }
        first = i + 1;
    }
    return true;
}

static const char *trap(struct open *o)
{
    const char *e = wasm_runtime_get_exception(o->instance), before[] = "Exception: ";
    if (!e) return "it failed without a word";
    snprintf(wrong, sizeof wrong, "%s", strncmp(e, before, sizeof before - 1) ? e : e + sizeof before - 1);
    return wrong;
}

#if WASM_ENABLE_AOT != 0
// What wamrc has made of this module: "build" lets it compile all of them beforehand. Named by their length and CRC. Not counted, like the bytes of a module
#include <arm_acle.h>
#ifndef STORE
#define STORE "/work/compare/engines/wamr/aot"
#endif
void *__real_malloc(size_t);
void __real_free(void *);
long outside(int what, const void *parameters);
static uint8_t *bytes_for(const uint8_t *wasm, size_t *n)
{
    char name[80];
    uint32_t crc = ~0u;
    size_t i = 0;
    uint64_t v;
    for (; i + 8 <= *n; i += 8) memcpy(&v, wasm + i, 8), crc = __crc32d(crc, v);
    for (; i < *n; i++) crc = __crc32b(crc, wasm[i]);
    snprintf(name, sizeof name, STORE "/%zx-%08x", *n, (unsigned)~crc);
    const uint64_t f = (uint64_t)outside(1, (const uint64_t[]){ (uintptr_t)name, 1, strlen(name) });
    if ((int64_t)f < 0) { snprintf(wrong, sizeof wrong, "nothing compiled: %s", name); return NULL; }
    *n = (size_t)outside(12, &f);
    uint8_t *to = __real_malloc(*n + 1);
    if (to) outside(6, (const uint64_t[]){ f, (uintptr_t)to, *n }), to[*n] = 0;
    outside(2, &f);
    if (to && *n > 3 && !memcmp(to, "no: ", 4)) { snprintf(wrong, sizeof wrong, "wamrc: %s", to + 4); __real_free(to); return NULL; }
    return to;
}
static void give_back(uint8_t *bytes) { __real_free(bytes); }
#else
// The classic interpreter writes into the module, so it gets a copy. The fast one makes its own code from it and is then done with it
static uint8_t *bytes_for(const uint8_t *wasm, size_t *n)
{
    uint8_t *copy = WASM_ENABLE_FAST_INTERP ? (uint8_t *)wasm : malloc(*n);
    if (!copy) strcpy(wrong, "no memory");
    return WASM_ENABLE_FAST_INTERP || !copy ? copy : memcpy(copy, wasm, *n);
}
static void give_back(uint8_t *bytes) { if (!WASM_ENABLE_FAST_INTERP) free(bytes); }
#endif

const char *engine_open(void **module, const uint8_t *wasm, size_t n)
{
    struct open *o = *module = calloc(1, sizeof *o);
    if (!o || !(o->started = start())) return "no memory";
    if (!(o->bytes = bytes_for(wasm, &n))) return wrong;
    LoadArgs load = { .name = "", .wasm_binary_freeable = WASM_ENABLE_FAST_INTERP || WASM_ENABLE_AOT };
    if (!(o->module = wasm_runtime_load_ex(o->bytes, (uint32_t)n, &load, wrong, sizeof wrong))) return wrong;
    // It would only trap at the moment when a function that nobody has is called
    for (int i = 0, all = wasm_runtime_get_import_count(o->module); i < all; i++) {
        wasm_import_t import;
        wasm_runtime_get_import_type(o->module, i, &import);
        if (!import.linked) { snprintf(wrong, sizeof wrong, "unknown import: %.60s %.60s", import.module_name, import.name); return wrong; }
    }
    // max_memory_pages does not hold back a memory that is larger from the beginning
    const Module *m = (const Module *)o->module;
    for (uint32_t i = 0; memory_limit && i < m->memory_count; i++)
        if ((uint64_t)m->memories[i].init_page_count * m->memories[i].num_bytes_per_page > memory_limit) return "more memory than it may have";
    InstantiationArgs args = { .default_stack_size = STACK, .max_memory_pages = (uint32_t)(memory_limit >> 16) };
#ifdef CLOCK
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    ticks_left = !work_limit || work_limit >> 36 ? 0 : work_limit * hz / 100000000 + 1;
#else
    wasm_exec_env_instructions = work_limit ? (int64_t)work_limit : -1;
#endif
    clock_on();                                                // the start function runs in there
    o->instance = wasm_runtime_instantiate_ex(o->module, &args, wrong, sizeof wrong);
    if (clock_off() || !o->instance) return wrong;
    return (o->env = wasm_runtime_create_exec_env(o->instance, STACK)) ? NULL : "no memory";
}

static uint8_t type_of(wasm_valkind_t kind)
{
    static const uint8_t numbers[] = { [WASM_I32] = I32, [WASM_I64] = I64, [WASM_F32] = F32, [WASM_F64] = F64, [WASM_V128] = V128 };
    return kind == WASM_EXTERNREF ? EXTERNREF : kind == WASM_FUNCREF ? FUNCREF : kind <= WASM_V128 ? numbers[kind] : 0;
}
static int cells(uint32_t type) { return type == V128 ? 4 : type == I32 || type == F32 || type == FUNCREF ? 1 : 2; }         // of 32 bits. An externref is a pointer

const char *engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count)
{
    struct open *o = module;
    wasm_function_inst_t f = wasm_runtime_lookup_function(o->instance, name);
    if (!f) return "no function";
    if (wasm_func_get_param_count(f, o->instance) != (uint32_t)count) return "no function with so many arguments";
    uint32_t all[24 * 4], n = 0;
    wasm_valkind_t kinds[16];
    for (int i = 0; i < count; n += (uint32_t)cells(args[i++].type)) {
        uint64_t v[2];
        memcpy(v, args[i].as.v128, 16);
        if (args[i].type == EXTERNREF) v[0] = args[i].null ? ~0ull : args[i].as.ref + 1;                     // so it goes in; to nothing it comes back as 0
        if (args[i].type == FUNCREF) v[0] = args[i].null ? NULL_REF : args[i].as.ref;
        memcpy(all + n, v, 4 * (size_t)cells(args[i].type));
    }
    wasm_runtime_clear_exception(o->instance);
    clock_on();
    const bool ran = wasm_runtime_call_wasm(o->env, f, n, all);
    if (clock_off()) return wrong;
    if (!ran) return trap(o);
    *results_count = (int)wasm_func_get_result_count(f, o->instance);
    if (*results_count > 16) return "more than 16 results";
    wasm_func_get_result_types(f, o->instance, kinds);
    for (int i = n = 0; i < *results_count; n += (uint32_t)cells(results[i++].type)) {
        results[i].type = type_of(kinds[i]);
        memcpy(results[i].as.v128, all + n, 4 * (size_t)cells(results[i].type));
        if (results[i].type == FUNCREF) results[i].null = results[i].as.i32 == NULL_REF;
        if (results[i].type == EXTERNREF) results[i].null = !results[i].as.ref, results[i].as.ref--;
    }
    return NULL;
}

const char *engine_global(void *module, const char *name, struct value *result)
{
    wasm_global_inst_t g;
    if (!wasm_runtime_get_export_global_inst(((struct open *)module)->instance, name, &g)) return "no global";
    result->type = type_of(g.kind);
    memcpy(result->as.v128, g.global_data, 4 * (size_t)(g.kind == WASM_EXTERNREF ? 1 : cells(result->type)));
    return NULL;
}

uint8_t *engine_memory(void *module, size_t *n)
{
    wasm_module_inst_t instance = ((struct open *)module)->instance;
    wasm_memory_inst_t m = instance ? wasm_runtime_get_default_memory(instance) : NULL;
    *n = m ? wasm_memory_get_cur_page_count(m) * wasm_memory_get_bytes_per_page(m) : 0;
    return m ? wasm_memory_get_base_address(m) : NULL;
}

void engine_close(void *module)
{
    struct open *o = module;
    if (o->env) wasm_runtime_destroy_exec_env(o->env);
    if (o->instance) wasm_runtime_deinstantiate(o->instance);
    if (o->module) wasm_runtime_unload(o->module);
    if (o->bytes) give_back(o->bytes);
    if (o->started && !--users) wasm_runtime_destroy();
    free(o);
}

#if WASM_ENABLE_INTERP != 0
// The loop is there twice: as in a release, and one that looks for a limit. The looking is what costs, not the limit, so a program without one uses the other
// loop. The loader puts addresses of the loop into the code of the fast interpreter, so it has to know beforehand
#define LOOP(name) void name##_call(WASMModuleInstance *, WASMExecEnv *, WASMFunctionInstance *, uint32, uint32 *); void **name##_table(void);
LOOP(plain) LOOP(limited)
void wasm_interp_call_wasm(WASMModuleInstance *i, WASMExecEnv *env, WASMFunctionInstance *f, uint32 argc, uint32 argv[])
{
    (work_limit ? limited_call : plain_call)(i, env, f, argc, argv);
}
#if WASM_ENABLE_FAST_INTERP != 0
void **wasm_interp_get_handle_table(void) { return (work_limit ? limited_table : plain_table)(); }
#endif
#endif
