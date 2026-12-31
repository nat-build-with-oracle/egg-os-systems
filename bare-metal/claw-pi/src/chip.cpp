// See chip.h. A part of gpu.cpp, which includes it at its end: from there are the questions to the firmware, the layers, the registers and the look at the display.
//
// Who may touch the 3D part says one word, "owner": core 1 while it is READY, else core 0. Core 1 never waits for core 0, core 0 waits for core 1 two seconds at most, and
// neither of them waits for the chip without a limit. No register is read or written before the firmware has said that the power is on: an emulated Pi says nothing, and there it ends.
#include "chip.h"
#include "claw.h"

#if RASPPI == 3

#include "orb3d.h"
#include "orb-exact.h"
#include "v3d-run.h"
#include <circle/memory.h>
#include <math.h>
#include <stdarg.h>

namespace {

enum owner { OFF, STARTS, READY, BROKEN, GONE, TRIES };        // BROKEN: core 1 has let go, core 0 has to mend it. GONE: nobody tries again until "chip on"
enum owner owner = OFF;
enum owner who(void) { return __atomic_load_n(&owner, __ATOMIC_ACQUIRE); }
void give(enum owner to) { __atomic_store_n(&owner, to, __ATOMIC_RELEASE); }

enum { SHEETS = 2, PAGES_3 = 3, BETWEEN = 4096, BAND = 16, ORB_LAYER = 3, LETTERS_LAYER = 4 };         // "layer" has the numbers 1 and 2
enum { IN_TIME = 11000, TOO_LONG = 13000, SURE = 300, SECOND_US = 1000000, HERTZ = 400000000 };         // us: to be chosen; to be made smaller; between two looks at the most, if a time counts

struct orb3d orb;
struct v3d_run chip;
uint8_t *block, *room_of_pages;                                // block: ORB3D_BLOCK. The pages have BETWEEN bytes that nobody may touch before, between and behind them
uint32_t *sheet[SHEETS], *band;                                // the letters, all of the screen; and 16 rows of them over black, then over white
bool powered;                                                  // the firmware has said so. Only core 0
uint32_t ident0, ident1;
unsigned says_mhz, runs_mhz;
struct orb3d_picture lists;                                    // of the newest picture
int fits[ORB3D_PROGRAMS];                                      // the size for each program. SKY has none of its own

uint32_t *page_at(int i) { return (uint32_t *)(room_of_pages + BETWEEN + (size_t)i * (ORB3D_PAGE + BETWEEN)); }
uint64_t turns_of_monitor(int n) { return (uint64_t)n * (screen.turn ? screen.turn : 16667); }

// ---- what it says. With a shell at the other end ("chip try") each step stands there before it is done, and in the log: if the Pi stops, the last line says where

Shell *teller;
char trouble[170];                                             // STEP: REASON

void tell(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void tell(const char *fmt, ...)
{
    if (!teller) return;
    char line_[LOG_LENGTH - 8];
    va_list a;
    va_start(a, fmt);
    text_list(line_, sizeof line_, fmt, a);
    va_end(a);
    say("%s", line_);
    teller->print("%s\n", line_);
    let_others(30);                                            // it gets out
}

bool no(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
bool no(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    text_list(trouble, sizeof trouble, fmt, a);
    va_end(a);
    return false;
}

const char *stuck_where(void)                                  // what was there, for somebody who has the guide
{
    static char line_[150];
    const struct v3d_fault f = chip.fault;
    const struct orb3d_list l = f.in == V3D_TOP ? lists.top : lists.sky;
    if (f.in == V3D_IDLE) text(line_, sizeof line_, "stuck in the binner after %u us", f.us);
    else text(line_, sizeof line_, "stuck in %s after %u ms%s, list at byte %d of %u", f.in == V3D_TOP ? "TOP" : "SKY", f.us / 1000, f.moves ? ", still moving" : "", (int)(f.ca - l.at), l.end - l.at);
    text(line_ + strlen(line_), sizeof line_ - strlen(line_), ", cs %x pcs %x err %x dbge %x fdbg %x %x %x", f.cs, f.pcs, f.errstat, f.dbge, f.fdbgb, f.fdbgr, f.fdbgs);
    return line_;
}

// ---- memory

void clean(const void *p, size_t n) { CleanDataCacheRange((uintptr_t)p, n); }
void fresh(const void *p, size_t n) { DataSyncBarrier(); CleanAndInvalidateDataCacheRange((uintptr_t)p, n); DataSyncBarrier(); }         // before somebody reads what the chip has written

bool memory_there(void)                                        // once, in one piece, for ever: a chip that is late then hits nobody else
{
    if (block) return true;
    const size_t pages = PAGES_3 * (ORB3D_PAGE + BETWEEN) + BETWEEN, letters = ((size_t)screen.w * (size_t)screen.h * 4 + 4095) & ~(size_t)4095, rows = 2 * BAND * (size_t)screen.w * 4;
    const size_t rest_ = pages + SHEETS * letters + ((rows + 4095) & ~(size_t)4095), all = ORB3D_BLOCK + rest_ + 4096;
    if (CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW) < all + (32 << 20)) return no("memory: there are no %u MB for it", (unsigned)(all >> 20) + 1);
    char *m = new char[all];
    if (!m) return no("memory: there is none");
    const uintptr_t at = ((uintptr_t)m + 4095) & ~(uintptr_t)4095;
    const uint32_t away = orb3d_away(at, (uint32_t)rest_);
    uint8_t *const other = (uint8_t *)(away ? at : at + ORB3D_BLOCK);
    room_of_pages = other;
    for (int i = 0; i < SHEETS; i++) sheet[i] = (uint32_t *)(other + pages + (size_t)i * letters);
    band = (uint32_t *)(other + pages + SHEETS * letters);
    memset(other, 0, pages + SHEETS * letters);
    for (int i = 0; i <= PAGES_3; i++)
        for (size_t k = 0; k < BETWEEN; k += 4) *(uint32_t *)(other + (size_t)i * (ORB3D_PAGE + BETWEEN) + k) = ORB3D_WHOLE;
    fresh(other, pages + SHEETS * letters);
    block = (uint8_t *)(at + away);
    return true;
}

unsigned touched(void)                                         // words that nobody may write to and that have changed. Not out of our own cache, there they always look whole
{
    fresh(block + ORB3D_GUARD_AT, ORB3D_GUARD), fresh(block + ORB3D_GUARD2_AT, ORB3D_GUARD);
    unsigned n = orb3d_guards(&orb);
    for (int i = 0; i <= PAGES_3; i++) {
        const uint32_t *g = (const uint32_t *)(room_of_pages + (size_t)i * (ORB3D_PAGE + BETWEEN));
        fresh(g, BETWEEN);
        for (size_t k = 0; k < BETWEEN / 4; k++) n += g[k] != ORB3D_WHOLE;
    }
    return n;
}

// ---- power, clock, the lists that stay

uint32_t read_it(void *, unsigned reg) { return get(reg); }
void write_it(void *, unsigned reg, uint32_t v) { DataSyncBarrier(); set(reg, v); }
uint64_t time_of_it(void *) { return clock_us(); }

enum { SPARE_AT = 0x308, MARK = 0x5afe5000 };                  // a register that is 0 after a reset (table 60 of the guide) and that nobody uses, for "chip try hang"
bool marked;                                                   // MARK was in it when the power went off

void power_away(void)
{
    if (!powered) return;
    if (chip.o.set) v3d_stop(&chip);
    power(0);
    powered = false;
}

bool power_there(void)
{
    tell("1 power: asks the firmware for the 3D part (domain 11)");
    const int was = power(-1), is = power(1);
    tell("1 power: it was %d, now it is %d (-1: the firmware does not say)", was, is);
    if (is != 1) return no("power: the firmware %s", is ? "does not say that the 3D part is on" : "does not switch the 3D part on");
    powered = true;
    let_others(2);
    tell("1 power: reads the first two registers");
    if (marked) {                                              // before v3d_wake: that writes a 0 there
        marked = false;
        if (get(SPARE_AT) == MARK) return no("hang: the power switch of the firmware resets nothing, a register still has its old value");
        tell("8 hang: a register has forgotten its value, so that was a reset");
    }
    static const struct v3d_ops ops = { read_it, write_it, time_of_it, NULL };
    const bool known = v3d_wake(&chip, &ops, &ident0, &ident1);
    tell("1 power: 0x%08x 0x%08x: revision %u, %u slices with %u QPUs, %u KB for corners", ident0, ident1, ident1 & 15, ident1 >> 4 & 15, ident1 >> 8 & 15, ident1 >> 28 ? ident1 >> 28 : 16);
    if (!known) return chip.o.set = NULL, no("power: it says 0x%08x, and that is not V3D 2", ident0);
    tell("2 clock: asks for %u MHz", HERTZ / 1000000);
    uint32_t m[3] = { 5, HERTZ, 0 };
    ask(0x38002, m, 3);
    says_mhz = mhz(0x30002), runs_mhz = mhz(0x30047);
    if (!teller) return true;
    uint32_t volts[2] = { 1, 0 }, held = 0xffff;
    ask(0x30003, volts, 2), ask(0x30046, &held, 1);
    tell("2 clock: the firmware says %u MHz, measured %u, at least %u, at most %u. %u mV, held back 0x%x, %d degrees. L2 cache %s", says_mhz, runs_mhz, mhz(0x30007), mhz(0x30004), volts[1] / 1000, held,
         processor(true).degrees, get(L2_CACHE) & 1 ? "on" : "OFF");
    return true;
}

void breathe(void) { let_others(); }

bool lists_there(void)                                         // after each time the power was off
{
    tell("3 bins: words, records and lists into the memory at 0x%08x", bus(block));
    orb3d_start(&orb, block, bus(block));
    fresh(block, ORB3D_BLOCK);                                 // without that the chip reads what was in the memory before
    for (int size = 0; size < ORB3D_SIZES; size++)
        for (int p = 0; p < ORB3D_PROGRAMS; p++) {
            tell("3 bins: %dx%d, %s", orb3d_sizes[size].w, orb3d_sizes[size].h, p == ORB3D_SKY ? "SKY" : p == ORB3D_TOP ? "TOP" : "FLAMES");
            const struct orb3d_list l = orb3d_binning(&orb, size, (enum orb3d_program)p);
            fresh(block + ORB3D_STATES_AT, ORB3D_STATES), fresh(block + ORB3D_RECORDS_AT, 0x1000);
            awake me;
            const uint64_t start = clock_us();
            if (!v3d_bin(&chip, l.at, l.end, breathe)) return no("bins: %s", stuck_where());
            const uint32_t took = (uint32_t)(clock_us() - start);
            if (teller) tell("3 bins: %u us, %u bytes of its pool, pcs %x err %x", took, get(POOL_AT) - bus(block) - (uint32_t)(size * ORB3D_PROGRAMS + p) * ORB3D_POOL, get(PIPELINE), get(ERRORS));
        }
    return true;
}

// ---- pictures that nobody sees, on core 0

void begin_picture(const struct flow_look *l, int size, bool grey, int page_)          // any core that has the chip
{
    lists = orb3d_picture(&orb, l, size, grey, bus(page_at(page_)));
    for (int i = 0; i < lists.cleans; i++) clean(block + lists.clean[i][0], lists.clean[i][1]);
    DataSyncBarrier();
    v3d_begin(&chip, lists.sky.at, lists.sky.end, lists.top.at, lists.top.end);
}

struct shot { uint32_t sky, all; bool sure; };                 // us. sure: core 0 has looked often enough to believe it

bool paint(const struct flow_look *l, int size, bool grey, int page_, struct shot *took, bool clock = false)
{
    awake me;                                                  // else core 0 sleeps up to 1 ms between two looks
    begin_picture(l, size, grey, page_);
    if (clock) runs_mhz = mhz(0x30047);                        // while it draws: that is the one that counts
    uint64_t last = clock_us();
    for (uint32_t longest = 0;;) {
        const enum v3d_state s = v3d_step(&chip);
        const uint64_t t = clock_us();
        if (t - last > longest) longest = (uint32_t)(t - last);
        last = t;
        if (s == V3D_DONE) return *took = { chip.sky_us, chip.sky_us + chip.top_us, longest <= SURE }, true;
        if (s != V3D_SKY && s != V3D_TOP) return no("picture: %s", stuck_where());
        let_others();
    }
}

const char *const example_name[] = { "silent", "voice", "flames", "grey" };
enum { EXAMPLES = 4 };

struct flow_look example(int i, float time)
{
    static unsigned char none[SOUND_BARS], talks[SOUND_BARS];
    if (!talks[20]) for (int k = 0; k < SOUND_BARS; k++) talks[k] = (unsigned char)(255 * fabsf(sinf((float)(k * k) / 900)) * (1 - (float)k / 300));
    struct flow_look l = { };
    l.time = time, l.spectrum = none, l.shorter = 0.22f;
    if (i == 1) l.level = 0.5f, l.bass = 0.3f, l.voice = 0.8f, l.spectrum = talks;
    if (i == 2) l.power = 1;
    return l;
}

int far_from_0(int v) { return v < 0 ? -v : v; }               // Circle has no abs()
struct judged { float mean; int most, nowhere, looked, clear; };       // clear: pixels that let something through, and none should
uint32_t greyed(uint32_t p) { return (((p >> 16 & 255) * 54 + (p >> 8 & 255) * 104 + (p & 255) * 18) >> 8) * 0x10101; }          // as Monitor::grey in claw.cpp
int apart(uint32_t a, uint32_t b)
{
    int most = 0;
    for (int i = 0; i < 24; i += 8) if (const int d = far_from_0((int)(a >> i & 255) - (int)(b >> i & 255)); d > most) most = d;
    return most;
}
uint32_t right(const struct flow_look *l, int w, int h, int x, int y, bool grey) { const uint32_t c = flow_exact_colour(l, w, h, x, y); return grey ? greyed(c) : c; }
uint32_t beside(const struct flow_look *l, int w, int h, int x, int y, bool grey, int k)              // the same at one of 25 places around the middle of this pixel, a fifth of it away at most
{
    float c[3];
    flow_exact_at(l, w, h, (float)x + 0.1f * (float)(3 + k % 5), (float)y + 0.1f * (float)(3 + k / 5), c);
    const uint32_t p = (uint32_t)(c[0] * 255 + 0.5f) << 16 | (uint32_t)(c[1] * 255 + 0.5f) << 8 | (uint32_t)(c[2] * 255 + 0.5f);
    return grey ? greyed(p) : p;
}

// One pixel of 16 against the picture as it is defined. The end of a bar is hard, and there a fifth of a pixel is another colour: so nowhere counts those that are right at no place so near
struct judged judge(const struct flow_look *l, int size, bool grey, int page_, bool over_head = false, bool swapped = false)
{
    const int w = orb3d_sizes[size].w, h = orb3d_sizes[size].h;
    const uint32_t *px = page_at(page_);
    struct judged j = { };
    uint64_t sum = 0;
    fresh(px, (size_t)w * (size_t)h * 4);
    for (int y = 0; y < h; y += 4, let_others())
        for (int x = y / 4 * 3 % 4; x < w; x += 4) {
            uint32_t g = px[(size_t)(over_head ? h - 1 - y : y) * w + x];
            j.clear += g >> 24 != 255;
            if (swapped) g = (g & 0xff00) | (g >> 16 & 255) | (g & 255) << 16;
            const uint32_t e = right(l, w, h, x, y, grey);
            const int d = apart(e, g);
            for (int i = 0; i < 24; i += 8) sum += (unsigned)far_from_0((int)(e >> i & 255) - (int)(g >> i & 255));
            if (d > j.most) j.most = d;
            j.looked++;
            bool there = d <= 12;
            for (int k = 0; k < 25 && !there; k++) there = apart(beside(l, w, h, x, y, grey, k), g) <= 12;
            j.nowhere += !there;
        }
    j.mean = (float)sum / (3 * (float)j.looked);
    return j;
}

bool good(const struct judged &j) { return j.mean <= 1.5f && j.nowhere * 200 <= j.looked && !j.clear; }         // rough: a chip that calculates less exactly than the test on a computer is no wrong one

bool looks_right(float *worst)                                 // four pictures in the largest size, and voice and flames in the others: each has lists, corners and a sky of its own, and may be used later
{
    *worst = 0;
    bool all = true;
    static const uint8_t todo[][2] = { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 3, 0 }, { 1, 1 }, { 2, 1 }, { 1, 2 }, { 2, 2 } };         // example, size
    for (const auto &t : todo) {
        const int i = t[0], size = t[1], w = orb3d_sizes[size].w, h = orb3d_sizes[size].h;
        const struct flow_look l = example(i, 61);
        const bool grey = i == 3;
        struct shot took;
        tell("4 one picture: %s, %dx%d", example_name[i], w, h);
        if (!paint(&l, size, grey, 0, &took)) return false;
        const unsigned n = touched();
        tell("4 one picture: SKY %u us, the rest %u us, %u words changed where nobody may write", took.sky, took.all - took.sky, n);
        if (n) return no("picture: %u words changed where nobody may write", n);
        const struct judged j = judge(&l, size, grey, 0);
        if (j.mean > *worst) *worst = j.mean;
        tell("5 is it right? %s, %dx%d: %.2f of 255 apart, at most %d, %d of %d nowhere, %d not opaque: %s", example_name[i], w, h, (double)j.mean, j.most, j.nowhere, j.looked, j.clear, good(j) ? "yes" : "NO");
        if (good(j)) continue;
        all = no("picture: %s in %dx%d is %.2f of 255 apart, %d of %d nowhere", example_name[i], w, h, (double)j.mean, j.nowhere, j.looked);
        if (!teller) return false;
        tell("5 is it right? upside down %.2f, red and blue changed %.2f, both %.2f", (double)judge(&l, size, grey, 0, true).mean, (double)judge(&l, size, grey, 0, false, true).mean, (double)judge(&l, size, grey, 0, true, true).mean);
        for (int row = 0; row < 18; row++) {                   // 16 x 9 fields, eight in a line
            char line_[160] = "";
            const int y = (2 * (row / 2) + 1) * h / 18;
            for (int k = 0; k < 8; k++) {
                const int x = (2 * (row % 2 * 8 + k) + 1) * w / 32;
                text(line_ + strlen(line_), sizeof line_ - strlen(line_), " %06x/%06x", page_at(0)[y * w + x] & 0xffffff, right(&l, w, h, x, y, grey));
            }
            tell("5 got/wanted, row %d:%s", row / 2, line_);
        }
    }
    return all;
}

struct times_of { uint32_t middle, longest, sky; };

bool measure(enum orb3d_program p, int size, int n, struct times_of *to)               // n pictures that count
{
    uint32_t all[20], sky = 0;
    int got = 0;
    for (int i = 0; got < n && i < 20 * n; i++) {
        struct shot took;
        const struct flow_look l = example(p == ORB3D_FLAMES ? 2 : 1, 61 + (float)i / 60);
        if (!paint(&l, size, false, i % PAGES_3, &took, i == 1)) return false;
        if (i && took.sure) sort_in(all, got++, took.all), sky += took.sky;            // the first one is there to get warm
        let_others(1);                                         // the cores draw at the same time, and all of them share the memory
    }
    if (got < n) return no("times: core 0 had no time to look, only %d of %d pictures count", got, n);
    *to = { all[n / 2], all[n - 1], sky / (uint32_t)n };
    return true;
}

bool sizes_there(struct times_of best[ORB3D_PROGRAMS])         // the largest one that is always ready in time
{
    for (int p = ORB3D_TOP; p <= ORB3D_FLAMES; p++) {
        int size = 0;
        for (; size < ORB3D_SIZES; size++) {
            if (!measure((enum orb3d_program)p, size, 10, &best[p])) return false;
            if (best[p].longest <= IN_TIME) break;
        }
        if (size == ORB3D_SIZES) return no("times: too slow, %s of %dx%d take up to %.1f ms", p == ORB3D_TOP ? "pictures" : "flames", orb3d_sizes[size - 1].w, orb3d_sizes[size - 1].h, best[p].longest / 1000.);
        fits[p] = size;
    }
    return true;
}

// ---- the layers

bool put_both(const struct plane *a, const struct plane *b)    // in one message. b NULL: only one. "Yes" of the firmware proves nothing, seen() does
{
    enum { WORDS_ = 3 + sizeof *a / 4 };
    uint32_t m[2 * WORDS_];
    for (int i = 0; i < 2; i++) {
        uint32_t *to = m + i * WORDS_;
        const struct plane *from = i ? b : a;
        if (from) to[0] = 0x48015, to[1] = to[2] = sizeof *from, memcpy(to + 3, from, sizeof *from);
    }
    CBcmPropertyTags firmware;
    return firmware.GetTags(m, (b ? 2 : 1) * WORDS_ * 4);
}

struct plane plane_of(int number, int kind, const uint32_t *px, int w, int h)          // over all of the monitor
{
    struct plane p = { };
    p.display = (uint8_t)monitor.display, p.number = (uint8_t)number, p.kind = (uint8_t)kind, p.layer = (int8_t)(number == ORB_LAYER ? 1 : 2);
    p.w = (uint16_t)w, p.h = (uint16_t)h, p.pitch = (uint16_t)(w * 4);
    p.from_w = (uint32_t)w << 16, p.from_h = (uint32_t)h << 16;
    p.to_w = (uint16_t)monitor.w, p.to_h = (uint16_t)monitor.h;
    p.alpha = 255, p.parts = 1, p.at[0] = bus(px);
    return p;
}
struct plane orb_plane(int page_, int size) { return plane_of(ORB_LAYER, WITHOUT_ALPHA, page_at(page_), orb3d_sizes[size].w, orb3d_sizes[size].h); }
struct plane letters_plane(int i) { return plane_of(LETTERS_LAYER, WITH_ALPHA, sheet[i], screen.w, screen.h); }

bool no_layers(void)
{
    struct plane a = { }, b = { };
    a.display = b.display = (uint8_t)monitor.display, a.number = ORB_LAYER, b.number = LETTERS_LAYER;
    return put_both(&a, &b);
}

bool seen(struct shown *s)                                     // small: one of our pages. line: one of our pictures of letters. false: nobody knows
{
    return look_at_display(s, room_of_pages, PAGES_3 * (ORB3D_PAGE + BETWEEN), sheet[0], (size_t)((uint8_t *)band - (uint8_t *)sheet[0]));
}

bool wide(int w, int h) { return w * 9 * 100 >= h * 16 * 99 && w * 9 * 100 <= h * 16 * 101; }        // 16:9, one percent off at most

bool monitor_there(void)
{
    find_monitor();
    tell("7 layers: display %u, %dx%d, our screen %dx%d", monitor.display, monitor.w, monitor.h, screen.w, screen.h);
    return (wide(screen.w, screen.h) && wide(monitor.w, monitor.h)) || no("layers: the monitor is not 16:9, the orb would be an egg");
}

bool layer_there_(void)                                        // a corner of our page in a corner of the monitor, for two moments
{
    struct shown s;
    struct plane p = orb_plane(0, 0), none = { };
    p.w = p.h = p.to_w = p.to_h = 16, p.from_w = p.from_h = 16 << 16, p.pitch = (uint16_t)(orb3d_sizes[0].w * 4);
    none.display = p.display, none.number = p.number;
    if (!put_both(&p, NULL)) return put_both(&none, NULL), no("layers: the firmware refuses the message");         // or its answer came too late, and it is there
    const auto comes = [&](bool there) {                       // more than one look: the firmware may be writing its list just then
        for (int i = 0; i < 6; i++) if (let_others(50), seen(&s) && s.small == there) return true;
        return false;
    };
    const bool there = comes(true);
    put_both(&none, NULL);
    if (!there) return no("layers: the firmware shows no layer");
    return comes(false) || no("layers: the firmware does not take a layer away");
}

// ---- core 1: the pictures that somebody sees

struct { unsigned pictures, late, breaks, smaller; uint32_t longest; } counts;         // written by core 1, breaks by core 0

struct {
    int page_, size;                                           // of the picture that is made or was made last
    enum orb3d_program program;
    bool up, by_cores, skip;                                   // up: our layers cover the pages of the cores. by_cores: a picture of theirs has come since. skip: they draw the next one
    uint64_t begun, hide_at, look_at, slow[ORB3D_PROGRAMS][2], refused[2];
    int misses;                                                // so often the display hardware did not know our page, one after the other
    uint32_t lately;
} lead_;

struct {                                                       // the letters over the orb
    bool on, any;                                              // on: core 1 reads the view of the words for them. any: number and row say something
    unsigned number;                                           // of the words
    int to, row, up;                                           // into which sheet, how far. up: this one is on the monitor, -1: none
    uint64_t begun, free_at;                                   // free_at: until then the monitor may still read the other sheet
} ink;

const char *over;                                              // why core 1 gives up for good. NULL: the chip is stuck, and may be mended
volatile bool back;                                            // core 0 wants the chip

void give_up(const char *why) { if (who() == READY) over = why, give(BROKEN); }

// The same over black and over white: the difference says how much shines through. The colours are already multiplied by it, which is likely what the firmware wants ("chip try"
// shows both forms). For the shade it makes no difference, that is black
void see_through(uint32_t *to, const uint32_t *black, const uint32_t *white, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const uint32_t b = black[i] & 0xffffff, a = 255 - ((white[i] >> 8 & 255) - (b >> 8 & 255));
        to[i] = (a & 255) << 24 | b;
    }
}

bool letters_ready(void) { return ink.any && ink.row >= screen.h && ink.number == claw_words_number(); }           // all of the newest words are in a sheet

bool write_letters(void)                                       // the next rows of them. false: there is nothing to do
{
    const unsigned number = claw_words_number();
    const uint64_t t = clock_us();
    if (!ink.any || ink.number != number) {
        const int to = ink.up < 0 ? ink.to : !ink.up;
        if (t < ink.free_at) return false;
        ink = { true, true, number, to, 0, ink.up, t, ink.free_at };
    }
    if (ink.row >= screen.h) return false;
    if (!ink.on) ink.on = true, ink.begun = t;                 // the same words as before the cores drew: it goes on where it was
    const int y0 = ink.row, y1 = y0 + BAND < screen.h ? y0 + BAND : screen.h;
    const size_t n = (size_t)(y1 - y0) * (size_t)screen.w, pitch = (size_t)screen.w * 4;
    uint32_t *const white = band + BAND * screen.w, *const to = sheet[ink.to] + (size_t)y0 * (size_t)screen.w;
    memset(band, 0, n * 4), memset(white, 255, n * 4);
    claw_words(band, pitch, screen.w, y0, y1), claw_words(white, pitch, screen.w, y0, y1);
    see_through(to, band, white, n);
    clean(to, n * 4);
    ink.row = y1;
    if (y1 == screen.h) ink.on = false;
    return true;
}

void look_whether_shown(uint64_t t)                            // the firmware always says yes. If it shows nothing, the monitor would keep an old picture for ever
{
    struct shown s;
    if (!seen(&s)) lead_.look_at = lead_.up ? t + SECOND_US : 0;                       // no display is on just now
    else if (!lead_.up) {
        lead_.look_at = s.small || s.line ? t + SECOND_US : 0;
        if (lead_.look_at) no_layers();                        // a layer that stays lies over all that the cores draw
    } else if (s.small) lead_.misses = 0, lead_.look_at = t + SECOND_US;
    else if (++lead_.misses < 3) lead_.look_at = t + turns_of_monitor(2);
    else lead_.look_at = t + SECOND_US, give_up("layers: the firmware shows no layer");
}

// ---- core 0: the task

bool on, wish;                                                 // what was said last; and the task has not begun with it yet
char last_line[LOG_LENGTH];

void line_out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void line_out(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    text_list(last_line, sizeof last_line, fmt, a);
    va_end(a);
    say("%s", last_line);
}

void ends(void) { power_away(), give(GONE), line_out("chip: %s: the cores draw", trouble); }

bool no_layers_left(void)                                      // of before: core 1 takes them away after its next picture
{
    for (int i = 0; i < 200 && lead_.up; i++) let_others(10);
    return !lead_.up || no("layers: core 1 does not take the old ones away");
}

void begins(void)                                              // from nothing to pictures, or one line that says why not
{
    give(STARTS);
    float worst = 0;
    struct times_of best[ORB3D_PROGRAMS] = { };
    if (!no_layers_left()) return ends();
    if (!(power_there() && monitor_there() && memory_there() && lists_there() && looks_right(&worst) && sizes_there(best) && layer_there_())) return ends();
    if (const unsigned n = touched()) return no("picture: %u words changed where nobody may write", n), ends();
    if (!on) return power_away(), give(OFF), line_out("chip: off: the cores draw");    // somebody has changed his mind meanwhile
    lead_ = { }, ink = { }, ink.up = -1, over = NULL, back = false;
    lead_.lately = best[ORB3D_TOP].longest;
    const struct orb3d_size a = orb3d_sizes[fits[ORB3D_TOP]], b = orb3d_sizes[fits[ORB3D_FLAMES]];
    line_out("chip: V3D 2.%u, %u QPUs, %u MHz (measured %u), %dx%d %.1f ms, flames %dx%d %.1f ms, %.2f of 255 apart: the chip draws", ident1 & 15, (ident1 >> 4 & 15) * (ident1 >> 8 & 15), says_mhz, runs_mhz,
             a.w, a.h, best[ORB3D_TOP].longest / 1000., b.w, b.h, best[ORB3D_FLAMES].longest / 1000., (double)worst);
    give(READY);
}

bool taken_back(void)                                          // core 1 answers in every round, whatever is on the monitor
{
    back = true;
    for (int i = 0; i < 200 && who() == READY; i++) let_others(10);
    back = false;
    return who() != READY;
}

void mends(void)
{
    static uint32_t before[2];                                 // when it was stuck the last two times
    if (over) return no("%s", over), ends();
    const bool often = before[1] && now() - before[1] < 600000;
    counts.breaks++;
    line_out("chip: %s, picture %u, time %u: the cores draw, power off and on", stuck_where(), counts.pictures, counts.breaks);
    before[1] = before[0], before[0] = now();
    if (often) return before[0] = before[1] = 0, no("stuck three times in ten minutes"), ends();
    let_others(200);
    power_away();                                              // the memory stays: whatever it still writes hits nobody
    let_others(10);
    begins();
}

class Chip : public CTask
{
public:
    Chip(void) { SetName("chip"); }
    void Run(void) override
    {
        while (!picture().frames) let_others(100);
        line_out("chip: off: the cores draw. \"chip on\" tries it");
        for (;; let_others(50)) {
            const enum owner o = who();
            if (o == TRIES) continue;
            if (!on && o == READY && !taken_back()) line_out("chip: core 1 does not let go, everything stays as it is"), on = true;
            else if (!on && (o == READY || o == BROKEN)) power_away(), give(OFF), line_out("chip: off: the cores draw");
            else if (!on && o == GONE) give(OFF), line_out("chip: off: the cores draw");
            else if (o == BROKEN) mends();
            else if (wish && (o == OFF || o == GONE)) wish = false, begins();
        }
    }
};

// ---- "chip try": all of it step by step, beside the pictures of the cores

void sky_seen(void)                                            // our idea of its order of pixels: away from the bars the page is the sky, only enlarged
{
    struct shot took;
    const struct flow_look l = example(0, 61);
    const int w = orb3d_sizes[0].w / 2, h = orb3d_sizes[0].h / 2;
    if (!paint(&l, 0, false, 0, &took)) return tell("5 sky: %s", trouble);
    fresh(block + ORB3D_SKY_AT, ORB3D_GUARD2_AT - ORB3D_SKY_AT), fresh(page_at(0), ORB3D_PAGE);
    uint64_t sum = 0;
    unsigned n = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float dx = ((float)x + 0.5f - (float)w / 2) / (float)h, dy = ((float)y + 0.5f - (float)h / 2) / (float)h, far = dx * dx + dy * dy;
            if (far > 0.10f * 0.10f && far < 0.48f * 0.48f) continue;
            const uint8_t *s = block + ORB3D_SKY_AT + orb3d_t(x, y, w);                // red first
            const uint32_t *p = page_at(0) + 2 * y * 2 * w + 2 * x;
            for (int c = 0; c < 3; c++) {
                const int k = 16 - 8 * c, mean = (int)((p[0] >> k & 255) + (p[1] >> k & 255) + (p[2 * w] >> k & 255) + (p[2 * w + 1] >> k & 255) + 2) / 4;
                sum += (unsigned)far_from_0(mean - s[c]), n++;
            }
        }
    tell("5 sky: as the processor reads it, %.2f of 255 apart from the page: %s", (double)sum / n, sum < 2 * (uint64_t)n ? "the order of its pixels is right" : "THE ORDER OF ITS PIXELS IS ANOTHER ONE");
}

bool counters(enum orb3d_program p, int size)
{
    enum { CLEAR_ = 0x670, ENABLE = 0x674, COUNT = 0x680, WHAT = 0x684, KINDS = 8 };   // bit 31 of ENABLE is reserved in the guide. Linux sets it
    static const uint8_t what[KINDS] = { 13, 16, 17, 18, 21, 23, 25, 29 };             // table 82
    struct shot took;
    const struct flow_look l = example(p == ORB3D_FLAMES ? 2 : 1, 61);
    for (int i = 0; i < KINDS; i++) write_it(NULL, WHAT + 8 * i, what[i]);
    write_it(NULL, CLEAR_, 0xffff), write_it(NULL, ENABLE, 1u << 31 | ((1 << KINDS) - 1));
    const bool well = paint(&l, size, false, 0, &took);
    uint32_t c[KINDS] = { };
    for (int i = 0; well && i < KINDS; i++) c[i] = get(COUNT + 8 * i);
    if (!well) return false;                                   // stuck: no register any more
    write_it(NULL, ENABLE, 0);
    tell("6 counters, in 1000: QPUs idle %u, words %u, waits for textures %u, for tiles %u; missed: words %u, numbers %u, textures %u, L2 %u", c[0] / 1000, c[1] / 1000, c[2] / 1000, c[3] / 1000, c[4] / 1000, c[5] / 1000,
         c[6] / 1000, c[7] / 1000);
    return true;
}

bool all_times(void)
{
    int fit[ORB3D_PROGRAMS] = { -1, -1, -1 };
    for (int p = ORB3D_TOP; p <= ORB3D_FLAMES; p++)
        for (int size = 0; size < ORB3D_SIZES; size++) {
            const char *name = p == ORB3D_TOP ? "TOP" : "FLAMES";
            struct times_of t;
            tell("6 times: %s, %dx%d", name, orb3d_sizes[size].w, orb3d_sizes[size].h);
            if (!measure((enum orb3d_program)p, size, 20, &t)) return false;
            tell("6 times: middle %.2f ms, longest %.2f, SKY %.2f, the rest %.2f. The chip runs with %u MHz", t.middle / 1000., t.longest / 1000., t.sky / 1000., (t.middle - t.sky) / 1000., runs_mhz);
            if (fit[p] < 0 && t.longest <= IN_TIME) fit[p] = size;
            if (!counters((enum orb3d_program)p, size)) return false;
        }
    for (int p = ORB3D_TOP; p <= ORB3D_FLAMES; p++)
        if (fit[p] < 0) tell("6 times: %s is too slow in each size", p == ORB3D_TOP ? "TOP" : "FLAMES");
        else tell("6 times: %s would get %dx%d", p == ORB3D_TOP ? "TOP" : "FLAMES", orb3d_sizes[fit[p]].w, orb3d_sizes[fit[p]].h);
    return true;
}

bool layers_shown(Shell *s)                                    // orb and letters for 20 s
{
    enum { SECONDS = 20 };
    uint32_t *const to = sheet[0];
    const int w = screen.w, h = screen.h;
    memset(to, 0, (size_t)w * (size_t)h * 4);
    letters_draw(to, (size_t)w * 4, w, 0, h, &letters_large, w / 16, h / 16, "THE CHIP DRAWS THE ORB, THE DISPLAY HARDWARE LAYS THIS OVER IT", 0xffffff, 255);
    letters_draw(to, (size_t)w * 4, w, 0, h, &letters_large, w / 16, h * 13 / 16, "A                    B", 0xffffff, 255);
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) if (to[i]) to[i] = 0xff000000 | (to[i] & 0xffffff);
    for (int y = h * 14 / 16; y < h * 15 / 16; y++)            // half of a white pane, in both forms
        for (int x = 0; x < w / 8; x++) to[y * w + w / 16 + x] = 0x80808080, to[y * w + w / 16 + w / 4 + x] = 0x80ffffff;
    fresh(to, (size_t)w * (size_t)h * 4);
    struct spent message = { };
    struct shown d;
    bool looked = false, good_ = true;
    const uint32_t start = now();
    tell("7 layers: orb and letters for %d s. Fields A and B: which one is like thin white glass? A: as the driver does it", SECONDS);
    for (int i = 0; now() - start < SECONDS * 1000 && !s->stopped(); i++) {
        struct shot took;
        const struct flow_look l = example(i / 100 % 3, 61 + (float)(now() - start) / 1000);
        const struct plane b = letters_plane(0);
        if (!paint(&l, 0, false, i % PAGES_3, &took)) { no_layers(); return false; }
        const struct plane a = orb_plane(i % PAGES_3, 0);
        const uint64_t at = clock_us();
        good_ = put_both(&a, i ? NULL : &b) && good_;
        const uint32_t us = (uint32_t)(clock_us() - at);
        message.n++, message.us += us;
        if (us > message.most) message.most = us;
        if (!looked && now() - start > 1000) {
            looked = true;
            if (seen(&d)) tell("7 layers: the display hardware shows %d on %dx%d. Our orb is %s, our letters are %s", d.layers, d.w, d.h, d.small ? "there" : "NOT THERE", d.line ? "there" : "NOT THERE");
            else tell("7 layers: nobody knows what the display hardware shows");
        }
        let_others(5);
    }
    no_layers();
    let_others(100);
    const uint32_t mean = message.n ? (uint32_t)(message.us / message.n) : 0;
    tell("7 layers: %u messages, %s, %u us each, the longest %u: it %s for the monitor", message.n, good_ ? "all taken" : "SOME REFUSED", mean, message.most, mean > turns_of_monitor(1) / 2 ? "waits" : "does not wait");
    if (seen(&d) && (d.small || d.line)) tell("7 layers: THEY DO NOT GO AWAY");
    return true;
}

bool hangs_and_comes_back(void)
{
    static uint8_t wait_for_ever[64] __attribute__((aligned(64))) = { 8, 1, 1, 1 };    // for a semaphore that nobody raises
    float worst;
    memset(wait_for_ever + 1, 1, sizeof wait_for_ever - 1);
    fresh(wait_for_ever, sizeof wait_for_ever);
    const uint32_t at = bus(wait_for_ever);
    tell("8 hang: a list that waits for ever");
    v3d_begin(&chip, at, at + sizeof wait_for_ever, at, at + sizeof wait_for_ever);
    lists.sky = { at, at + (uint32_t)sizeof wait_for_ever };
    enum v3d_state s_;
    while (s_ = v3d_step(&chip), s_ == V3D_SKY || s_ == V3D_TOP) let_others();
    if (s_ != V3D_STUCK) return no("hang: it did not wait, so this says nothing");
    tell("8 hang: %s", stuck_where());
    // The list is not reset first, as mends() does: that alone may cure it, and then this would say nothing about the switch. A reset shows in a register that forgets our mark
    write_it(NULL, SPARE_AT, MARK);
    if (get(SPARE_AT) != MARK) return no("hang: register %x does not keep what is written, so this says nothing", SPARE_AT);
    marked = true;
    tell("8 hang: power off for 10 ms, and on. The list still waits");
    const int is = power(0);
    if (is) return marked = false, no("hang: the firmware does not switch the 3D part off, it says %d", is);
    powered = false;
    let_others(10);
    if (!power_there()) return marked = false;
    if (!lists_there() || !looks_right(&worst)) return false;
    tell("8 hang: the power switch brings it back");
    return true;
}

void tries(Shell *s, bool hang)
{
    if (chip_busy()) return s->print("\"chip off\" first\n");
    give(TRIES);
    teller = s;
    float worst;
    ident0 = 0;
    bool well = no_layers_left() && power_there() && monitor_there() && memory_there() && lists_there();
    if (well) {
        const bool right_ = looks_right(&worst);
        well = chip.state != V3D_STUCK;
        if (!right_) tell("5 is it right? NO: %s", trouble);
        if (well) sky_seen(), well = chip.state != V3D_STUCK;
    }
    well = well && all_times() && layers_shown(s) && (!hang || hangs_and_comes_back());
    if (well) tell("chip try: at the end. %u words changed where nobody may write", touched());
    else tell("chip try: ends here: %s%s", trouble, ident0 ? "" : ". No register of the 3D part was touched");
    power_away();
    teller = NULL;
    on = wish = false;
    line_out("chip: off: the cores draw");
    give(OFF);
}

}

// ---- for core 1

bool chip_ready(void) { return who() == READY; }
uint32_t chip_us(void) { return lead_.lately; }
bool chip_letters_done(void) { return !ink.on || clock_us() - ink.begun > 100000; }    // never longer: the terminal waits for core 1 to take its new view
void chip_letters_stop(void) { ink.on = false, lead_.by_cores = true; }

void chip_turn(void)
{
    const uint64_t t = clock_us();
    if (back && who() == READY) give(OFF);
    if (lead_.up && lead_.by_cores) {                          // their page is on its way. The layers go when it is there
        if (!lead_.hide_at) lead_.hide_at = t + turns_of_monitor(1);
        else if (t >= lead_.hide_at) chip_hide();
    }
    if (lead_.look_at && t >= lead_.look_at) look_whether_shown(t);
}

// Rows of letters in the time that is left before the cores' picture is shown. One band in any case, or it might never be ready. Nothing is held afterwards: the view may change
void chip_letters_ahead(uint64_t until)
{
    if (who() != READY || ink.up >= 0) return;
    uint64_t longest = 0, t = clock_us();
    do {
        if (!write_letters()) break;
        const uint64_t end = clock_us();
        if (end - t > longest) longest = end - t;
        t = end;
    } while (t + longest < until);
    ink.on = false;
}

bool chip_begin(const struct flow_look *l, bool grey)
{
    if (who() != READY) return false;
    if (ink.up < 0 && !letters_ready()) return false;          // the orb would cover the words of the cores, and nothing would be there instead
    if (lead_.skip) return lead_.skip = false;
    lead_.by_cores = false, lead_.hide_at = 0;
    lead_.program = orb3d_which(l), lead_.size = fits[lead_.program];
    lead_.begun = clock_us();
    begin_picture(l, lead_.size, grey, lead_.page_);
    return true;
}

bool chip_wait(uint64_t late)
{
    for (uint64_t last = clock_us();;) {
        const enum v3d_state s = v3d_step(&chip);
        const uint64_t t = clock_us();
        if (s == V3D_DONE) {
            const uint32_t took = (uint32_t)(t - lead_.begun), of_chip = chip.sky_us + chip.top_us, blind = (uint32_t)(t - last);       // blind: core 1 did something else, it may have been ready since
            uint64_t *const slow = lead_.slow[lead_.program];
            counts.pictures++, counts.late += t > late;
            if (took > counts.longest) counts.longest = took;
            lead_.lately = took > lead_.lately ? took : lead_.lately - (lead_.lately - took) / 256;
            if (of_chip <= TOO_LONG + blind) return true;
            if (!slow[1] || t - slow[1] > 2 * SECOND_US) return slow[1] = slow[0], slow[0] = t, true;
            slow[0] = slow[1] = 0, counts.smaller++;           // three in two seconds: smaller, and never larger again by itself, or it would swing
            if (fits[lead_.program] + 1 < ORB3D_SIZES) fits[lead_.program]++;
            else give_up("times: too slow, also in the smallest size");
            return true;
        }
        if (s != V3D_SKY && s != V3D_TOP) return v3d_stop(&chip), over = NULL, give(BROKEN), false;
        last = t;
        // Nothing else before the second list has begun: the chip would stand still until somebody looks
        if (s != V3D_TOP || !(write_letters() || cores_think())) sleep_until(clock_us() + 100);
    }
}

bool chip_show(void)
{
    const uint64_t t = clock_us();
    const bool letters_new = letters_ready() && ink.to != ink.up;
    const struct plane a = orb_plane(lead_.page_, lead_.size), b = letters_plane(ink.to);
    const bool taken = put_both(&a, letters_new ? &b : NULL);
    lead_.up = true, lead_.page_ = (lead_.page_ + 1) % PAGES_3;                        // also if not: the answer may only be late, and then the layers are there and have to go
    if (!taken) {
        lead_.skip = true;                                     // the cores draw the next one
        if (lead_.refused[1] && t - lead_.refused[1] < 10 * SECOND_US) give_up("layers: the firmware refuses them");
        lead_.refused[1] = lead_.refused[0], lead_.refused[0] = t;
        return false;
    }
    if (letters_new) ink.up = ink.to, ink.free_at = clock_us() + turns_of_monitor(2);
    if (!lead_.look_at) lead_.look_at = clock_us() + turns_of_monitor(2);
    return true;
}

void chip_hide(void)
{
    if (!lead_.up) return;
    no_layers();
    lead_.up = false, lead_.hide_at = 0, lead_.misses = 0, ink.up = -1;
    ink.free_at = lead_.look_at = clock_us() + turns_of_monitor(2);                    // are they gone?
}

// ---- for the end

void chip_leave(void)
{
    const enum owner o = who();
    if (powered && chip.o.set) v3d_stop(&chip);
    if (lead_.up || o == TRIES || o == STARTS) no_layers();
    if (!powered) return;
    uint32_t m[2] = { 11, 0 };
    ask(0x38030, m, 2);
    powered = false;
}

void chip_panic(const uint32_t *rows, int y0, int y1)
{
    if (!block) return;
    for (int i = 0; i < SHEETS; i++) {
        uint32_t *const to = sheet[i] + (size_t)y0 * (size_t)screen.w;
        const size_t n = (size_t)(y1 - y0) * (size_t)screen.w;
        for (size_t k = 0; k < n; k++) to[k] = rows[k] | 0xff000000;
        clean(to, n * 4);
    }
}

// ---- for the others on core 0

void chip_start(void) { if (screen.w) new Chip; }
bool chip_busy(void) { return wish || (who() != OFF && who() != GONE); }               // wish: the task takes it in a moment

void chip_command(Shell *s, char **w)
{
    if (!screen.w) return s->print("there is no picture\n");
    if ((!strcmp(w[1], "try") || !strcmp(w[1], "on")) && (gpu_probes || layer_there)) return s->print("\"gpu\" or \"layer\" uses it just now\n");
    if (!strcmp(w[1], "try") && (!*w[2] || !strcmp(w[2], "hang"))) return tries(s, *w[2]);
    if (!strcmp(w[1], "on") || !strcmp(w[1], "off")) {
        if (who() == TRIES) return s->print("another shell tries it just now\n");
        const bool to = !strcmp(w[1], "on");
        on = to, wish = to && (who() == OFF || who() == GONE);
        for (int i = 0; i < 300 && !s->gone(); i++) {          // the task does it
            let_others(100);
            const enum owner o = who();
            if (!wish && (to ? o == READY || o == GONE : o == OFF)) break;
        }
    } else if (*w[1]) return s->print("chip, or: chip on, chip off, chip try, chip try hang\n");
    s->print("%s\n", last_line);
    if (!counts.pictures) return;
    s->print("%u pictures by the chip, %u of them late, the longest took %.1f ms, lately %.1f. Stuck %u times, made smaller %u times\n", counts.pictures, counts.late, counts.longest / 1000., lead_.lately / 1000.,
             counts.breaks, counts.smaller);
}

#else

void chip_start(void) { }
bool chip_ready(void) { return false; }
void chip_turn(void) { }
void chip_letters_stop(void) { }
void chip_letters_ahead(uint64_t) { }
bool chip_begin(const struct flow_look *, bool) { return false; }
bool chip_wait(uint64_t) { return false; }
bool chip_show(void) { return false; }
void chip_hide(void) { }
bool chip_letters_done(void) { return true; }
uint32_t chip_us(void) { return 0; }
void chip_leave(void) { }
void chip_panic(const uint32_t *, int, int) { }
bool chip_busy(void) { return false; }
void chip_command(Shell *s, char **) { s->print("a Raspberry Pi 4 has another 3D part, with other registers and lists: the cores draw\n"); }

#endif
