// wasm3 behind engine.h. Its gas stops a program that goes on for ever; with SUSPEND a clock does, and nothing gets counted
#include "engine.h"
#include "wasm3.h"
#include <stdlib.h>
#include <string.h>

struct open { IM3Environment environment; IM3Runtime runtime; IM3Module module; uint64_t left; };
static uint64_t work_limit;
static size_t memory_limit;

#ifdef SUSPEND
#ifdef LIMITS
const char engine_name[] = "wasm3 " M3_VERSION " (28ecb9af), interpreter, stopped by a clock, with limits.patch";
#else
const char engine_name[] = "wasm3 " M3_VERSION " (28ecb9af), interpreter, stopped by a clock";
#endif
enum { SET_ENABLE = 0x100, CPU = 0x10000, MASK = 0x10004, WHICH = 0x1000c, DONE = 0x10010, CLOCK = 27 };
#define GIC(at) (*(volatile uint32_t *)(0x08000000ul + (at)))  // the interrupts of QEMU's machine "virt"
extern const char clock_vectors[];                             // clock.S
uint64_t clock_before;
static IM3Runtime running;

// In an interrupt, in the middle of any instruction of the program. All it does is to set a flag, so it could be another core, too
void clock_rang(void)
{
    const uint32_t which = GIC(WHICH);
    asm volatile("msr cntv_ctl_el0, xzr; isb");
    GIC(DONE) = which;
    m3_RequestSuspend(running);
}

static void clock_on(struct open *o)
{
    if (!o->left) return;
    running = o->runtime;
    asm volatile("mrs x9, cntvct_el0; add x9, x9, %0; msr cntv_cval_el0, x9; msr cntv_ctl_el0, %1; isb; msr daifclr, #2" : : "r"(o->left), "r"(1ul) : "x9", "memory");
}

static M3Result clock_off(struct open *o, M3Result wrong)
{
    uint64_t left;
    asm volatile("msr daifset, #2; mrs %0, cntv_cval_el0; mrs x9, cntvct_el0; sub %0, %0, x9; msr cntv_ctl_el0, xzr; isb" : "=r"(left) : : "x9", "memory");
    if (o->left) o->left = (int64_t)left > 0 ? left : 1;       // what is left is for the next call
    return wrong == m3Err_continuationSuspended || wrong == m3Err_trapOutOfGas ? "stopped by the clock" : wrong;       // the second one comes from limits.patch
}

bool engine_limits(uint64_t work, size_t memory)
{
    work_limit = work, memory_limit = memory;
    if (clock_before) return true;
    asm volatile("mrs %0, vbar_el1" : "=r"(clock_before));
    asm volatile("msr vbar_el1, %0; isb" : : "r"(clock_vectors));
    GIC(SET_ENABLE) = 1u << CLOCK, GIC(MASK) = 0xff, GIC(CPU) = 1, GIC(0) = 1;
    return true;
}

static M3Result limit_work(struct open *o)                     // a unit of work: 10 ns, or 10 instructions here
{
    uint64_t hz;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    if (work_limit < 1ull << 36) o->left = work_limit * hz / 100000000;
    m3_SetSuspendable(o->runtime, work_limit);
    return NULL;
}
#else
#ifdef UNPATCHED
const char engine_name[] = "wasm3 " M3_VERSION " (28ecb9af), interpreter, without our patches";
#else
const char engine_name[] = "wasm3 " M3_VERSION " (28ecb9af), interpreter";
#endif
bool engine_limits(uint64_t work, size_t memory) { work_limit = work, memory_limit = memory; return true; }
static void clock_on(struct open *o) { (void)o; }
static M3Result clock_off(struct open *o, M3Result wrong) { (void)o; return wrong; }

// Its gas has 1 to 120 units for most instructions, 90 on the average, 10000 for memory.fill of any length and 36000 for a division
static M3Result limit_work(struct open *o)
{
    return work_limit ? m3_SetResourceLimit(o->runtime, c_m3Limit_GasUnits, work_limit > INT64_MAX / 90 ? INT64_MAX : work_limit * 90) : NULL;
}
#endif

static const void *host(IM3Runtime runtime, IM3ImportContext context, uint64_t *slots, void *memory)
{
    const struct host_function *f = context->userdata;
    uint64_t *from = slots + (f->type[0] != 'v'), all[10];
    int n = 0;
    for (const char *t = f->type + 2; *t != ')'; t++, n++) all[n] = from[n];
    if (!host_call((int)(f - host_functions), memory, memory ? m3_GetMemorySizeAt(memory) : 0, all)) return HOST_EXIT;
    if (f->type[0] != 'v') slots[0] = all[0];
    return m3Err_none;
}

const char *engine_open(void **module, const uint8_t *wasm, size_t n)
{
    struct open *o = calloc(1, sizeof *o);
    M3Result wrong;
    if (!(*module = o)) return "no memory";
    // The stack is as large as the one of its own command. Limits have to be there before anything gets compiled
    if (!(o->environment = m3_NewEnvironment()) || !(o->runtime = m3_NewRuntime(o->environment, 512 << 10, NULL))) return "no memory";
    if ((wrong = limit_work(o))) return wrong;
    if (memory_limit) {
        const uint64_t most[] = { [c_m3Limit_MemoryBytes] = memory_limit, [c_m3Limit_TableElements] = memory_limit / 8, [c_m3Limit_Continuations] = memory_limit / 8192 };
        for (int i = 0; i < 4; i++) if (i != c_m3Limit_GasUnits && (wrong = m3_SetResourceLimit(o->runtime, i, most[i]))) return wrong;
    }
    if ((wrong = m3_ParseModule(o->environment, &o->module, wasm, (uint32_t)n))) return wrong;
    IM3Module m = o->module;
    if ((wrong = m3_LoadModule(o->runtime, m))) return wrong;
    for (int i = 0; i < host_functions_count; i++) {
        const struct host_function *f = &host_functions[i];
        wrong = m3_LinkRawFunctionEx(m, f->module, f->name, f->type, host, f);
        if (wrong && wrong != m3Err_functionLookupFailed) return wrong;
    }
    if ((wrong = m3_CompileModule(m))) return wrong;           // all of it now, so that a bad function is found now
    clock_on(o);
    return clock_off(o, m3_RunStart(m));
}

static void typed(struct value *v, M3ValueType t)
{
    static const uint8_t type[] = { [c_m3Type_i32] = I32, [c_m3Type_i64] = I64, [c_m3Type_f32] = F32, [c_m3Type_f64] = F64, [c_m3Type_funcref] = FUNCREF, [c_m3Type_externref] = EXTERNREF };
    v->type = t < sizeof type ? type[t] : 0;
    v->null = !v->as.ref;                                      // 0 is the reference to nothing, so a number of the test is one more
    if (t >= c_m3Type_funcref) v->as.ref--;
}

const char *engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count)
{
    struct open *o = module;
    IM3Function f;
    const void *in[24], *out[16];
    uint64_t ref[24];
    if (m3_FindFunctionIn(&f, o->module, name)) return "no function";
    if (m3_GetArgCount(f) != (uint32_t)count) return "no function with so many arguments";
    for (int i = 0; i < count; i++) {
        const bool is_ref = args[i].type == EXTERNREF || args[i].type == FUNCREF;
        ref[i] = args[i].null ? 0 : args[i].as.ref + 1;
        in[i] = is_ref ? (const void *)&ref[i] : (const void *)&args[i].as;
    }
    clock_on(o);
    M3Result wrong = clock_off(o, m3_Call(f, (uint32_t)count, in));
    if (wrong) return wrong;
    *results_count = (int)m3_GetRetCount(f);
    for (int i = 0; i < *results_count; i++) out[i] = &results[i].as;
    if ((wrong = m3_GetResults(f, (uint32_t)*results_count, out))) return wrong;
    for (int i = 0; i < *results_count; i++) typed(&results[i], m3_GetRetType(f, (uint32_t)i));
    return NULL;
}

const char *engine_global(void *module, const char *name, struct value *result)
{
    M3TaggedValue v;
    IM3Global g = m3_FindGlobal(((struct open *)module)->module, name);
    if (!g) return "no global";
    M3Result wrong = m3_GetGlobal(g, &v);
    if (wrong) return wrong;
    result->as.i64 = v.value.i64;
    typed(result, v.type);
    return NULL;
}

uint8_t *engine_memory(void *module, size_t *n) { *n = 0; return ((struct open *)module)->module ? m3_GetMemory(((struct open *)module)->module, n, 0) : NULL; }

void engine_close(void *module)
{
    struct open *o = module;
    if (o->runtime) m3_FreeRuntime(o->runtime);
    if (o->environment) m3_FreeEnvironment(o->environment);
    free(o);
}
