// wasm3 behind engine.h: ../build has its commit and its settings, ../patches what we mend in it. ../compare/README.md says why this one
#include "engine.h"
#include "shared.h"
#include "m3_env.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char engine_name[] = "wasm3 " M3_VERSION, engine_exit[] = "exit";
enum { VALUES = 4 << 20 };                                     // bytes for the arguments, variables and results of all calls that are open
struct open { IM3Environment environment; IM3Runtime runtime; IM3Module module; uint32_t memory; };
// Calls without an end have to end as a trap, not at the wall below the stack. The rest is for a function of WASI, called from the last one
_Static_assert(d_m3MaxNativeStack == STACK_ROOM - (128 << 10), "../build and shared.h say something different about the stack");

static const char *plain(struct open *o, M3Result wrong)       // what the monitor says. For some errors wasm3 knows more, such as the name of a function that is missing
{
    static char all[180];
    M3ErrorInfo more = { 0 };
    if (!wrong || wrong == engine_exit) return wrong;
    if (o->runtime) m3_GetErrorInfo(o->runtime, &more);
    const bool known = more.result == wrong && more.message && *more.message;  // it may still be about something before, that was no error for us
    if (!strncmp(wrong, "[trap] ", 7)) wrong += 7;
    if (!known) return wrong;
    snprintf(all, sizeof all, "%s: %s", wrong, more.message);
    return all;
}

static const void *host(IM3Runtime runtime, IM3ImportContext context, uint64_t *slots, void *memory)
{
    const struct host_function *f = context->userdata;
    const int result = f->type[0] != 'v';                      // its place is before the arguments
    uint64_t all[10];
    int n = 0;
    for (const char *t = f->type + 2; *t != ')'; t++, n++) all[n] = slots[result + n];
    if (!host_call((int)(f - host_functions), memory, memory ? m3_GetMemorySizeAt(memory) : 0, all)) return engine_exit;
    if (result) slots[0] = all[0];
    (void)runtime;
    return m3Err_none;
}

static M3Result missing(const char *what, const M3ImportInfo *it)
{
    static char all[160];
    snprintf(all, sizeof all, "missing imported %s: '%s.%s'", what, it->moduleUtf8 ? it->moduleUtf8 : "", it->fieldUtf8 ? it->fieldUtf8 : "");
    return all;
}

static M3Result begin(struct open *o, const uint8_t *wasm, size_t n, uint64_t most)
{
    M3Result wrong;
    o->memory = 0;
    if (!(o->environment = m3_NewEnvironment()) || !(o->runtime = m3_NewRuntime(o->environment, VALUES, NULL))) return "there is not enough memory for the engine";
    if ((wrong = m3_SetResourceLimit(o->runtime, c_m3Limit_MemoryBytes, most))) return wrong;
    if ((wrong = m3_ParseModule(o->environment, &o->module, wasm, (uint32_t)n))) return wrong;
    if ((wrong = m3_LoadModule(o->runtime, o->module))) return wrong;
    for (int i = 0; i < host_functions_count; i++) {
        const struct host_function *f = &host_functions[i];
        wrong = m3_LinkRawFunctionEx(o->module, f->module, f->name, f->type, host, f);
        if (wrong && wrong != m3Err_functionLookupFailed) return wrong;        // that one the program does not import
    }
    // A function of WASI works on the memory that the program calls "memory". It need not be its first one
    if (!m3_FindExportedMemory(o->module, "memory", &o->memory) && (wrong = m3_BindImportMemory(o->module, "*", o->memory))) return wrong;
    // All that it imports has to be there. wasm3 would begin without it: a function is missing when somebody calls it, and a global is 0
    const IM3Module m = o->module;
    for (u32 i = 0; i < m->numFunctions; i++) if (!m->functions[i].wasm && (wrong = CompileFunction(&m->functions[i]))) return wrong;
    for (u32 i = 0; i < m->numGlobals; i++) if (m->globals[i].imported) return missing("global", &m->globals[i].import);
    for (u32 i = 0; i < m->numMemories; i++) if (m->memories[i]->imported) return missing("memory", &m->memories[i]->import);
    for (u32 i = 0; i < m->numTables; i++) if (m->tables[i]->imported) return missing("table", &m->tables[i]->import);
    for (u32 i = 0; i < m->numTags; i++) if (m->tags[i].imported) return missing("tag", &m->tags[i].import);
    return m3_CompileModule(m);                                // all of it now, so that nothing is refused in the middle of a run
}

const char *engine_open(void **module, const uint8_t *wasm, size_t n, uint64_t most)
{
    static struct open o;
    *module = &o;
    return plain(&o, begin(&o, wasm, n, most));
}

const char *engine_start(void *module)
{
    struct open *o = module;
    IM3Function f;
    M3Result wrong = m3_RunStart(o->module);
    if (!wrong && m3_FindFunctionIn(&f, o->module, "_start")) return "it has no _start";
    return plain(o, wrong ? wrong : m3_Call(f, 0, NULL));
}

uint8_t *engine_memory(void *module, size_t *n)
{
    struct open *o = module;
    *n = 0;
    return o && o->module ? m3_GetMemory(o->module, n, o->memory) : NULL;
}

// newlib wants these for the text that wasm3 puts together. Nothing here has a file, and memory comes from side.c
int _close(int f) { (void)f; return -1; }
int _fstat(int f, void *s) { (void)f; (void)s; return -1; }
int _isatty(int f) { (void)f; return 0; }
long _lseek(int f, long at, int from) { (void)f; (void)at; (void)from; return -1; }
int _read(int f, char *to, int n) { (void)f; (void)to; (void)n; return -1; }
int _write(int f, const char *from, int n) { (void)f; (void)from; return n; }
void *_sbrk(long n) { (void)n; return (void *)-1; }
