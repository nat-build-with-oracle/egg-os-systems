#include "program.h"
#include "core.h"
#include <pi.h>
#include <circle/bcm2836.h>
#include <circle/bcmrandom.h>
#include <circle/memory.h>
#include <circle/memorymap.h>
#include <circle/synchronize.h>
#include <string.h>

enum : size_t { TWO_MB = 2 << 20, KEEP_FREE = 20 << 20, ROOM = 32 << 20, DATA_AT = 512 << 10, STACK_IN = TWO_MB, ROOMS_IN = STACK_IN + STACK_ROOM };
extern "C" const uint8_t side_image[];                         // side.ld: its first lines say what is where

struct shared *program_page;
static char *all;                                              // [shared, data of the side] [stack] [place 0] [place 1] [heap]
static size_t heap_size;
static struct program now_running;
static bool runs;
static unsigned number;
static const char *stopped;                                    // why the kernel has ended it
static uint32_t began, heard;                                  // ms: its start; the last time that it asked for something
static uint64_t calls;
static uint32_t in_put, out_got;                               // the kernel's own numbers. Those in the shared page may be anything
static bool errors;

static uint64_t side(int i) { uint64_t v; memcpy(&v, side_image + 8 * i, 8); return v; }                       // end of the code, data, end of the data, end
#define page program_page

bool program_make(void)
{
    const size_t free = CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW);
    if (free < KEEP_FREE + 2 * ROOM + 16 * TWO_MB) return false;
    const size_t size = (free - KEEP_FREE - TWO_MB) & ~(size_t)(TWO_MB - 1);
    all = new char[size + TWO_MB];
    if (!all) return false;
    all += (TWO_MB - (uintptr_t)all % TWO_MB) % TWO_MB;
    page = (struct shared *)all;
    heap_size = size - ROOMS_IN - 2 * ROOM;
    static_assert(sizeof(struct shared) <= DATA_AT && SHARED_AT + sizeof(struct shared) <= MEM_KERNEL_START, "the shared page");
    static_assert(SIDE_AT >= MEM_KERNEL_END && FILES_AT + ROOM <= ARM_LOCAL_BASE && PIXELS_AT > ARM_LOCAL_BASE, "core 1 needs the kernel and its mailbox at their places");
    if (side(3) - side(1) > STACK_IN - DATA_AT) return false;

    core_map(SHARED_AT, (uintptr_t)all, sizeof(struct shared), WRITE);
    core_map(SIDE_AT, (uintptr_t)side_image, side(0) - SIDE_AT, EXECUTE);
    core_map(side(0), (uintptr_t)side_image + side(0) - SIDE_AT, side(1) - side(0), READ);
    core_map(side(1), (uintptr_t)all + DATA_AT, side(3) - side(1), WRITE);
    core_map(STACK_AT - STACK_ROOM, (uintptr_t)all + STACK_IN, STACK_ROOM, WRITE);
    core_map(HEAP_AT, (uintptr_t)all + ROOMS_IN + 2 * ROOM, heap_size, WRITE);
    return core_wake();
}

char *program_room(int which, size_t *n) { *n = ROOM; return all + ROOMS_IN + (size_t)which * ROOM; }
size_t program_heap(void) { return heap_size; }

void program_start(const struct program *p)
{
    CBcmRandomNumberGenerator chance;
    now_running = *p;
    // Nothing of the last program stays in what this one can see before it has asked for memory
    const uint64_t date = page->date, from = page->turn_from, length = page->turn_length;            // the kernel keeps these up to date, whether a program runs or not
    const uint32_t width = page->width, height = page->height, pitch = page->pitch, pages = page->pages, shown = page->shown;
    memset(page, 0, sizeof *page);
    page->date = date, page->turn_from = from, page->turn_length = length;
    page->width = width, page->height = height, page->pitch = pitch, page->pages = pages, page->shown = page->show = shown;
    page->heap_size = heap_size, page->program_size = p->wasm_size, page->files_size = p->files_size, page->has_files = p->files != NULL;
    page->memory_most = (uint64_t)p->memory << 20;
    page->arguments = p->arguments, page->environment = p->environment;
    for (size_t i = 0; i < sizeof page->chance; i += 4) { const uint32_t v = chance.GetNumber(); memcpy(page->chance + i, &v, 4); }
    memcpy(all + DATA_AT, side_image + (side(1) - SIDE_AT), side(2) - side(1));
    memset(all + DATA_AT + (side(2) - side(1)), 0, side(3) - side(2));
    memset(all + STACK_IN, 0, STACK_ROOM);
    core_map(PROGRAM_AT, (uintptr_t)p->wasm, ROOM, NOTHING);
    core_map(FILES_AT, 0, ROOM, NOTHING);
    core_map(PROGRAM_AT, (uintptr_t)p->wasm, p->wasm_size, READ);
    if (p->files_size) core_map(FILES_AT, (uintptr_t)p->files, p->files_size, READ);
    in_put = out_got = 0, errors = false, stopped = NULL, calls = 0;
    began = heard = now(), runs = true, number++;
    core_go(SIDE_AT + 32, STACK_AT, 0);
}

bool program_runs(void) { return runs; }
unsigned program_number(void) { return number; }
uint32_t program_since(void) { return now() - began; }
void program_stop(const char *why) { if (runs && !stopped) stopped = why, core_stop(); }

static bool take_text(size_t most)                             // true: there was some
{
    uint32_t n = __atomic_load_n(&page->out_put, __ATOMIC_ACQUIRE) - out_got;
    if (!n) return false;
    if (n > OUT_ROOM) n = OUT_ROOM;                            // nonsense
    if (n > most) n = (uint32_t)most;
    for (uint32_t end = out_got + n; out_got != end; ) {
        const char *const from = page->out + out_got % OUT_ROOM;
        uint32_t line = OUT_ROOM - out_got % OUT_ROOM, some = 0;
        if (line > end - out_got) line = end - out_got;
        while (some < line && from[some] != ERRORS && from[some] != OUTPUT) some++;
        if (some) program_says(errors, from, some);
        if (some < line) errors = from[some++] == ERRORS;
        out_got += some;
    }
    __atomic_store_n(&page->out_got, out_got, __ATOMIC_RELEASE);
    if (core1.sleeps) core_nudge();
    return true;
}

void program_input(const char *from, size_t n)
{
    if (!runs || page->in_ended) return;
    const uint32_t there = in_put - page->in_got;
    for (size_t i = 0; i < n && there + i < IN_ROOM; i++) page->in[in_put++ % IN_ROOM] = from[i];
    __atomic_store_n(&page->in_put, in_put, __ATOMIC_RELEASE);
    core_nudge();
}
void program_input_ends(void) { if (runs) page->in_ended = 1, core_nudge(); }

static void explain(char *to, size_t size, const struct frame *f)              // Arm ARM, ESR_EL1
{
    const unsigned what = f->why >> 26 & 63, kind = f->why & 63;
    const bool writes = f->why >> 6 & 1, not_there = kind >= 4 && kind < 8;
    if ((what == 0x24 || what == 0x20) && f->address >= STACK_AT - STACK_ROOM - (64 << 20) && f->address < STACK_AT - STACK_ROOM) text(to, size, "it has used up its stack");
    else if (what == 0x24) text(to, size, "it wanted to %s at 0x%lx, %s", writes ? "write" : "read", f->address, not_there ? "where it has nothing" : "which it may not");
    else if (what == 0x20) text(to, size, "it wanted to go on at 0x%lx, where it has no code", f->address);
    else if (what == 0x18 || !what) text(to, size, "an instruction that it may not use, at 0x%lx", f->pc);
    else if (what == 0x15) text(to, size, "a call to the kernel that does not exist: %u", (unsigned)(f->why & 0xffff));
    else text(to, size, "a fault of kind 0x%x at 0x%lx", what, f->pc);
}

static void tell(struct result *r)                             // how it was
{
    memset(r, 0, sizeof *r);
    r->ms = now() - began;
    // What the program's side says about itself is only text and numbers for a person
    char why[sizeof page->why];
    memcpy(why, page->why, sizeof why);
    why[sizeof why - 1] = 0;
    for (char *c = why; *c; c++) if (*c < ' ' || *c > '~') *c = '?';
    r->memory = page->memory, r->most = page->heap_most;
    if (core1.how == STOPPED) text(r->why, sizeof r->why, "stopped: %s", stopped ? stopped : "?");
    else if (core1.how == FAULT) {
        const size_t n = (size_t)text(r->why, sizeof r->why, "a fault in the runner: ");
        explain(r->why + n, sizeof r->why - n, &core1.frame);
    } else switch (page->end) {
    case END_CODE: r->good = true, r->code = page->code; break;
    case END_TRAP: text(r->why, sizeof r->why, "trap: %s", why); break;
    case END_REFUSED: text(r->why, sizeof r->why, "refused: %s", why); break;
    default: text(r->why, sizeof r->why, "the runner: %s", why);
    }
}

bool program_serve(struct result *r)
{
    if (!runs) return false;
    const bool out = !core_runs();                             // first, so that nothing of its text gets lost
    if (take_text(out ? OUT_ROOM : 8192) || page->calls != calls || core1.sleeps) calls = page->calls, heard = now();
    if (out) {
        while (take_text(OUT_ROOM)) { }
        runs = false;
        tell(r);
        return true;
    }
    static char why[80];
    if (now_running.seconds && now() - began >= now_running.seconds * 1000) {
        text(why, sizeof why, "it may run for %u s, and no longer", now_running.seconds);
        program_stop(why);
    } else if (now_running.silence && now() - heard >= now_running.silence * 1000) {
        text(why, sizeof why, "for %u s it has not asked for anything. An endless loop?", now_running.silence);
        program_stop(why);
    }
    return false;
}
