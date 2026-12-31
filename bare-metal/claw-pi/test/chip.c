// The checker of the graphics chip: the lists, the words and the state machine that are shipped, on a chip made of memory (vc4.h, qpu.h). test/chip.sh builds and starts it.
//   pictures   three sizes and all states against the picture as it is defined (orb-exact.h), and that against flow.c, which draws on the cores
//   faults     each fault that somebody makes on purpose has to be noticed, and for the right reason
//   machine    the state machine of v3d-run.c with a chip that is slow, hangs, fails or lies
// Not shown here: time, the real caches, binner and precision, and whether the firmware shows it. And nothing in the repository runs the hardware half of chip.cpp (its cleans, bus
// addresses, power and layers): the emulator ends at the power, and begin() below only does the same as chip.cpp has to. That part was only read. Numbers that are expected come from the guide and the design, not from orb3d.c
#include "vc4.h"
#include "orb3d.h"
#include "v3d-run.h"
#include "orb-exact.h"
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static struct orb3d orb;
static struct v3d_run gpu;
static const struct v3d_ops ops = { vc4_get, vc4_set, vc4_us, NULL };
static const int sizes[3][2] = { { 768, 432 }, { 640, 360 }, { 480, 270 } };
static unsigned rested; static void rest(void) { chip.now += 50, rested++; }
static void need(bool good, const char *what) { if (!good) wrong("%s", what); }

// ---- what goes wrong on purpose. Each is done to the memory of the chip, after everything was right
enum fault {
    NOTHING, BIT_SKY, BIT_TOP, BIT_FLAMES, NO_ADDRESS, OTHER_SIZE, LUMINANCE, SMALL_TONGUES, ROWS, TILE_TWICE, NO_CLEAR_BETWEEN, NO_CLEAR_BEFORE, BPOS_SET, ODD_PAGE, NOT_CLEANED, GUARD, SEMAPHORE_RENDER, SEMAPHORE_BIN,
    BARE_BIN, BARE_PAGE, BARE_TEXTURE, BARE_WORDS, TWO_THREADS, STATES, WHILE_RUNNING, ONE_CORNER, NO_FORMAT, NO_LAST, OTHER_POOL, SIXTEEN_BITS, NO_NOTHING,
};
static enum fault fault; static int which;

static uint32_t find(uint32_t at, uint32_t end, int id, int skip)      // a record, in the memory of the chip
{
    for (at &= 0x3fffffff, end &= 0x3fffffff; at < end; at += (uint32_t)record(ram[at])) { if (ram[at] == id && !skip--) return at; if (!record(ram[at])) break; }
    printf("the test finds no record %d\n", id); exit(9);
}
static void insert(uint32_t at, struct orb3d_list *l, uint8_t id) { const uint32_t end = l->end & 0x3fffffff; memmove(ram + at + 1, ram + at, end - at), ram[at] = id, l->end++; }
static uint32_t record_of(const struct orb3d_list *l) { return get32(ram + find(l->at, l->end, 65, 0) + 1) & 0x3fffffff; }
static struct orb3d_list bins[3][3];                           // size, program
static uint32_t word_with(int program, uint32_t mask, uint32_t is)     // the number of a program that looks like this
{
    const uint32_t from = get32(ram + record_of(&bins[2][program]) + 8) & 0x3fffffff;
    for (uint32_t a = from; a < from + 0x400; a += 4) if ((get32(ram + a) & mask) == is) return a;
    printf("the test finds no number %08x\n", is); exit(9);
}
static void one_bit(int program)                               // makes a minimum out of an addition of the floats that was executed: opcode 1 to 3
{
    const unsigned char *did = seen[program != 0]; struct shader s; shader(BUS | record_of(&bins[2][program]), &s); int n = 0, many = 0;
    #define ADDS(i) (did[i] && s.p.code[i] >> 60 != 15 && s.p.code[i] >> 60 != 14 && (s.p.code[i] >> 24 & 31) == 1 && (s.p.code[i] >> 49 & 7) == 1)
    for (int i = 0; i < s.p.n; i++) many += ADDS(i);
    for (int i = 0; i < s.p.n; i++) if (ADDS(i) && n++ == many * (2 * which + 1) / 12) { const uint32_t at = (get32(ram + record_of(&bins[2][program]) + 4) & 0x3fffffff) + 8 * (uint32_t)i + 3; ram[at] ^= 2; printf("word %d: ", i); return; }
    printf("the test finds no addition\n"); exit(9);
}
static void meddle(struct orb3d_picture *p)                    // between the clean and the start
{
    const uint32_t mode = find(p->top.at, p->top.end, 113, 0), sky_p1 = 135u << 20 | 240 << 8 | 5, b = BLOCK;
    switch (fault) {
    case BIT_SKY: one_bit(0); break; case BIT_TOP: one_bit(1); break; case BIT_FLAMES: one_bit(2); break;
    case NO_ADDRESS: put32(ram + word_with(2, 0xfffff000, BUS | (b + AT_NUMBERS)), 0); break;
    case OTHER_SIZE: put32(ram + word_with(2, ~0u, sky_p1), which ? 216u << 20 | 384 << 8 | 5 : 135u << 20 | 224 << 8 | 5); break;
    case LUMINANCE: { const uint32_t a = word_with(2, ~0u, BUS | (b + AT_BARS) | 6 << 4); ram[a] = 5 << 4; break; }
    case SMALL_TONGUES: { uint8_t t[2048]; for (int i = 0; i < 1024; i++) memcpy(t + 2 * i, ram + b + AT_TONGUES + 64 * (i / 8) + 2 * (i % 8), 2); memcpy(ram + b + AT_TONGUES, t, 2048); break; }
    case ROWS: chip.fault = FAULT_ROWS; break;
    case TILE_TWICE: memcpy(ram + find(p->top.at, p->top.end, 115, 3), ram + find(p->top.at, p->top.end, 115, 2), 8); break;       // 115 and 17
    case ODD_PAGE: ram[mode + 5] -= 4; break;
    case SEMAPHORE_RENDER: insert(find(p->top.at, p->top.end, 17, 0), &p->top, 8); break;
    case BARE_PAGE: ram[mode + 4] &= 0x3f; break;
    case BARE_TEXTURE: ram[word_with(2, 0xfffff000, BUS | (b + AT_SKY)) + 3] &= 0x3f; break;
    case BARE_WORDS: ram[record_of(&bins[2][2]) + 7] &= 0x3f; break;
    case TWO_THREADS: ram[record_of(&bins[2][2])] = 0; break;
    case ONE_CORNER: { const uint32_t a = get32(ram + record_of(&bins[2][2]) + 12) & 0x3fffffff; for (int i = 0; i < 6; i++) if ((int16_t)get16(ram + a + 12 * i) > 0) { ram[a + 12 * i] -= 16; break; } break; }
    case NO_LAST: ram[(p->top.end & 0x3fffffff) - 1] = 24; break;
    case OTHER_POOL: for (int i = 0; i < 40; i++) { const uint32_t a = find(p->top.at, p->top.end, 17, i) + 1; put32(ram + a, get32(ram + a) - POOL); } break;       // the program TOP
    case SIXTEEN_BITS: ram[mode + 9] = 0x08; break;
    case NO_NOTHING: { const uint32_t a = find(p->top.at, p->top.end, 28, 0) - 3, e = p->top.end & 0x3fffffff; memmove(ram + a, ram + a + 10, e - a - 10), p->top.end -= 10; break; }
    default: break;
    }
}
static void set(void *with, unsigned reg, uint32_t v)           // a driver that forgets to clear the caches
{
    if ((reg == SLCACTL || reg == L2CACTL) && ((fault == NO_CLEAR_BETWEEN && chip.pass == 1) || (fault == NO_CLEAR_BEFORE && chip.pass == 0))) return;
    vc4_set(with, reg, v);
}

// ---- from the power switch to a picture, as chip.cpp has to do it
static void begin(void)
{
    static const struct v3d_ops forgets = { vc4_get, set, vc4_us, NULL }; uint32_t a = 0, b = 0;
    for (uint32_t i = 0, x = 1; i < VC4_MEMORY; i += 4) x = x * 1664525 + 1013904223, put32(arm + i, x), put32(ram + i, ~x);     // nobody may think that memory is 0
    chip.draws = true, vc4_power(true); if (!v3d_wake(&gpu, &forgets, &a, &b)) wrong("does not know the chip"); if (a != 0x02443356 || b != 0xc1102431) wrong("ident %08x %08x", a, b);
    if (chip.inten) wrong("interrupts are on: core 0 would have to take them"); if (chip.intstat) wrong("old interrupts are not cleared");
    orb3d_start(&orb, arm + BLOCK, BUS | BLOCK), vc4_clean(BLOCK, BLOCK_BYTES);
    for (int s = 0; s < 3; s++) for (int p = 0; p < 3; p++) {
        struct orb3d_list l = bins[s][p] = orb3d_binning(&orb, s, (enum orb3d_program)p); const bool now = s == 2 && p == 2;
        for (int i = 0; i < 48 * 84; i++) if (arm[BLOCK + AT_STATES + i]) wrong("orb3d_binning leaves tile states that are not 0");
        if (!(now && fault == STATES)) vc4_clean(BLOCK + AT_STATES, 48 * 84);
        if (now && fault == BPOS_SET) chip.bpos = 0x1000;
        if (now && fault == BARE_BIN) l.at &= 0x3fffffff, l.end &= 0x3fffffff;
        if (now && fault == SEMAPHORE_BIN) insert((l.end & 0x3fffffff) - 1, &l, 7);
        if (now && fault == NO_FORMAT) { const uint32_t f = find(l.at, l.end, 56, 0); memmove(ram + f, ram + f + 2, (l.end & 0x3fffffff) - f - 2), l.end -= 2; }
        if (!v3d_bin(&gpu, l.at, l.end, rest)) wrong("binning %d %d is not done: %s", s, p, chip.full ? "the pool is too small" : "stuck");
        vc4_look_again(BLOCK + AT_STATES, 48 * 84);            // what the chip has left there. Else a forgotten memset would not be seen: the processor alone finds its own zeros
        const uint32_t pool_at = get32(ram + find(bins[s][p].at, bins[s][p].end, 112, 0) + 1); if (pool_at != (BUS | (BLOCK + (uint32_t)(s * 3 + p) * POOL))) wrong("size %d, program %d has its pool at %08x", s, p, pool_at);
    }
    if (chip.binnings != 9) wrong("%d binnings", chip.binnings);
}
static void same_memory(void)                                  // after the cleans: does the chip see all that the processor has written?
{
    for (uint32_t i = AT_WORDS; i < BLOCK_BYTES; i = i + 1 == AT_SKY ? AT_GUARD2 : i + 1) if (arm[BLOCK + i] != ram[BLOCK + i]) wrong("byte %x of the block was written, and clean[] does not name it", i);
}
static const uint32_t *draw(const struct flow_look *l, int size, bool grey, int page)         // the pixels, as the processor sees them
{
    const uint32_t to = PAGES + (uint32_t)page * PAGE_STEP; struct orb3d_picture p = orb3d_picture(&orb, l, size, grey, BUS | to); uint32_t sum = 0;
    if (p.cleans < 1 || p.cleans > 4) wrong("%d ranges to clean", p.cleans);
    for (int i = 0; i < p.cleans; i++) {
        const uint32_t from = p.clean[i][0], n = p.clean[i][1]; sum += n; if (from < AT_NUMBERS || from + n > AT_GUARD || !n) wrong("clean[%d] is %x, %u bytes", i, from, n);
        if (!(fault == NOT_CLEANED && i == which)) vc4_clean(BLOCK + from, n);
    }
    if (fault == NOT_CLEANED && which >= p.cleans) { printf("there is no clean[%d]\n", which); exit(3); }
    if (sum > 20480) wrong("cleans %u bytes, more than 20 KB", sum);
    if (!fault) same_memory();
    if (fault && page) meddle(&p);
    memset(drawn, 0, sizeof drawn); vc4_picture(chip.plan[0], chip.plan[1]);
    v3d_begin(&gpu, p.sky.at, p.sky.end, p.top.at, p.top.end);
    enum v3d_state s; while ((s = v3d_step(&gpu)) != V3D_DONE && s != V3D_STUCK) chip.now += 100;
    if (s == V3D_STUCK) wrong("a list that is right gets stuck");
    const int w = sizes[size][0], h = sizes[size][1], tiles[2] = { (w / 2 + 63) / 64 * ((h / 2 + 63) / 64), (w + 63) / 64 * ((h + 63) / 64) }; const bool flames = l->power > 0;
    if (!drawn[0].seen || !drawn[1].seen) wrong("not two passes");
    if (!drawn[0].t || drawn[0].to != BLOCK + AT_SKY || drawn[0].wide != w / 2 || drawn[0].high != h / 2) wrong("the sky is %dx%d at %x", drawn[0].wide, drawn[0].high, drawn[0].to);
    if (drawn[1].t || drawn[1].to != to || drawn[1].wide != w || drawn[1].high != h) wrong("the page is %dx%d at %x", drawn[1].wide, drawn[1].high, drawn[1].to);
    for (int i = 0; i < 2; i++) if (!fault && (drawn[i].length != 35 + 9 * (uint32_t)tiles[i] || drawn[i].pool != (BUS | (BLOCK + (uint32_t)(size * 3 + (i ? 1 + flames : 0)) * POOL)))) wrong("pass %d: %u bytes for %d tiles, pool %08x", i + 1, drawn[i].length, tiles[i], drawn[i].pool);
    vc4_look_again(BLOCK + AT_GUARD, 0x1000), vc4_look_again(BLOCK + AT_GUARD2, 0x1000), vc4_look_again(to, (uint32_t)(w * h * 4));
    if (orb3d_guards(&orb)) wrong("guards: %u words have changed", orb3d_guards(&orb));
    return (const uint32_t *)(arm + to);
}

// ---- the picture as it is defined
struct look { const char *what; struct flow_look l; bool talks, grey; double most; };      // most: how far apart on average. The design allows 0.6; these are what was measured on 30 December 2026 and a tenth more
static const struct look looks[] = {
    { "silent", { .time = 0 }, 0, 0, .16 }, { "flames + voice", { .time = 1234.5f, .power = .8f, .level = .5f, .voice = .6f, .shorter = .2f }, 1, 0, .29 }, { "silent, 1234.5 s", { .time = 1234.5f, .shorter = .2f }, 0, 0, .17 },
    { "voice", { .time = 3.7f, .level = .5f, .bass = .3f, .voice = .8f, .shorter = .2f }, 1, 0, .24 }, { "flames begin", { .time = 61, .power = .3f, .shorter = .2f }, 0, 0, .2 }, { "silent, 3.7 s", { .time = 3.7f }, 0, 0, .165 },
    { "grey", { .time = 61, .shorter = .2f }, 0, 1, .56 }, { "loud", { .time = 61, .level = .9f, .bass = 1, .voice = 1, .peak = 1, .shorter = .2f }, 1, 0, .225 }, { "grey + flames", { .time = 61, .power = 1, .shorter = .2f }, 0, 1, .54 },
    { "silent, 2513 s", { .time = 2513.2f, .shorter = .2f }, 0, 0, .16 }, { "smaller + flames", { .time = 17.3f, .power = .9f, .level = .4f, .voice = .5f, .smaller = .18f, .shorter = .2f }, 1, 0, .27 }, { "loud, long bars", { .time = 900.1f, .level = 1, .bass = .8f, .voice = .9f, .peak = .3f }, 1, 0, .26 },
    { "flames", { .time = 3.7f, .power = 1, .shorter = .2f }, 0, 0, .22 }, { "smaller", { .time = 400, .voice = .3f, .level = .2f, .smaller = .2f, .shorter = .5f }, 1, 0, .19 }, { "grey + voice", { .time = 2000, .voice = .9f, .level = .6f, .shorter = .2f }, 1, 1, .6 },
    { "a trace of flames", { .time = 61, .power = .002f }, 0, 0, .3 },
};
enum { LOOKS = sizeof looks / sizeof *looks, GROUPS = 5 };
static struct flow_look look(const struct look *k)
{
    static unsigned char none[256], talks[256]; struct flow_look l = k->l; l.spectrum = k->talks ? talks : none;
    for (int i = 0; i < 256; i++) talks[i] = (unsigned char)(255 * fabsf(sinf((float)(i * i) / 900)) * (1 - (float)i / 300)); return l;
}
static uint32_t exactly(const struct flow_look *l, bool grey, int w, int h, float x, float y)
{
    float c[3]; flow_exact_at(l, w, h, x + .5f, y + .5f, c); const uint32_t p = to8(c[0]) << 16 | to8(c[1]) << 8 | to8(c[2]); return grey ? (((p >> 16 & 255) * 54 + (p >> 8 & 255) * 104 + (p & 255) * 18) >> 8) * 0x10101 : p;      // the grey of claw.cpp
}
static int apart(uint32_t a, uint32_t b) { int m = 0; for (int i = 0; i < 24; i += 8) { const int d = abs((int)(a >> i & 255) - (int)(b >> i & 255)); if (d > m) m = d; } return m; }
static void compare(const struct look *k, const struct flow_look *l, const uint32_t *px, int w, int h, const char *who, double limit, int lost, bool chip_drew)
{
    double sum = 0; int most = 0, moved = 0, nowhere = 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint32_t g = px[y * w + x], e = exactly(l, k->grey, w, h, (float)x, (float)y); if (chip_drew && g >> 24 != 255) wrong("%s: pixel %d %d is %08x, its alpha is not 255", k->what, x, y, g);
        const int d = apart(e, g); if (d > most) most = d; for (int b = 0; b < 24; b += 8) sum += abs((int)(e >> b & 255) - (int)(g >> b & 255));
        if (d <= 12) continue;
        bool ok = false; for (int i = 0; i < 25 && !ok; i++) ok = apart(exactly(l, k->grey, w, h, (float)x + .1f * (float)(i % 5 - 2), (float)y + .1f * (float)(i / 5 - 2)), g) <= 12;       // the hard end of a bar
        if (ok) moved++; else nowhere++;
    }
    const double mean = sum / (3.0 * w * h); printf("%s%s %dx%d, %s: %.3f of 255 apart, most %d, %d moved, %d nowhere", who, rough ? " with 12 bits," : "", w, h, k->what, mean, most, moved, nowhere);
    if (batches[1]) printf(", %.0f + %.0f words for 16 pixels", (double)ran[0] / (double)batches[0], (double)ran[1] / (double)batches[1]);
    printf("\n"); const bool quiet = chip_drew && !k->talks && l->power == 0;
    if (mean > limit || nowhere > lost || (quiet && moved)) wrong("%s, %dx%d: %.3f of 255 apart, %d pixels nowhere, %d moved", k->what, w, h, mean, nowhere, moved);
}
static void pictures(int size, int group)                      // several one after the other: numbers, sizes of the bars and programs change, the lists of the tiles stay
{
    rough = group >= GROUPS, group %= GROUPS; begin(); int page = 0;
    for (int i = group; i < LOOKS; i += GROUPS) { const struct flow_look l = look(&looks[i]); memset(ran, 0, sizeof ran), memset(batches, 0, sizeof batches); compare(&looks[i], &l, draw(&l, size, looks[i].grey, page), sizes[size][0], sizes[size][1], "chip", looks[i].most, 2, true); page = (page + 1) % 3; }
}
static void sizes_change(int a, int b)                         // the size changes from picture to picture, as after a late one, and the power was cut in between
{
    (void)a, (void)b; begin(); const int order[6] = { 0, 2, 1, 2, 0, 1 };
    for (int i = 0; i < 6; i++) {
        if (i == 3) { uint32_t x, y; vc4_power(false), chip.now += 10000, vc4_power(true); need(v3d_wake(&gpu, &ops, &x, &y), "the chip does not come back"); begin(); }
        const struct look *k = &looks[i % 2 ? 1 : 3]; const struct flow_look l = look(k); memset(ran, 0, sizeof ran), memset(batches, 0, sizeof batches); compare(k, &l, draw(&l, order[i], k->grey, i % 3), sizes[order[i]][0], sizes[order[i]][1], "chip, another size", k->most, 2, true);
    }
}
static void cores(int size, int b)                             // is orb-exact.h what claw-pi draws on its cores today?
{
    (void)b; const int w = sizes[size][0], h = sizes[size][1]; const size_t n = flow_size(w, h); void *m = aligned_alloc(64, (n + 63) & ~(size_t)63); uint32_t *px = calloc((size_t)(w * h), 4);
    struct flow *f = flow_start(m, w, h); flow_dither(f, 0), flow_quality(f, 1);
    for (int i = 0; i < LOOKS; i++) { if (looks[i].grey) continue; const struct flow_look l = look(&looks[i]); flow_one(f, &l, px, (size_t)w * 4); compare(&looks[i], &l, px, w, h, "cores", .3, 2, false); }
    free(px), free(m);
}
static void layout(int a, int b)                               // constants, T-format, and what orb3d.h says of itself
{
    (void)a, (void)b; need((int)ORB3D_BLOCK == (int)BLOCK_BYTES && (int)ORB3D_PAGE == (int)PAGE && ORB3D_SIZES == 3 && ORB3D_PROGRAMS == 3, "the sizes in orb3d.h are not those of the design");
    for (int s = 0; s < 3; s++) {
        need(orb3d_sizes[s].w == sizes[s][0] && orb3d_sizes[s].h == sizes[s][1], "orb3d_sizes");
        const int w = sizes[s][0] / 2, h = sizes[s][1] / 2; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (orb3d_t(x, y, w) != t_offset(x, y, w)) wrong("T-format: pixel %d %d of %d is at %u and not at %u", x, y, w, orb3d_t(x, y, w), t_offset(x, y, w));
    }
    need(t_offset(0, 0, 384) == 0 && t_offset(16, 0, 384) == 3072 && t_offset(0, 16, 384) == 1024 && t_offset(16, 16, 384) == 2048 && t_offset(32, 0, 384) == 4096 && t_offset(383, 32, 384) == 12 * 4096 + 1024 + 3 * 64 + 12, "figure 14 of the guide");
    begin(); for (int i = 0; i < 1024; i++) for (int k = 0; k < 2; k++) if (get32(ram + BLOCK + (k ? AT_GUARD2 : AT_GUARD) + 4 * i) != 0x5afe5afe) wrong("a guard is %08x", get32(ram + BLOCK + AT_GUARD + 4 * i));
    if (orb3d_guards(&orb)) wrong("new guards are not whole"); arm[BLOCK + AT_GUARD2 + 4095] ^= 1; if (orb3d_guards(&orb) != 1) wrong("does not see a broken guard");
    { const struct flow_look l = look(&looks[1]); if (exactly(&l, false, 480, 270, 77, 99) != flow_exact_colour(&l, 480, 270, 77, 99)) wrong("orb-exact.h does not agree with itself"); }
    { const uint32_t other = 0xb00000; const struct { uint64_t at; bool well; } t[] = { { 0x123000, true }, { 0xff57000, true }, { 0xff58000, false }, { 0xffff000, false }, { 0x10000000, true }, { 0x1ff57000, true }, { 0x1ff58000, false } };      // 0x10000000 - 0xa9000 = 0xff57000
      for (int i = 0; i < 7; i++) { const uint64_t a = t[i].at + orb3d_away(t[i].at, other); if ((a == t[i].at) != t[i].well || (!t[i].well && a != t[i].at + other) || a >> 28 != (a + BLOCK_BYTES - 1) >> 28) wrong("a block for %llx goes to %llx", (unsigned long long)t[i].at, (unsigned long long)a); } }
    printf("the block, T-format and the guards are as in the design\n");
}
static void faults(int f, int k)
{
    const struct look *calm = &looks[2], *wild = &looks[1]; struct flow_look l = look(calm); const enum fault later = (enum fault)f; which = k;
    if (later == BPOS_SET || later == STATES || later == BARE_BIN || later == SEMAPHORE_BIN || later == NO_FORMAT) { fault = later; begin(); return; }
    begin(); const uint32_t *px = draw(&l, 2, false, 0); compare(calm, &l, px, 480, 270, "before", calm->most, 2, true); if (later == BIT_TOP) wild = &looks[7]; l = look(wild);
    if (later <= BIT_FLAMES) memset(seen, 0, sizeof seen), draw(&l, 2, false, 0);           // which words does this picture execute?
    fault = later;
    if (fault == WHILE_RUNNING) { const struct orb3d_picture p = orb3d_picture(&orb, &l, 2, false, BUS | PAGES); for (int i = 0; i < p.cleans; i++) vc4_clean(BLOCK + p.clean[i][0], p.clean[i][1]); vc4_picture(chip.plan[0], chip.plan[1]); v3d_begin(&gpu, p.sky.at, p.sky.end, p.top.at, p.top.end); vc4_set(NULL, CT1CA, p.top.at); return; }
    if (fault == GUARD) {
        const uint32_t at = BLOCK + (k ? AT_GUARD2 : AT_GUARD + 4092); ram[at] ^= 1; if (orb3d_guards(&orb)) { printf("sees it without looking into the memory of the chip?\n"); exit(9); }
        vc4_look_again(BLOCK + AT_GUARD, 4096), vc4_look_again(BLOCK + AT_GUARD2, 4096); if (orb3d_guards(&orb) != 1) { printf("does not see it\n"); exit(9); } wrong("guards: 1 word has changed");
    }
    compare(wild, &l, draw(&l, 2, false, 1), 480, 270, "after", wild->most, 2, true);
}

// ---- the state machine: the chip does not draw here, it only takes its time
static const struct vc4_plan SKY_WELL = { WELL, 3000, 0 }, TOP_WELL = { WELL, 6000, 0 };
static const uint32_t S = BUS | 0x200000, T = BUS | 0x200800; static uint32_t took; static enum v3d_state ended; // two lists of 215 and 791 bytes
static void wake(void) { uint32_t a, b; vc4_power(true); need(v3d_wake(&gpu, &ops, &a, &b), "does not know the chip"); need(chip.l2 && !chip.bpos && !chip.bpoa && !chip.vpmbase && !chip.inten && !chip.intstat, "a register is not as it has to be after waking up"); }
static enum v3d_state go(struct vc4_plan sky, struct vc4_plan top, int every)      // us from the first write to the end
{
    vc4_picture(sky, top); const uint64_t from = chip.now; v3d_begin(&gpu, S, S + 215, T, T + 791); need(chip.now - from < 20, "v3d_begin waits");
    enum v3d_state s = V3D_SKY, before = V3D_SKY;
    for (;;) {
        const uint64_t t = chip.now; s = v3d_step(&gpu); if (chip.now - t > 40) wrong("v3d_step looks at %d registers: it waits", (int)(chip.now - t));
        if (s == V3D_IDLE || s < before) wrong("goes from state %d to %d", before, s); if (s == V3D_TOP && chip.pass != 2) wrong("says TOP before it runs");
        if (s == V3D_DONE || s == V3D_STUCK) break; before = s; if (chip.now - from > 40000 + 100 + 2 * (uint64_t)every) wrong("still waits after %d us", (int)(chip.now - from)); chip.now += (uint64_t)every;
    }
    took = (uint32_t)(chip.now - from), ended = s; return s;
}
static void stuck(enum v3d_state in, bool late, bool error, uint32_t ca)
{
    const struct v3d_fault *f = &gpu.fault; chip.frozen = true;
    if (f->in != in) wrong("the fault says state %d and not %d", f->in, in); if (f->late != late || f->error != error) wrong("the fault says late %d, error %d", f->late, f->error);
    if (ca && f->ca != ca) wrong("the fault says list at %08x and not %08x", f->ca, ca); if (error != !!(f->cs & ERROR)) wrong("the fault says cs %08x", f->cs);
    if ((f->pcs & 0xf) != (error ? 0u : in == V3D_IDLE ? 3u : 12u) || f->errstat != 0xd5 || f->dbge != 0xd0 || f->fdbgb != 0xd2 || f->fdbgr != 0xd3 || f->fdbgs != 0xd4 || f->bpca != chip.bpca) wrong("the fault has not kept the registers");
    need(v3d_step(&gpu) == V3D_STUCK && v3d_step(&gpu) == V3D_STUCK, "is not stuck any more"); const unsigned w = chip.writes; chip.stops = true; v3d_stop(&gpu), chip.stops = false;
    if (chip.writes == w || (chip.ct[0].cs | chip.ct[1].cs) & RUNS) wrong("v3d_stop leaves a list running"); need(v3d_step(&gpu) != V3D_SKY && v3d_step(&gpu) != V3D_TOP, "goes on after v3d_stop");
}
static bool near(uint32_t is, uint32_t want, uint32_t off) { return is >= want && is <= want + off; }
static void machine(int n, int b)
{
    (void)b; uint32_t x = 0, y = 0; const struct vc4_plan half = { WELL, 20000, 0 }; chip.draws = false; wake();
    switch (n) {
    case 0: for (int i = 0; i < 20; i++) { need(go(SKY_WELL, TOP_WELL, 100) == V3D_DONE, "right, and not done"); if (!near(gpu.sky_us, 3000, 150) || !near(gpu.top_us, 6000, 150)) wrong("says %u and %u us", gpu.sky_us, gpu.top_us); chip.now += 5000; } break;
    case 1: need(go((struct vc4_plan){ HANGS, 1, 0 }, TOP_WELL, 100) == V3D_STUCK, "never answers"); need(near(gpu.fault.us, 40000, 200), "not 40 ms"); need(!gpu.fault.moves, "says that a list moves that stands still"); need(chip.pass == 1, "a second list"); stuck(V3D_SKY, true, false, S + 107); break;
    case 2: need(go((struct vc4_plan){ FAILS, 1000, 0 }, TOP_WELL, 100) == V3D_STUCK, "error"); need(near(gpu.fault.us, 1000, 200), "sees the error late"); stuck(V3D_SKY, false, true, S + 71); break;
    case 3: need(go(SKY_WELL, (struct vc4_plan){ FAILS, 1000, 0 }, 100) == V3D_STUCK, "error"); need(near(gpu.fault.us, 4000, 300), "sees the error late"); stuck(V3D_TOP, false, true, T + 263); break;
    case 4: need(go(half, (struct vc4_plan){ WELL, 19800, 0 }, 10) == V3D_DONE, "39.9 ms is not late"); break;
    case 5: need(go(half, (struct vc4_plan){ WELL, 20100, 0 }, 10) == V3D_STUCK, "40.1 ms is late"); need(gpu.fault.moves, "says that a list hangs that is only slow"); stuck(V3D_TOP, true, false, 0); break;
    case 6: need(go(SKY_WELL, (struct vc4_plan){ HANGS, 1, 0 }, 100) == V3D_STUCK, "pass 2 never ends"); need(near(gpu.fault.us, 40000, 200), "not 40 ms"); need(near(gpu.sky_us, 3000, 150), "sky_us"); need(!gpu.fault.moves, "moves"); stuck(V3D_TOP, true, false, T + 395); break;
    case 7: for (int i = 0; i < 600; i++) { const uint8_t from = chip.rfc; need(go((struct vc4_plan){ WELL, 40, 0 }, (struct vc4_plan){ WELL, 60, 0 }, 10) == V3D_DONE, "the counter goes over 255"); need((uint8_t)(chip.rfc - from) == 2, "two lists"); } break;
    case 8: need(go((struct vc4_plan){ WAITS_FOR_NUDGE, 2000, 0 }, TOP_WELL, 100) == V3D_DONE, "clearing the caches once more would have helped"); need(near(took, 28000, 600), "not after 20 ms"); need(go(SKY_WELL, TOP_WELL, 100) == V3D_DONE, "the next one"); break;
    case 9: need(go(SKY_WELL, (struct vc4_plan){ WAITS_FOR_NUDGE, 2000, 0 }, 100) == V3D_DONE, "clearing the caches once more would have helped, in pass 2"); break;
    case 10:                                                   // the power does not come back: rubbish instead of the name, and nothing may be written
        need(go((struct vc4_plan){ HANGS, 1, 0 }, TOP_WELL, 100) == V3D_STUCK, "hangs"); vc4_power(true), chip.ident0 = 0xdeadbeef; need(!v3d_wake(&gpu, &ops, &x, &y) && !chip.writes && x == 0xdeadbeef, "takes a chip without a name");
        chip.frozen = true; need(!v3d_bin(&gpu, S, S + 100, rest), "bins without a chip"); v3d_begin(&gpu, S, S + 215, T, T + 791); need(v3d_step(&gpu) != V3D_DONE, "done without a chip"); break;
    case 11: for (int i = 0; i < 3; i++) { need(go((struct vc4_plan){ i == 1 ? FAILS : HANGS, 500, 0 }, TOP_WELL, 100) == V3D_STUCK, "stuck"); stuck(V3D_SKY, i != 1, i == 1, 0); vc4_power(false), chip.now += 10000, wake(); } need(go(SKY_WELL, TOP_WELL, 100) == V3D_DONE, "and then it is right again"); break;
    case 12: { static const uint32_t names[] = { 0, 0xffffffff, 0x03443356, 0x04443356, 0x02443357 }; for (int i = 0; i < 5; i++) { vc4_power(true), chip.ident0 = names[i]; if (v3d_wake(&gpu, &ops, &x, &y) || chip.writes) wrong("takes %08x for a V3D 2", names[i]); } break; }
    case 13: for (int i = 0; i < 5; i++) { need(go((struct vc4_plan){ WELL, 3000, 700 }, (struct vc4_plan){ WELL, 6000, 900 }, 50) == V3D_DONE, "counted while it still runs"); } break;         // CT1CA written too early ends in vc4_set
    case 14: need(go((struct vc4_plan){ WELL, 3000, 1 << 30 }, TOP_WELL, 100) == V3D_STUCK, "counted, and never stops"); need(chip.pass == 1, "a second list on top of the first"); need(near(gpu.fault.us, 40000, 200), "not 40 ms"); stuck(V3D_SKY, true, false, 0); break;
    case 15: need(go((struct vc4_plan){ CRAWLS, 1, 0 }, TOP_WELL, 100) == V3D_STUCK, "goes on for ever"); need(gpu.fault.moves, "says that a list hangs that moves"); stuck(V3D_SKY, true, false, 0); break;
    case 16: {                                                 // the binner: well, and never
        const uint64_t t = chip.now; rested = 0; need(v3d_bin(&gpu, S, S + 80, rest), "binning"); need(chip.now - t < 300 + 200 && rested, "does not call rest()"); need(v3d_bin(&gpu, S, S + 80, NULL), "without rest()"); chip.bin.linger = 100; need(v3d_bin(&gpu, S, S + 80, rest) && v3d_bin(&gpu, S, S + 80, rest), "one binning right after another");
        chip.bin = (struct vc4_plan){ HANGS, 1, 0 }; const uint64_t u = chip.now; need(!v3d_bin(&gpu, S, S + 80, rest), "a binner that hangs"); if (chip.now - u > 5000 + 50 + 100) wrong("v3d_bin waits for %d us", (int)(chip.now - u)); took = (uint32_t)(chip.now - u), ended = V3D_STUCK; stuck(V3D_IDLE, true, false, S + 40); break;
    }
    case 17: chip.bin = (struct vc4_plan){ FAILS, 100, 0 }; need(!v3d_bin(&gpu, S, S + 80, rest), "a binner with an error"); stuck(V3D_IDLE, false, true, S + 26); break;
    case 18:                                                   // core 0 takes the chip while no picture is drawn, uses it, and gives it back. (Who asks whom is in chip.cpp, not here)
        need(go(SKY_WELL, TOP_WELL, 100) == V3D_DONE, "a picture"); chip.frozen = true; need(v3d_step(&gpu) == V3D_DONE || v3d_step(&gpu) == V3D_IDLE, "not at rest"); chip.stops = true; v3d_stop(&gpu); chip.frozen = chip.stops = false;
        { struct v3d_run zero; vc4_power(false), chip.now += 10000, vc4_power(true); need(v3d_wake(&zero, &ops, &x, &y) && v3d_bin(&zero, S, S + 80, rest), "the other core"); gpu = zero; } need(go(SKY_WELL, TOP_WELL, 100) == V3D_DONE, "afterwards"); break;
    case 19: need(go((struct vc4_plan){ WELL, 1, 0 }, (struct vc4_plan){ WELL, 1, 0 }, 100) == V3D_DONE, "done before anybody looks"); break;
    case 20: { vc4_picture(SKY_WELL, TOP_WELL); v3d_begin(&gpu, S, S + 215, T, T + 791); chip.now += 100000; enum v3d_state s; int i = 0; while ((s = v3d_step(&gpu)) != V3D_DONE && s != V3D_STUCK) { chip.now += 100; need(++i < 402, "goes on for ever"); } need(s == V3D_DONE, "both lists end well, and it is stuck because nobody has looked"); need(near(gpu.top_us, 6000, 150), "top_us"); break; }
    case 21: for (int i = 0; i < 5; i++) { need(go((struct vc4_plan){ WELL, 3000, -900 }, (struct vc4_plan){ WELL, 6000, -900 }, 50) == V3D_DONE, "stopped before it is counted"); need(took >= 9000 && gpu.sky_us >= 3000, "done before the last tile is in memory"); } break;
    case 22: for (int k = 0; k < 3; k++) {                     // looks at once, then nobody for 100 ms, then as always. The second list gets its time, but no more
        const enum vc4_fate fate[3] = { WELL, HANGS, FAILS }; vc4_picture(SKY_WELL, (struct vc4_plan){ fate[k], 6000, 0 }); v3d_begin(&gpu, S, S + 215, T, T + 791); need(v3d_step(&gpu) == V3D_SKY, "the sky"); chip.now += 100000; need(v3d_step(&gpu) == V3D_TOP, "a sky that is done"); const uint64_t from = chip.now;
        enum v3d_state s; do chip.now += 100, s = v3d_step(&gpu); while (s == V3D_TOP && chip.now - from < 41000); need(s == (k ? V3D_STUCK : V3D_DONE), "ends otherwise"); need(near((uint32_t)(chip.now - from), k == 1 ? 39800 : 6000, 400), "not in its time"); if (k) stuck(V3D_TOP, k == 1, k == 2, 0), vc4_power(false), chip.now += 10000, wake();
    } break;
    }
    if (took) printf("the last one %s after %u us, ", ended == V3D_DONE ? "done" : "stuck", took);
    printf("as it has to be\n");
}
static const char *const cases[] = { "right, 20 times", "never answers", "error in the sky", "error in the second pass", "39.9 ms", "40.1 ms", "second pass never ends", "the counter goes from 255 to 0", "the nudge helps", "the nudge helps in the second pass", "the power does not come back",
    "stuck three times", "another chip", "counted while CTRUN is still 1", "counted, and CTRUN stays 1", "moves for ever", "the binner hangs", "error of the binner", "the other core takes it", "very fast", "nobody looks for long", "CTRUN is 0 before the last tile is in memory", "nobody looks for long, and then the second list is right, hangs, fails" };

// ---- all of it, each part in a process of its own, as many at a time as there are cores
struct job { void (*f)(int, int); int a, b; const char *name, *says; FILE *out; pid_t pid; int code; };       // says: has to end with BAD and one of these words (between |). NULL: has to be right
static struct job jobs[400]; static int many;
static void job(void (*f)(int, int), int a, int b, const char *name, const char *says) { jobs[many++] = (struct job){ f, a, b, name, says, NULL, 0, 0 }; }
static bool one_of(const char *text, const char *words) { char w[200]; snprintf(w, sizeof w, "%s", words); const char *bad = strstr(text, "BAD: "); for (char *p = strtok(w, "|"); bad && p; p = strtok(NULL, "|")) if (strstr(bad, p)) return true; return false; }
int main(int n, char **a)
{
    static const char picture[] = "apart|alpha"; const char *only = n > 1 ? a[1] : "";
    job(layout, 0, 0, "layout", NULL);
    for (int s = 0; s < 3; s++) { for (int g = 0; g < 2 * GROUPS; g++) job(pictures, s, g, "pictures", NULL); job(cores, s, 0, "cores", NULL); }
    job(sizes_change, 0, 0, "pictures", NULL);
    for (int i = 0; i < (int)(sizeof cases / sizeof *cases); i++) job(machine, i, 0, cases[i], NULL);
    #define FAULT(f, k, name, says) job(faults, f, k, name, says)
    for (int k = 0; k < 6; k++) FAULT(BIT_SKY, k, "a wrong bit in SKY", "apart|alpha|instruction"), FAULT(BIT_TOP, k, "a wrong bit in TOP", "apart|alpha|instruction"), FAULT(BIT_FLAMES, k, "a wrong bit in FLAMES", "apart|alpha|instruction");
    FAULT(NO_ADDRESS, 0, "an address word missing", "a number: an address without 0xC"); FAULT(OTHER_SIZE, 0, "P1: narrower", picture); FAULT(OTHER_SIZE, 1, "P1: larger", "apart|a texture"); FAULT(LUMINANCE, 0, "LUMINANCE, not ALPHA", picture);
    FAULT(SMALL_TONGUES, 0, "tongues in 2 KB", picture); FAULT(ROWS, 0, "rows of T-format swapped", picture); FAULT(TILE_TWICE, 0, "a tile twice", "is there twice|painted twice"); FAULT(NO_CLEAR_BETWEEN, 0, "no clear between the passes", "old sky"); FAULT(NO_CLEAR_BEFORE, 0, "no clear before the picture", "caches");
    FAULT(BPOS_SET, 0, "BPOS not 0", "BPOS"); FAULT(ODD_PAGE, 0, "a page 476 wide", "multiple of 16"); for (int k = 0; k < 4; k++) FAULT(NOT_CLEANED, k, "a range not cleaned", "apart|alpha|P1|the page is");
    FAULT(GUARD, 0, "a guard, only in the chip's memory", "guards"); FAULT(GUARD, 1, "the other guard", "guards"); FAULT(SEMAPHORE_RENDER, 0, "a semaphore in the render list", "semaphore"); FAULT(SEMAPHORE_BIN, 0, "a semaphore in the binner list", "semaphore");
    FAULT(BARE_BIN, 0, "no 0xC: binner list", "without 0xC"); FAULT(BARE_PAGE, 0, "no 0xC: page", "without 0xC"); FAULT(BARE_TEXTURE, 0, "no 0xC: texture", "a texture: an address without 0xC"); FAULT(BARE_WORDS, 0, "no 0xC: words", "the words: an address without 0xC");
    FAULT(TWO_THREADS, 0, "the thread bit 0", "two threads"); FAULT(STATES, 0, "tile states not 0", "states are not 0"); FAULT(WHILE_RUNNING, 0, "CT1CA while CTRUN is 1", "CTRUN is 1"); FAULT(ONE_CORNER, 0, "a corner one pixel off", "not painted|painted twice"); FAULT(NO_FORMAT, 0, "no record 56", "no 56");
    FAULT(NO_LAST, 0, "no last tile", "no last tile"); FAULT(OTHER_POOL, 0, "the tiles of another program", picture); FAULT(SIXTEEN_BITS, 0, "16 bits a pixel", "record 113"); FAULT(NO_NOTHING, 0, "no record 28", "old things");
    // argument: only the parts with this in their name
    int kept = 0; for (int i = 0; i < many; i++) if (strstr(jobs[i].name, only)) jobs[kept++] = jobs[i];
    many = kept; const long cores_here = sysconf(_SC_NPROCESSORS_ONLN); int next = 0, running = 0, failed = 0, unseen[BIT_FLAMES + 1] = { 0 }; fflush(stdout);
    while (next < many || running) {
        if (next < many && running < (cores_here > 0 ? cores_here : 1)) {
            struct job *j = &jobs[next++]; if (!(j->out = tmpfile())) return perror("tmpfile"), 2;
            if (!(j->pid = fork())) { alarm(170); dup2(fileno(j->out), 1), dup2(fileno(j->out), 2), j->f(j->a, j->b); fflush(stdout); _exit(0); }
            if (j->pid < 0) return perror("fork"), 2;
            running++; continue;
        }
        int code; const pid_t p = wait(&code); running--; for (int i = 0; i < many; i++) if (jobs[i].pid == p) jobs[i].code = code;
    }
    for (int i = 0; i < many; i++) {                           // in order
        struct job *j = &jobs[i]; static char text[1 << 16]; rewind(j->out); text[fread(text, 1, sizeof text - 1, j->out)] = 0; fclose(j->out);
        const bool ended = WIFEXITED(j->code), good = !j->says ? ended && !WEXITSTATUS(j->code) : ended && ((WEXITSTATUS(j->code) == 1 && one_of(text, j->says)) || WEXITSTATUS(j->code) == 3); failed += !good;
        if (j->says && j->f == faults && j->a <= BIT_FLAMES && ended && !WEXITSTATUS(j->code)) {       // not every bit can be seen. One of six may be so, but no more
            const char *w = strstr(text, "word "); if (++unseen[j->a] < 2) { failed--; printf("note  not noticed, the picture is within the limits: %s: %s", j->name, w ? w : text); continue; }
        }
        if (j->says && good) { char *b = strstr(text, "BAD: "), *w = strstr(text, "word "); printf("ok    noticed: %s: %.*s%s", j->name, w && w < b ? (int)strcspn(w, ":") + 2 : 0, w ? w : "", b ? b + 5 : text); }
        else if (good) for (char *l = strtok(text, "\n"); l; l = strtok(NULL, "\n")) printf("ok    %s%s%s\n", j->f == machine ? j->name : "", j->f == machine ? ": " : "", l);
        else { printf("FAILED %s %d %d%s%s:\n%s", j->name, j->a, j->b, j->says ? ", which has to end with BAD and one of: " : "", j->says ? j->says : "", text); if (!ended) printf("ended by signal %d%s\n", WTERMSIG(j->code), WTERMSIG(j->code) == SIGALRM ? ": no end after 170 s" : ""); else printf("exit code %d\n", WEXITSTATUS(j->code)); }
    }
    printf("%d parts, %d failed\n", many, failed); return failed || !many;
}
