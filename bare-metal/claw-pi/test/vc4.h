// The 3D part of a Raspberry Pi 3 made of memory: registers, a clock that is played, the binner, the tiles, the textures. Written from Broadcom's guide VideoCoreIV-AG100-R
// (pages in brackets) and from the layout in the design of issue #199, never from the code that it checks. Whatever looks odd ends the program with "BAD: ...".
//
// There are two memories. The processor writes into arm[] and the chip reads ram[]. Only vc4_clean() brings something over, and only vc4_look_again() brings something back.
// It is stricter than the chip: it stops where the chip would draw rubbish, wait for ever, or be lucky.
#ifndef VC4_H
#define VC4_H
#include "qpu.h"
#include <stdarg.h>

// ---- the memory
enum { VC4_MEMORY = 1 << 24, BLOCK = 0x123000, PAGE = 768 * 432 * 4, PAGES = 0x400000, PAGE_STEP = PAGE + 0x1000 };      // where the test puts the block and the three pages
enum {                                                         // the block: section 3 of the design
    AT_STATES = 0x48000, AT_WORDS = 0x49000, AT_NUMBERS = 0x4d000, AT_RECORDS = 0x4e000, AT_LISTS = 0x4f000, AT_TONGUES = 0x50000, AT_BARS = 0x52000,
    AT_GUARD = 0x53000, AT_SKY = 0x54000, AT_GUARD2 = 0xa8000, BLOCK_BYTES = 0xa9000, POOL = 0x8000,
};
#define BUS 0xC0000000u
static _Alignas(4096) uint8_t arm[VC4_MEMORY], ram[VC4_MEMORY];

_Noreturn static void wrong(const char *form, ...) { va_list a; va_start(a, form); printf("BAD: "), vprintf(form, a), printf("\n"); va_end(a); fflush(stdout); exit(1); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t get16(const uint8_t *p) { return p[0] | p[1] << 8; }
static float getf(const uint8_t *p) { return ((V){ .u = get32(p) }).f; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

// ---- registers (p. 82-84), as bytes from the first one
enum { IDENT0 = 0, IDENT1 = 4, IDENT2 = 8, L2CACTL = 0x20, SLCACTL = 0x24, INTCTL = 0x30, INTENA = 0x34, INTDIS = 0x38, CT0CS = 0x100, CT1CS = 0x104, CT0EA = 0x108, CT1EA = 0x10c, CT0CA = 0x110, CT1CA = 0x114,
       PCS = 0x130, BFC = 0x134, RFC = 0x138, BPCA = 0x300, BPCS = 0x304, BPOA = 0x308, BPOS = 0x30c, VPMBASE = 0x504, DBGE = 0xf00, FDBGO = 0xf04, FDBGB = 0xf08, FDBGR = 0xf0c, FDBGS = 0xf10, ERRSTAT = 0xf20 };
enum { RUNS = 1 << 5, HALTED = 1 << 4, ERROR = 1 << 3, RESET = 1 << 15 };
enum vc4_fate { WELL, HANGS, CRAWLS, FAILS, WAITS_FOR_NUDGE };  // crawls: the list goes on, but never ends

struct vc4_plan { enum vc4_fate fate; int us, linger; };       // linger: so long is the thread still "running" after the picture is counted. Less than 0: it stopped before, and the last tile is not in memory yet
static struct {
    uint64_t now;                                              // the clock, us. Each look at a register takes 1
    bool on, draws, frozen, stops;                             // draws: really works through the lists. frozen: nobody may touch it. stops: but v3d_stop may
    uint32_t ident0;
    struct vc4_plan bin, plan[2]; int pass;                    // plan: for the first and the second list since vc4_picture()
    struct thread { uint32_t cs, ca, ea, from; uint64_t start, end; bool counted, open; enum vc4_fate fate; int us, linger; } ct[2];
    uint32_t bpoa, bpos, bpca, bpcs, vpmbase, inten, intstat; uint8_t bfc, rfc; bool full, l2;
    uint64_t order, cleaned, stored, clear[5];                 // when: the last thing that came from the processor, that the chip stored, and that each cache was cleared
    unsigned looks, writes;                                    // accesses
    int fault; int renders, binnings;
} chip;
enum { L2, WORDS, NUMBERS, TMU0, TMU1 };                       // the caches
enum { FAULT_NONE, FAULT_ROWS };                               // what this chip itself does wrong: the rows of T-format swapped

static void vc4_list(int thread);

static void vc4_clean(uint32_t at, uint32_t bytes)             // whole lines of 64 bytes, as the processor does it
{
    const uint32_t from = at & ~63u, to = (at + bytes + 63) & ~63u; if (to > VC4_MEMORY || to < from) wrong("cleans outside the memory: %x, %u bytes", at, bytes);
    memcpy(ram + from, arm + from, to - from); if (at < BLOCK + BLOCK_BYTES) chip.cleaned = ++chip.order;
}
static void vc4_look_again(uint32_t at, uint32_t bytes) { memcpy(arm + at, ram + at, bytes); }       // invalidate

static void vc4_end(int t)                                     // a list is through
{
    struct thread *c = &chip.ct[t];
    if (!c->counted) { c->counted = true, c->open = false, c->ca = c->ea; if (t) chip.rfc++, chip.intstat |= 1, chip.stored = ++chip.order; else chip.bfc++, chip.intstat |= 2; }
    if (c->linger < 0 || chip.now >= c->end + (uint64_t)c->linger) c->cs &= ~(uint32_t)RUNS;
}
static void vc4_time(void)
{
    for (int t = 0; t < 2; t++) {
        struct thread *c = &chip.ct[t]; if (!(c->cs & RUNS) && !c->open) continue;
        const uint64_t gone = chip.now - c->start; const uint32_t all = c->ea - c->from;
        switch (c->fate) {
        case WELL: if (chip.now >= c->end) vc4_end(t); else if (chip.now >= c->end + (uint64_t)(int64_t)c->linger && c->linger < 0) c->ca = c->ea, c->cs &= ~(uint32_t)RUNS; else c->ca = c->from + (uint32_t)(all * gone / (uint64_t)c->us); break;
        case FAILS: if (chip.now >= c->end) c->open = false, c->cs = (c->cs & ~(uint32_t)RUNS) | ERROR; c->ca = c->from + all / 3; break;
        case CRAWLS: c->ca = c->from + (uint32_t)(gone / 500 % all); break;
        case HANGS: case WAITS_FOR_NUDGE: c->ca = c->from + all / 2; break;
        }
    }
}
static void vc4_starts(int t)
{
    struct thread *c = &chip.ct[t]; const struct vc4_plan *p = t ? &chip.plan[chip.pass] : &chip.bin;
    if ((c->ca ^ BUS) >> 30 || (c->ea ^ BUS) >> 30) wrong("a list at an address without 0xC: %08x to %08x", c->ca, c->ea);
    if (c->open) wrong("a list is started, and the last tile of the one before is not in memory yet");
    if (c->ea < c->ca) wrong("a list that ends before it begins: %08x to %08x", c->ca, c->ea);
    // what the caches may still have from before: L "vc4_flush_caches", "vc4_flush_texture_caches"
    if (!chip.l2) wrong("a list is started, and the second cache is off, as after each reset (p. 93)");
    if (t) {
        if (chip.clear[L2] < chip.stored || chip.clear[TMU0] < chip.stored || chip.clear[TMU1] < chip.stored) wrong("list %d since the start of the picture: the caches still have the old sky, nobody cleared those of the textures", chip.pass + 1);
        if (chip.clear[L2] < chip.cleaned || chip.clear[WORDS] < chip.cleaned || chip.clear[NUMBERS] < chip.cleaned) wrong("list %d since the start of the picture: old words or numbers may still be in the caches", chip.pass + 1);
        if (chip.pass > 1) wrong("a third list for one picture");
        chip.pass++, chip.renders++;
    } else chip.binnings++;
    c->cs = (c->cs & ~(uint32_t)ERROR) | RUNS, c->from = c->ca, c->start = chip.now, c->end = chip.now + (uint64_t)p->us, c->counted = false, c->open = true, c->fate = p->fate, c->us = p->us > 0 ? p->us : 1, c->linger = p->linger;
    if (chip.draws && p->fate == WELL) vc4_list(t);            // at once: what is cleaned later comes too late. The registers show it when the time is over
    if (!t && chip.full) c->fate = HANGS;                      // the binner waits for more memory (p. 89)
}

static uint64_t vc4_us(void *with) { (void)with; return chip.now; }
static void vc4_touched(unsigned reg, const char *how)
{
    static uint64_t many; if (++many > 50u << 20) wrong("somebody waits for ever");
    if (!chip.on) wrong("register %x %s while there is no power", reg, how);
    if (chip.frozen && !(chip.stops && (reg == CT0CS || reg == CT1CS))) wrong("register %x %s after it got stuck", reg, how);
    chip.now++, vc4_time();
}
static uint32_t vc4_get(void *with, unsigned reg)
{
    (void)with; vc4_touched(reg, "read"); chip.looks++;
    const uint32_t noise = (uint32_t)chip.now * 2654435761u;   // "read as don't care": rubbish on purpose
    switch (reg) {
    case IDENT0: return chip.ident0; case IDENT1: return 0xc1102431; case IDENT2: return 0x121; case L2CACTL: return chip.l2 | (noise & ~7u);
    case INTCTL: return chip.intstat | (noise & ~15u); case INTENA: case INTDIS: return chip.inten | (noise & ~15u);
    case CT0CS: case CT1CS: return chip.ct[reg == CT1CS].cs | (noise & 0xffff0cc6u);
    case CT0EA: return chip.ct[0].ea; case CT1EA: return chip.ct[1].ea; case CT0CA: return chip.ct[0].ca; case CT1CA: return chip.ct[1].ca;
    case PCS: return (chip.ct[1].cs & RUNS ? 12 : 0) | (chip.ct[0].cs & RUNS ? 3 : 0) | (uint32_t)chip.full << 8 | (noise & 0xfffffe00u);
    case BFC: return chip.bfc | (noise & ~255u); case RFC: return chip.rfc | (noise & ~255u);      // eight bits count, p. 88
    case BPCA: return chip.bpca; case BPCS: return chip.bpcs; case BPOA: return chip.bpoa; case BPOS: return chip.bpos; case VPMBASE: return chip.vpmbase;
    case DBGE: return 0xd0; case FDBGO: return 0xd1; case FDBGB: return 0xd2; case FDBGR: return 0xd3; case FDBGS: return 0xd4; case ERRSTAT: return 0xd5;
    }
    if (reg >= 0x670 && reg <= 0x6fc && !(reg & 3)) return 0;   // the counters
    if (reg >= 0x118 && reg <= 0x12c && !(reg & 3)) return 0;
    wrong("reads register %x, which the guide does not know", reg);
}
static void vc4_set(void *with, unsigned reg, uint32_t v)
{
    (void)with; vc4_touched(reg, "written"); chip.writes++;
    const int t = reg == CT1CS || reg == CT1CA || reg == CT1EA; struct thread *c = &chip.ct[t];
    switch (reg) {
    case L2CACTL: if (v & 2) wrong("switches the second cache off"); chip.l2 |= v & 1; if (v & 4) chip.clear[L2] = ++chip.order; return;
    case SLCACTL:                                              // one bit for each of the three slices (p. 93)
        for (int k = 0; k < 4; k++) if ((v >> 8 * k & 7) == 7) chip.clear[WORDS + k] = ++chip.order;
        c = &chip.ct[1]; if ((v & 0x707) == 0x707 && c->fate == WAITS_FOR_NUDGE && c->cs & RUNS) c->fate = WELL, c->start = chip.now, c->end = chip.now + (uint64_t)c->us;
        return;
    case INTCTL: chip.intstat &= ~v; return;
    case INTENA: chip.inten |= v & 15; return;
    case INTDIS: chip.inten &= ~v; return;
    case CT0CS: case CT1CS:                                    // p. 85
        if (v & RESET) { c->cs = 0, c->open = false; return; }
        if (v & RUNS) c->cs = (c->cs & ~(uint32_t)RUNS) | HALTED;
        else if (v & HALTED && c->cs & HALTED) { c->cs &= ~(uint32_t)HALTED; if (c->ca != c->ea) vc4_starts(t); }
        return;
    case CT0CA: case CT1CA:                                    // p. 86
        if (c->cs & RUNS) wrong("CT%dCA written while CTRUN is 1", t);
        c->ca = v, c->cs &= ~(uint32_t)HALTED; return;
    case CT0EA: case CT1EA: c->ea = v; if (!(c->cs & (RUNS | HALTED)) && c->ca != v) vc4_starts(t); return;
    case BFC: if (v & 1) chip.bfc = 0; return;
    case RFC: if (v & 1) chip.rfc = 0; return;
    case BPOA: chip.bpoa = v; return;
    case BPOS: chip.bpos = v; return;
    case VPMBASE: if ((chip.ct[0].cs | chip.ct[1].cs) & RUNS) wrong("VPMBASE while it works (p. 92)"); chip.vpmbase = v; return;
    }
    if (reg >= 0x670 && reg <= 0x6fc && !(reg & 3)) return;
    wrong("writes register %x", reg);
}

static void vc4_power(bool on)                                 // with what somebody before us may have left behind in the registers
{
    const uint64_t now = chip.now, order = chip.order + 1; const int fault = chip.fault; const bool draws = chip.draws; memset(&chip, 0, sizeof chip);
    chip.now = now, chip.fault = fault, chip.draws = draws, chip.on = on, chip.ident0 = 0x02443356, chip.bpoa = BUS | 0x10000, chip.bpos = 0x4000, chip.vpmbase = 5, chip.inten = 15, chip.intstat = 7, chip.rfc = 0xfd, chip.bfc = 0xfa;
    chip.order = order, chip.stored = chip.cleaned = order;
    chip.bin = (struct vc4_plan){ WELL, 300, 0 }, chip.plan[0] = (struct vc4_plan){ WELL, 3000, 0 }, chip.plan[1] = (struct vc4_plan){ WELL, 6000, 0 };
}
static void vc4_picture(struct vc4_plan sky, struct vc4_plan top) { chip.plan[0] = sky, chip.plan[1] = top, chip.pass = 0; }

// ---- addresses that the chip gets. All of them are in the view without caches of the processor, and each kind of thing has its own place
static const uint8_t *reads(uint32_t at, uint32_t bytes, uint32_t from, uint32_t to, uint32_t aligned, const char *what)
{
    if (at >> 30 != BUS >> 30) wrong("%s: an address without 0xC: %08x", what, at);
    const uint32_t a = at & 0x3fffffff;
    if (a < BLOCK + from || a + bytes > BLOCK + to) wrong("%s: %08x, %u bytes, is outside its place, %x to %x of the block", what, at, bytes, from, to);
    if (a % aligned) wrong("%s: %08x is no multiple of %u", what, at, aligned);
    return ram + a;
}
static uint32_t number_at(uint32_t at) { return get32(reads(at, 4, AT_NUMBERS, AT_RECORDS, 4, "a number")); }

// ---- T-format (p. 105-107, figures 13 to 15; the first row in memory is the lowest one in the figures), 32 bits a pixel
static uint32_t t_offset(int x, int y, int w)
{
    static const uint8_t quarter[2][2][2] = { { { 0, 3 }, { 1, 2 } }, { { 2, 1 }, { 3, 0 } } };        // row of tiles odd, y, x: up, across, down; and the other way round
    const int wide = (w + 31) / 32, row = y / 32, odd = row & 1, column = odd ? wide - 1 - x / 32 : x / 32;
    return (uint32_t)(((row * wide + column) * 4 + quarter[odd][y >> 4 & 1][x >> 4 & 1]) * 1024 + (((y >> 2 & 3) * 4 + (x >> 2 & 3)) * 16 + (y & 3) * 4 + (x & 3)) * 4);
}

// ---- textures (p. 40-43)
static int around(int how, int x, int n) { return how == 0 ? ((x % n) + n) % n : how == 1 ? (x < 0 ? 0 : x >= n ? n - 1 : x) : (wrong("this kind of edge of a texture is not here"), 0); }
static void texel(uint32_t base, int type, int w, int h, int x, int y, float o[4])
{
    static const struct { int bytes, wide, high; } kind[8] = { [0] = { 4, 4, 4 }, [1] = { 4, 4, 4 }, [5] = { 1, 8, 8 }, [6] = { 1, 8, 8 }, [7] = { 2, 8, 4 } };        // a micro-tile: 64 bytes
    if (type > 7 || !kind[type].bytes) wrong("texture type %d is not here", type);
    const int bytes = kind[type].bytes, wide = kind[type].wide, high = kind[type].high; uint32_t at;
    if (w >= 8 * wide && h >= 8 * high) { if (bytes != 4) wrong("T-format of this type is not here"); at = t_offset(x, y, w); }
    else if (w <= 4 * wide || h <= 4 * high) at = (uint32_t)(64 * (y / high * ((w + wide - 1) / wide) + x / wide) + (y % high * wide + x % wide) * bytes);
    else wrong("a texture of %dx%d: the guide and Mesa do not agree on its format", w, h);
    const uint8_t *m = reads(base + at, (uint32_t)bytes, type == 0 ? AT_SKY : type == 7 ? AT_TONGUES : AT_BARS, type == 0 ? AT_GUARD2 : type == 7 ? AT_BARS : AT_GUARD, 1, "a texture");
    switch (type) {
    case 0: case 1: for (int i = 0; i < 4; i++) o[i] = m[i]; if (type) o[3] = 255; break;
    case 5: o[0] = o[1] = o[2] = m[0], o[3] = 255; break;
    case 6: o[0] = o[1] = o[2] = 0, o[3] = m[0]; break;
    case 7: o[0] = o[1] = o[2] = m[0], o[3] = m[1]; break;
    }
}
static void texel_at(uint32_t p0, uint32_t p1, float s, float t, V *out)
{
    const int w = p1 >> 8 & 2047, h = p1 >> 20 & 2047, small = p1 >> 4 & 7; const bool nearest = p1 >> 7 & 1;
    if (p0 & 0xf0f) wrong("P0 %08x: smaller pictures, a cube, a flip or a swizzle", p0);
    if (p1 >> 31 || p1 >> 19 & 1 || small > 1 || small != nearest || !w || !h) wrong("P1 %08x: type, size or filter", p1);
    if (!isfinite(s) || !isfinite(t)) s = t = 0;               // pixels that throw the result away
    float c[4][4]; const float half = nearest ? 0 : .5f, x = fminf(fmaxf(s, -100), 100) * (float)w - half, y = fminf(fmaxf(t, -100), 100) * (float)h - half, fx = nearest ? 0 : x - floorf(x), fy = nearest ? 0 : y - floorf(y);
    for (int i = 0; i < 4; i++) texel(p0 & ~4095u, p0 >> 4 & 15, w, h, around(p1 & 3, (int)floorf(x) + (i & 1), w), around(p1 >> 2 & 3, (int)floorf(y) + (i >> 1), h), c[i]);
    out->u = 0; for (int i = 0; i < 4; i++) out->u |= (uint32_t)((c[0][i] * (1 - fx) + c[1][i] * fx) * (1 - fy) + (c[2][i] * (1 - fx) + c[3][i] * fx) * fy + .5f) << (8 * i);
}

// ---- control lists (p. 65-71): how many bytes a record has, its id with it. 0: not one that we use
static int record(int id)
{
    switch (id) {
    case 4: case 5: case 6: case 18: case 24: case 25: return 1;
    case 16: case 17: case 65: return 5; case 28: return 7; case 33: return 10; case 48: return 1; case 56: return 2; case 96: return 4; case 102: return 9; case 103: return 5; case 105: return 9;
    case 112: return 16; case 113: return 11; case 114: return 14; case 115: return 3;
    }
    return 0;
}

struct frame {                                                 // what the records have set, for one thread
    bool prefix, format, config, window, view, shader, ready;  // ready: a shader came after the format, else the format does not count (p. 65)
    uint32_t bits, record; int left, bottom, wide, high, cx, cy;
};
struct shader { struct prog p; int stride; uint32_t corners; };
struct corner { int x, y; float vary[2]; };                    // in 1/16 pixels from the corner of the picture

// Records of the state, which are the same in both kinds of list. false: another one
static bool state(struct frame *f, const uint8_t *r)
{
    switch (r[0]) {
    case 56: if (r[1] != 0x12) wrong("record 56 with %02x: not triangles with indices of 16 bits (0x12)", r[1]); f->format = true, f->ready = false; return true;
    case 96:
        f->bits = r[1] | r[2] << 8 | r[3] << 16, f->config = true;
        if ((f->bits & 3) != 3) wrong("record 96: %06x drops triangles that show one of their sides", f->bits);
        if ((f->bits >> 12 & 7) != 7) wrong("record 96: %06x compares depths, and nobody has cleared them", f->bits);
        if (f->bits & 0xfc0ff8) wrong("record 96: %06x wants more than plain pixels", f->bits);
        return true;
    case 102: f->left = (int)get16(r + 1), f->bottom = (int)get16(r + 3), f->wide = (int)get16(r + 5), f->high = (int)get16(r + 7), f->window = true; return true;
    case 103: f->cx = (int16_t)get16(r + 1), f->cy = (int16_t)get16(r + 3), f->view = true; return true;
    case 65: f->record = get32(r + 1), f->shader = true, f->ready = f->format; return true;
    }
    return false;
}
static void shader(uint32_t at, struct shader *s)              // the NV record, p. 80
{
    const uint8_t *r = reads(at, 16, AT_RECORDS, AT_LISTS, 16, "a shader record"); const uint32_t words = get32(r + 4);
    if (!(r[0] & 1)) wrong("the shader record says two threads, and these programs use all registers");
    if (r[0] != 1) wrong("the shader record has flags %02x: clipping or point sizes that the corners do not have", r[0]);
    s->stride = r[1], s->p.varyings = r[3], s->p.numbers = get32(r + 8), s->corners = get32(r + 12);
    if (s->p.varyings > 2) wrong("%d varyings", s->p.varyings);
    if (s->stride < 12 + 4 * s->p.varyings || s->stride % 4) wrong("corners of %d bytes with %d varyings", s->stride, s->p.varyings);
    const uint8_t *code = reads(words, 8, AT_WORDS, AT_NUMBERS, 8, "the words"); reads(s->p.numbers, 4, AT_NUMBERS, AT_RECORDS, 4, "the numbers");
    const int room = (int)((ram + BLOCK + AT_NUMBERS - code) / 8); s->p.n = room < 1024 ? room : 1024;
    for (int i = 0; i < s->p.n; i++) s->p.code[i] = get32(code + 8 * i) | (uint64_t)get32(code + 8 * i + 4) << 32;
}
static struct corner corner(const struct frame *f, const struct shader *s, uint32_t i)        // p. 81
{
    const uint8_t *m = reads(s->corners + i * (uint32_t)s->stride, (uint32_t)s->stride, AT_RECORDS, AT_LISTS, 4, "a corner"); struct corner c = { 0 };
    c.x = f->cx + (int16_t)get16(m), c.y = f->cy + (int16_t)get16(m + 2);
    if (getf(m + 8) != 1 || !(getf(m + 4) >= 0 && getf(m + 4) <= 1)) wrong("corner %u: depth %g, 1/W %g", i, getf(m + 4), getf(m + 8));
    for (int k = 0; k < s->p.varyings; k++) c.vary[k] = getf(m + 12 + 4 * k);
    return c;
}
struct triangle { int64_t a[3], b[3], c[3], area; bool edge[3]; };       // inside: a x + b y + c > 0, or 0 on an edge at the left or the top
static struct triangle triangle(const struct corner c[3])
{
    struct triangle t; t.area = (int64_t)(c[1].x - c[0].x) * (c[2].y - c[0].y) - (int64_t)(c[1].y - c[0].y) * (c[2].x - c[0].x); if (!t.area) wrong("a triangle without an area");
    const int s = t.area > 0 ? 1 : -1; t.area *= s;
    for (int k = 0; k < 3; k++) {
        const struct corner *p = &c[(k + 1) % 3], *q = &c[(k + 2) % 3]; t.a[k] = -(int64_t)s * (q->y - p->y), t.b[k] = (int64_t)s * (q->x - p->x), t.c[k] = -(t.a[k] * p->x + t.b[k] * p->y), t.edge[k] = t.a[k] > 0 || (!t.a[k] && t.b[k] > 0);
    }
    return t;
}
static int64_t side_of(const struct triangle *t, int k, int x, int y) { return t->a[k] * (16 * x + 8) + t->b[k] * (16 * y + 8) + t->c[k]; }
static bool covers(const struct triangle *t, const struct frame *f, int x, int y)
{
    if (x < f->left || y < f->bottom || x >= f->left + f->wide || y >= f->bottom + f->high) return false;
    for (int k = 0; k < 3; k++) { const int64_t e = side_of(t, k, x, y); if (e < 0 || (!e && !t->edge[k])) return false; }
    return true;
}

// ---- the binner. Its own idea of what the chip writes: the state, then a compressed list with all indices (coding 3, p. 73), then "return"
static struct { uint32_t pool; int wide, high, block; } binned[16];
static int binnings_kept;
struct tile { uint32_t at, end; bool state; };
static struct { uint32_t next, end; } pool;
static uint32_t block_of(uint32_t bytes)
{
    if (pool.next + bytes > pool.end) { chip.full = true; return 0; }
    pool.next += bytes; return pool.next - bytes;
}
static void into(struct tile *t, const uint8_t *b, int n, bool inside, int block)      // inside: of a compressed list
{
    if (chip.full) return;
    if (t->at + (uint32_t)n + 5 > t->end) {                    // the rest goes into a new block. There has to be room for the branch
        const uint32_t to = block_of((uint32_t)block); uint8_t *m = ram + t->at; if (!to) return;
        if (inside) { const int32_t far = (int32_t)(to >> 5) - (int32_t)(t->at >> 5); m[0] = 130, m[1] = (uint8_t)far, m[2] = (uint8_t)(far >> 8); }       // in steps of 32 bytes
        else m[0] = 16, put32(m + 1, BUS | to);
        t->at = to, t->end = to + (uint32_t)block;
    }
    memcpy(ram + t->at, b, (size_t)n), t->at += (uint32_t)n;
}
static void vc4_bin(uint32_t at, uint32_t end)
{
    static struct tile tiles[256]; struct frame f = { 0 }; struct shader s; bool have[128] = { 0 }; int wide = 0, high = 0, block = 0, count = 0, n; uint8_t keep[5][9]; int kept = 0;
    if (chip.bpos) wrong("BPOS is %x: the binner may write into memory at %08x that is not ours", chip.bpos, chip.bpoa);
    if (chip.vpmbase) wrong("VPMBASE is %x: less room for the corners", chip.vpmbase);
    for (; at < end; at += (uint32_t)n) {
        const uint8_t *r = reads(at, 1, AT_RECORDS, AT_LISTS, 1, "the binner list"); const int id = r[0]; n = record(id);
        if (id == 7 || id == 8) wrong("a semaphore (%d) in the binner list: the second picture would wait for ever", id);
        if (!n || (id >= 16 && id <= 48 && id != 33) || (id >= 113)) wrong("record %d in the binner list", id);
        reads(at, (uint32_t)n, AT_RECORDS, AT_LISTS, 1, "the binner list"); if (at + (uint32_t)n > end) wrong("the binner list ends in the middle of record %d", id);
        if (have[id]) wrong("record %d twice in the binner list", id); else have[id] = true;
        if (id != 112 && !have[112]) wrong("the binner list begins with %d and not with 112", id);
        if (id == 112) {                                       // p. 71
            const uint32_t to = get32(r + 1), bytes = get32(r + 5), states = get32(r + 9); const int flags = r[15]; wide = r[13], high = r[14], count = wide * high;
            reads(to, bytes, 0, AT_STATES, 4096, "the pool of the binner"); if (bytes != POOL || ((to & 0x3fffffff) - BLOCK) % POOL) wrong("a pool of %x bytes at %08x", bytes, to);
            if (!count || count > 84) wrong("%d x %d tiles", wide, high);
            reads(states, 48 * (uint32_t)count, AT_STATES, AT_WORDS, 16, "the tile states");
            if (flags & 0x83) wrong("record 112 with flags %02x: not plain pixels", flags);
            if (!(flags & 4)) wrong("record 112 with flags %02x: the chip does not clear the states", flags);
            const int first = 32 << (flags >> 3 & 3); block = 32 << (flags >> 5 & 3); uint8_t *m = ram + (states & 0x3fffffff);
            for (int i = 0; i < 48 * count; i++) if (m[i]) wrong("the tile states are not 0 before binning (byte %d)", i);
            memset(m, 0xb1, 48 * (size_t)count), pool.next = to & 0x3fffffff, pool.end = pool.next + bytes, chip.full = false;
            for (int i = 0; i < count; i++) tiles[i].at = block_of((uint32_t)first), tiles[i].end = tiles[i].at + (uint32_t)first, tiles[i].state = false;
            int k = 0; while (k < binnings_kept && binned[k].pool != to) k++;
            if (k == 16) wrong("more than 16 pools"); if (k == binnings_kept) binnings_kept++;
            binned[k].pool = to, binned[k].wide = wide, binned[k].high = high, binned[k].block = first;
        } else if (id == 6) f.prefix = true;                   // from here on the state gets into the tiles
        else if (id == 105) { if (fabsf(getf(r + 1)) != (float)(f.wide * 8) || fabsf(getf(r + 5)) != (float)(f.high * 8)) wrong("record 105: half the picture is not %g x %g in 1/16 pixels", getf(r + 1), getf(r + 5)); }
        else if (id == 33) {
            const uint32_t many = get32(r + 2), from = get32(r + 6);
            if (r[1] != 4 || many % 3 || !many || many > 6 || from) wrong("record 33: mode %d, %u corners from %u", r[1], many, from);
            if (!have[105]) wrong("no record 105 before the corners"); if (!f.window || !f.view || !f.config) wrong("the binner has no window, middle or bits before the corners"); if (!f.ready) wrong("no 56 with a shader record behind it before the corners");
            shader(f.record, &s);
            for (uint32_t i = 0; i < many; i += 3) {
                const struct corner c[3] = { corner(&f, &s, i), corner(&f, &s, i + 1), corner(&f, &s, i + 2) }; const struct triangle t = triangle(c);
                for (int k = 0; k < count; k++) {
                    bool any = false; for (int y = k / wide * 64; !any && y < k / wide * 64 + 64; y++) for (int x = k % wide * 64; !any && x < k % wide * 64 + 64; x++) any = covers(&t, &f, x, y);
                    if (!any) continue;
                    if (!tiles[k].state) for (int j = 0; j < kept; j++) into(&tiles[k], keep[j], record(keep[j][0]), false, block);
                    tiles[k].state = true;
                    into(&tiles[k], (const uint8_t[]){ 48 }, 1, false, block);
                    into(&tiles[k], (const uint8_t[]){ 129, (uint8_t)i, 0, (uint8_t)(i + 1), 0, (uint8_t)(i + 2), 0 }, 7, true, block), into(&tiles[k], (const uint8_t[]){ 128 }, 1, true, block);
                }
            }
        } else if (id == 4 || id == 5) { if (at + 1 != end) wrong("the binner list goes on after its flush"); }
        else { state(&f, r); if (!f.prefix) wrong("record %d before 6: it would not get into the tiles", id); memcpy(keep[kept++], r, (size_t)n); }
    }
    if (!have[4] && !have[5]) wrong("the binner list has no flush"); if (!have[33]) wrong("the binner list has no corners");
    for (int k = 0; k < count; k++) into(&tiles[k], (const uint8_t[]){ 18 }, 1, false, block);
    chip.bpca = BUS | pool.next, chip.bpcs = pool.end - pool.next;
}

// ---- the render thread
static struct { uint32_t to; int wide, high; bool t, seen; uint32_t many; int tiles; uint32_t length, pool; } drawn[2];      // of the last picture, for the test
static struct { uint32_t to; int w, h, wide, high; bool t; uint8_t hit[768 * 432], done[256]; uint32_t ink[64][64], clear; int column, row; } frame;       // the picture that is made

static void paint(const struct frame *f, const struct shader *s, const uint32_t index[3])     // a triangle in the tile of now
{
    const struct corner c[3] = { corner(f, s, index[0]), corner(f, s, index[1]), corner(f, s, index[2]) }; const struct triangle t = triangle(c); const int left = frame.column * 64, top = frame.row * 64;
    for (int y = top; y < top + 64; y += 4) for (int x = left; x < left + 64; x += 4) {       // the chip takes four blocks of 2x2 together. Which ones, nobody says; here always neighbours
        int px[16], py[16]; bool in[16], any = false; float vary[2][16]; uint32_t out[16];
        EACH { px[e] = x + (e & 1) + (e >> 2 & 1) * 2, py[e] = y + (e >> 1 & 1) + (e >> 3) * 2; any |= in[e] = covers(&t, f, px[e], py[e]); }
        if (!any) continue;
        for (int k = 0; k < s->p.varyings; k++) EACH { vary[k][e] = 0; for (int i = 0; i < 3; i++) vary[k][e] += (float)((double)side_of(&t, i, px[e], py[e]) / (double)t.area) * c[i].vary[k]; }
        run(&s->p, px, py, (const float (*)[16])vary, out);
        EACH if (in[e]) {
            if (px[e] >= frame.w || py[e] >= frame.h) wrong("a pixel at %d %d outside the picture of %dx%d", px[e], py[e], frame.w, frame.h);
            frame.ink[py[e] - top][px[e] - left] = out[e]; uint8_t *hit = &frame.hit[py[e] * frame.w + px[e]]; if (*hit) wrong("pixel %d %d is painted twice", px[e], py[e]); *hit = 1;
        }
    }
}
static void sublist(uint32_t at, const uint32_t lowest, const uint32_t highest)        // of one tile
{
    struct frame f = { 0 }; struct shader s; bool loaded = false; const uint32_t from = lowest & 0x3fffffff, to = highest & 0x3fffffff;
    #define HERE(bytes) reads(at, bytes, from - BLOCK, to - BLOCK, 1, "the list of a tile")
    for (int many = 0; many < 100; many++) {
        const uint8_t *r = HERE(1); const int id = r[0], n = record(id); if (!n) wrong("record %d in the list of a tile: is this one?", id); HERE((uint32_t)n);
        if (id == 18) return;
        if (id == 16) { at = get32(r + 1); continue; }
        if (id == 48) {
            if (!f.ready || !f.window || !f.view || !f.config) wrong("a tile without its state");
            if (!loaded) shader(f.record, &s), loaded = true;
            for (at++;;) {
                const uint8_t *m = HERE(1); if (*m == 128) { at++; break; }
                if (*m == 130) { HERE(3); at = (at & ~31u) + (uint32_t)((int16_t)get16(m + 1) * 32); continue; }
                if (*m != 129) wrong("code %d in a compressed list", *m);
                HERE(7); const uint32_t i[3] = { get16(m + 1), get16(m + 3), get16(m + 5) }; paint(&f, &s, i); at += 7;
            }
            continue;
        }
        if (!state(&f, r)) wrong("record %d in the list of a tile", id);
        if (id == 65) loaded = false;
        at += (uint32_t)n;
    }
    wrong("the list of a tile has no end");
}
static void store(void)                                        // a tile goes into the memory, and is clear again
{
    const int left = frame.column * 64, top = frame.row * 64;
    for (int y = 0; y < 64 && top + y < frame.h; y++) for (int x = 0; x < 64 && left + x < frame.w; x++) {
        const int px = left + x, py = chip.fault == FAULT_ROWS && frame.t ? (top + y) ^ 16 : top + y;
        put32(ram + frame.to + (frame.t ? t_offset(px, py, frame.w) : (uint32_t)((py * frame.w + px) * 4)), frame.ink[y][x]);
    }
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) frame.ink[y][x] = frame.clear;
}
static void vc4_render(uint32_t at, uint32_t end)
{
    int n, tiles = 0; bool cleared = false, coloured = false, tile = false, listed = false, last = false; uint32_t pool_at = 0; const uint32_t from = at;
    memset(&frame, 0, sizeof frame), pass = chip.pass - 1;
    for (; at < end; at += (uint32_t)n) {
        const uint8_t *r = reads(at, 1, AT_LISTS, AT_TONGUES, 1, "the render list"); const int id = r[0]; n = record(id);
        if (last) wrong("record %d after the last tile", id);
        if (id == 7 || id == 8) wrong("a semaphore (%d) in the render list: nobody would ever lift it", id);
        if (!n || (id < 112 && id != 17 && id != 24 && id != 25 && id != 28) || id == 112) wrong("record %d in the render list", id);
        reads(at, (uint32_t)n, AT_LISTS, AT_TONGUES, 1, "the render list"); if (at + (uint32_t)n > end) wrong("the render list ends in the middle of record %d", id);
        if (id != 113 && id != 114 && !frame.w) wrong("record %d before 113", id);
        switch (id) {
        case 114: if (coloured) wrong("record 114 twice"); coloured = true, frame.clear = get32(r + 1); break;
        case 113: {
            if (frame.w) wrong("record 113 twice"); const uint32_t to = get32(r + 1), bits = get16(r + 9); const int w = (int)get16(r + 5), h = (int)get16(r + 7);
            if ((bits & 0x3f) != 4 || (bits & 0xff00) || (bits >> 6 & 3) > 1) wrong("record 113 with %04x: not 32 bits a pixel, in T-format or rows", bits);
            frame.t = bits >> 6 & 1; if (!w || !h || w > 768 || h > 432) wrong("a picture of %dx%d", w, h);
            if (!frame.t && w % 16) wrong("a page %d wide: no multiple of 16", w);
            if (to >> 30 != BUS >> 30) wrong("record 113: an address without 0xC: %08x", to);
            const uint32_t a = to & 0x3fffffff; bool page = false; for (int i = 0; i < 3; i++) page |= a == PAGES + (uint32_t)i * PAGE_STEP;
            if (frame.t) reads(to, (uint32_t)((w + 31) / 32 * ((h + 31) / 32) * 4096), AT_SKY, AT_GUARD2, 4096, "the sky"); else if (!page) wrong("the picture goes to %08x, and there is no page", to);
            frame.to = a, frame.w = w, frame.h = h, frame.wide = (w + 63) / 64, frame.high = (h + 63) / 64; break;
        }
        case 115: if (tile) wrong("a tile that was never stored"); frame.column = r[1], frame.row = r[2], tile = true, listed = false; if (frame.column >= frame.wide || frame.row >= frame.high) wrong("tile %d %d is outside", r[1], r[2]); break;
        case 28:                                               // stores nothing, but the tile is clear after it (L vc4_render_cl.c, "stale clear values")
            if (!tile) wrong("record 28 without a tile"); if (get16(r + 1) || get32(r + 3)) wrong("record 28 with %04x %08x: it should store nothing, and clear", get16(r + 1), get32(r + 3));
            if (tiles || cleared) wrong("record 28 in the middle"); cleared = true, tile = false; for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) frame.ink[y][x] = frame.clear;
            break;
        case 17: {
            if (!tile || listed) wrong("a list without its tile"); if (!cleared) wrong("the first tile has old things in it: no record 28"); const uint32_t to = get32(r + 1); listed = true;
            if (to >> 30 != BUS >> 30) wrong("record 17: an address without 0xC: %08x", to);
            int k = 0; while (k < binnings_kept && !(to >= binned[k].pool && to < binned[k].pool + POOL)) k++;
            if (k == binnings_kept) wrong("record 17 goes to %08x, and the binner has written no list there", to);
            if (binned[k].wide != frame.wide || binned[k].high != frame.high) wrong("the lists of %dx%d tiles for a picture of %dx%d", binned[k].wide, binned[k].high, frame.wide, frame.high);
            if (to != binned[k].pool + (uint32_t)((frame.row * frame.wide + frame.column) * binned[k].block)) wrong("tile %d %d gets the list of another one", frame.column, frame.row);
            if (pool_at && pool_at != binned[k].pool) wrong("tiles of two different pools"); pool_at = binned[k].pool; sublist(to, pool_at, pool_at + POOL); break;
        }
        case 24: case 25: {
            if (!tile || !listed) wrong("a tile is stored that has no list"); uint8_t *done = &frame.done[frame.row * frame.wide + frame.column]; if (*done) wrong("tile %d %d is there twice", frame.column, frame.row);
            *done = 1, tile = false, tiles++, last = id == 25, store(); break;
        }
        }
    }
    if (!last) wrong("the render list has no last tile (25): it would never be counted"); if (tiles != frame.wide * frame.high) wrong("%d tiles of %d", tiles, frame.wide * frame.high);
    for (int i = 0; i < frame.w * frame.h; i++) if (!frame.hit[i]) wrong("pixel %d %d is not painted", i % frame.w, i / frame.w);
    const int k = chip.pass - 1; drawn[k].to = frame.to, drawn[k].wide = frame.w, drawn[k].high = frame.h, drawn[k].t = frame.t, drawn[k].seen = true, drawn[k].tiles = tiles, drawn[k].length = end - from, drawn[k].pool = pool_at;
}
static void vc4_list(int thread) { const struct thread *c = &chip.ct[thread]; if (thread) vc4_render(c->ca, c->ea); else vc4_bin(c->ca, c->ea); }
#endif
