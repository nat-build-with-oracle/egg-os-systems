// BMW's WARP behind engine.h: a compiler that reads a module once from front to back and writes machine code, on the Pi itself. With INTERRUPTION_REQUEST its code looks
// at a flag at the head of each loop and function, and a clock sets that
#include "engine.h"
#include "src/core/common/VbExceptions.hpp"
#include "src/core/compiler/Compiler.hpp"
#if LINEAR_MEMORY_BOUNDS_CHECKS
#include "src/core/runtime/ActiveMemoryManager.hpp"
#else
#include "src/core/runtime/PassiveMemoryManager.hpp"
#endif
#include "src/core/runtime/Runtime.hpp"
#include "src/core/runtime/TrapException.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

using namespace vb;
extern "C" {
void __register_frame_info(const void *, void *);              // libgcc: where it finds how to undo a function after a throw
extern const char eh_frame_start[];                            // virt.ld
extern const char engine_name[];
}

static uint64_t work_limit;
static size_t memory_limit;
static char said[240];
static const char *say(const char *s) { snprintf(said, sizeof said, "%s", s); return said; }

static void compiler_room(ExtendableMemory &m, uint32_t least, void *)         // doubled each time, so that a large program is not copied often
{
    if (!least) { free(m.data()); return; }
    const uint32_t n = least < 65536 ? 65536 : least > UINT32_MAX / 2 ? least : least * 2;
    if (void *p = realloc(m.data(), n)) m.reset(static_cast<uint8_t *>(p), n);
}
static void *take(uint32_t n, void *) { return malloc(n); }
static void give(void *p, void *) { free(p); }

#if LINEAR_MEMORY_BOUNDS_CHECKS
static void program_room(ExtendableMemory &m, uint32_t least, void *)          // the memory of the program, and what belongs to its instance right before it
{
    if (!least) { free(m.data()); return; }
    if (memory_limit && least > memory_limit + 65536) return;
    if (void *p = realloc(m.data(), least)) m.reset(static_cast<uint8_t *>(p), least);
}

// WARP would hand out the program's memory only when it touches it, and stop the program when there is no more. Here memory.grow gets to know at once
class Memory final : public ActiveMemoryManager {
public:
    Memory() : ActiveMemoryManager(program_room, nullptr) {}
    void init(uint32_t basedata, uint32_t pages) override
    {
        ActiveMemoryManager::init(basedata, pages);
        if (pages && probe(pages * 65536 - 1) != ProbeResult::Ok) throw RuntimeError(ErrorCode::Could_not_extend_linear_memory);
    }
};
#else
// Without checks in the code: whatever lies outside belongs to nobody, and the MMU stops the program. Not so here, where nothing stops it: only for the speed
class Memory final : public PassiveMemoryManager {
    uint8_t *all = nullptr;
    uint32_t before = 0, pages = 0;
    static constexpr uint32_t most = 1024;
public:
    ~Memory() override { free(all); }
    void init(uint32_t basedata, uint32_t first) override
    {
        before = basedata, pages = first;
        if (first > most || !(all = static_cast<uint8_t *>(calloc(1, before + (most << 16))))) throw RuntimeError(ErrorCode::Could_not_extend_linear_memory);
    }
    uint8_t *getBasedataStart() const override { return all; }
    bool extend(uint32_t n) override { if (n > most) return false; pages = n; return true; }
    bool shrink(uint32_t) override { return true; }
    ProbeResult probe(uint32_t at) override { return at >> 16 < pages ? ProbeResult::Ok : ProbeResult::OutOfBounds; }
    uint32_t getLinearMemorySize() const override { return pages << 16; }
    uint64_t getMaxDesiredRamOnMemoryExtendFailed() const VB_NOEXCEPT override { return 0; }
};
#endif

struct open {
    ManagedBinary code;
    Memory memory;
    Runtime runtime;
    bool ready = false, exited = false;
    uint64_t left = 0;
};


template <int N> static void host(void *in, void *out, void *context)
{
    struct open *o = static_cast<struct open *>(context);
    uint64_t slots[10] = {};
    int n = 0;
    for (const char *t = host_functions[N].type + 2; *t != ')'; t++, n++) slots[n] = static_cast<uint64_t *>(in)[n];
    size_t size;
    uint8_t *memory = engine_memory(o, &size);
    if (!host_call(N, memory, size, slots)) {
        o->exited = true;
        o->runtime.tryTrap(TrapCode::BUILTIN_TRAP);            // does not come back
    }
    if (host_functions[N].type[0] != 'v') *static_cast<uint64_t *>(out) = slots[0];
}
using Host = void (*)(void *, void *, void *);
template <size_t... N> static constexpr std::array<Host, sizeof...(N)> hosts_of(std::index_sequence<N...>) { return { { host<N>... } }; }
static constexpr auto hosts = hosts_of(std::make_index_sequence<96>());
static NativeSymbol symbols[96];
static char signatures[96][16];

static void begin()                                            // once
{
    static uint64_t object[8];
    if (symbols[0].symbol) return;
    __register_frame_info(eh_frame_start, object);
    if (host_functions_count > 96) abort();
    for (int i = 0; i < host_functions_count; i++) {           // "i(iI)" is "(iI)i" here
        const char *type = host_functions[i].type;
        const size_t n = strlen(type) - 1;
        memcpy(signatures[i], type + 1, n);
        if (type[0] != 'v') signatures[i][n] = type[0];
        symbols[i] = NativeSymbol{ NativeSymbol::Linkage::STATIC, host_functions[i].module, host_functions[i].name, signatures[i], reinterpret_cast<void *>(hosts[i]), NativeSymbol::ImportFnVersion::V2 };
    }
}

#if INTERRUPTION_REQUEST
enum { SET_ENABLE = 0x100, CPU = 0x10000, MASK = 0x10004, WHICH = 0x1000c, DONE = 0x10010, CLOCK = 27 };
#define GIC(at) (*(volatile uint32_t *)(0x08000000ul + (at)))  // the interrupts of QEMU's machine "virt"
extern "C" { extern const char clock_vectors[]; uint64_t clock_before; void clock_rang(void); }
static struct open *running;
void clock_rang(void)                                          // in the middle of any instruction of the program
{
    const uint32_t which = GIC(WHICH);
    asm volatile("msr cntv_ctl_el0, xzr; isb");
    GIC(DONE) = which;
    running->runtime.requestInterruption();
}
static void clock_on(struct open *o)
{
    if (!o->left || !o->ready) return;
    running = o;
    asm volatile("mrs x9, cntvct_el0; add x9, x9, %0; msr cntv_cval_el0, x9; msr cntv_ctl_el0, %1; isb; msr daifclr, #2" : : "r"(o->left), "r"(1ul) : "x9", "memory");
}
static void clock_off(struct open *o)
{
    uint64_t left;
    asm volatile("msr daifset, #2; mrs %0, cntv_cval_el0; mrs x9, cntvct_el0; sub %0, %0, x9; msr cntv_ctl_el0, xzr; isb" : "=r"(left) : : "x9", "memory");
    if (o->left) o->left = static_cast<int64_t>(left) > 0 ? left : 1;
}
bool engine_limits(uint64_t work, size_t memory)               // a unit of work: 10 ns, or 10 instructions here
{
    uint64_t hz;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    work_limit = work < 1ull << 36 ? work * hz / 100000000 : 0, memory_limit = memory;
    if (clock_before) return true;
    asm volatile("mrs %0, vbar_el1" : "=r"(clock_before));
    asm volatile("msr vbar_el1, %0; isb" : : "r"(clock_vectors));
    GIC(SET_ENABLE) = 1u << CLOCK, GIC(MASK) = 0xff, GIC(CPU) = 1, GIC(0) = 1;
    return true;
}
#else
bool engine_limits(uint64_t work, size_t memory) { work_limit = work, memory_limit = memory; return !work; }
static void clock_on(struct open *) {}
static void clock_off(struct open *) {}
#endif

template <typename F> static const char *tried(struct open *o, F what)
{
    o->exited = false;
    clock_on(o);
    const char *wrong = nullptr;
    try { what(); }
    catch (TrapException const &e) { wrong = o->exited ? HOST_EXIT : say(e.what()); }
    catch (std::exception const &e) { wrong = say(e.what()); }
    clock_off(o);
    return wrong;
}

#define PAGE (LINEAR_MEMORY_BOUNDS_CHECKS ? 0 : 4096)                 // only for a memory that the MMU guards does it want to know the size of a page
#if ACTIVE_STACK_OVERFLOW_CHECK
#define FENCE(o) (o)->runtime.setStackFence(static_cast<const char *>(__builtin_frame_address(0)) - (1 << 20))                 // a program has 1 MB of stack
#else
#define FENCE(o) ((void)0)
#endif

const char *engine_open(void **module, const uint8_t *wasm, size_t n)
{
    begin();
    struct open *o = new (std::nothrow) open;
    if (!(*module = o)) return "no memory";
    o->left = work_limit;
    return tried(o, [&] {
        Compiler compiler(compiler_room, take, give, nullptr, compiler_room, PAGE);
        o->code = compiler.compile(Span<uint8_t const>(wasm, n), Span<NativeSymbol const>(symbols, static_cast<size_t>(host_functions_count)));
        __builtin___clear_cache(reinterpret_cast<char *>(o->code.data()), reinterpret_cast<char *>(o->code.data()) + o->code.size());
        o->runtime.~Runtime();
        new (&o->runtime) Runtime(Span<uint8_t const>(o->code.data(), o->code.size()), o->memory, Span<NativeSymbol const>(), o, PAGE);
        o->ready = true;
        FENCE(o);
        clock_on(o);
        o->runtime.start();
    });
}

const char *engine_call(void *module, const char *name, const struct value *args, int count, struct value *results, int *results_count)
{
    struct open *o = static_cast<struct open *>(module);
    uint64_t in[24] = {}, out[16] = {};
    *results_count = 0;
    const char *none = nullptr, *wrong = tried(o, [&] {
        RawModuleFunction const f = o->runtime.getRawExportedFunctionByName(Span<char const>(name, strlen(name)));
        Span<char const> const type = f.signature();           // "(iI)f"
        size_t end = 0;
        while (type[end] != ')') end++;
        if (end - 1 != static_cast<size_t>(count)) { none = "no function with so many arguments"; return; }
        for (int i = 0; i < count; i++) in[i] = args[i].type == I32 || args[i].type == F32 ? args[i].as.i32 : args[i].as.i64;
        FENCE(o);
        f.call(in, out);
        for (size_t i = end + 1; i < type.size(); i++) {
            struct value &v = results[(*results_count)++];
            v.type = type[i] == 'i' ? I32 : type[i] == 'I' ? I64 : type[i] == 'f' ? F32 : F64;
            v.null = 0;
            v.as.i64 = type[i] == 'i' || type[i] == 'f' ? static_cast<uint32_t>(out[i - end - 1]) : out[i - end - 1];
        }
    });
    return none ? none : wrong;
}

template <typename T> static bool global_of(struct open *o, const char *name, struct value *v, uint32_t type)
{
    try {
        const T is = o->runtime.getExportedGlobalByName<T>(name).getValue();
        v->type = type, v->null = 0, v->as.i64 = 0;
        memcpy(&v->as, &is, sizeof is);
        return true;
    } catch (std::exception const &) { return false; }
}
const char *engine_global(void *module, const char *name, struct value *v)
{
    struct open *o = static_cast<struct open *>(module);
    return global_of<uint32_t>(o, name, v, I32) || global_of<uint64_t>(o, name, v, I64) || global_of<float>(o, name, v, F32) || global_of<double>(o, name, v, F64) ? nullptr : "no global";
}

uint8_t *engine_memory(void *module, size_t *n)
{
    struct open *o = static_cast<struct open *>(module);
    *n = 0;
    if (!o->ready || !o->runtime.getBinaryModule().hasLinearMemory()) return nullptr;         // without a memory its size is not set
    try { *n = static_cast<size_t>(o->runtime.getLinearMemorySizeInPages()) << 16; return *n ? o->runtime.getLinearMemoryRegion(0, static_cast<uint32_t>(*n)) : nullptr; }
    catch (std::exception const &) { *n = 0; return nullptr; }
}

void engine_close(void *module) { delete static_cast<struct open *>(module); }
