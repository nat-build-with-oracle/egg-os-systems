// The Flow orb, drawn by the processor. Two shaders of Soul Brews Studio say how it looks (their licences: LICENCES.md):
// flowengine-wgpu/src/shader.wgsl, and the-oracle-voice/Flow/FlowCore.metal as FlowStack.swift uses it. test/flow-exact.h has them as
// plain C, one pixel at a time, and test/flow.c compares the two pictures.
//
// Here the same picture is made of whole numbers and tables. What costs most are the curves of the sky. They are calculated only for
// each cell-th pixel, as angles of waves; and angles, not colours, get a straight line in between, so the brush strokes keep their sharp
// edges. Around the centre of the swirl, where the angles turn too fast for that, the points come closer and closer. All the rest is done
// for each pixel. There are no vector instructions, on purpose: most of the work is looking things up, which they cannot do, and QEMU
// keeps vector registers in memory, where a chain of them runs ten times slower than one of normal registers. The compiler must not
// make any either. The one exception is the last step, which looks nothing up: see dots_quick().
#include "flow.h"
#include "loops.h"
#ifdef __ARM_NEON
#include "loops-a53.h"
#endif
#include <math.h>
#pragma GCC diagnostic ignored "-Wunknown-pragmas"             // clang does not know the next one, and not "unroll"
#pragma GCC optimize("no-tree-vectorize", "no-tree-slp-vectorize")

#define TAU 6.283185307179586476925287
#if defined __clang__ || defined __SANITIZE_ADDRESS__          // only the tests: in one piece it takes clang 40 s and 670 MB, so 2 s
#define TIGHT static inline
#include <sanitizer/asan_interface.h>
enum { GAP = 64 };                                             // bytes after each table that nobody may touch
#else
#define TIGHT static inline __attribute__((always_inline))
#define ASAN_POISON_MEMORY_REGION(from, bytes) ((void)(from), (void)(bytes))
enum { GAP = 0 };
#endif
#define EACH_PIXEL(k) _Pragma("GCC unroll 8") for (int k = 0; k < 8; k++)          // of a block. A jump costs QEMU more than the work

// Three colours in one register, 21 bits for each, so that one addition or multiplication works on all of them. A carry must not
// reach the neighbour: that is why the comments say how large things can get.
typedef uint64_t rgb;
#define RGB(r, g, b) ((rgb)(r) << 42 | (rgb)(g) << 21 | (rgb)(b))
#define ALL(x) RGB(x, x, x)
#define PART(x, bits) ((x) >> (bits) & ALL((1 << (21 - (bits))) - 1))           // x >> bits

enum {
    BAND = 8,                                                  // rows of a piece
    KNOT = 8,                                                  // pixels from knot to knot, where things are known that a line can join
    ANGLES = 4096, FINE = 8192,                                // so many directions the rim and the flames have; the bars have more
    SECTORS = 256, LOUD = 2048, SKIES = 512, LIGHTS = 8192, BELL = 1024, SHADES = 4096, STEPS = 1024,                 // sizes of tables. The sky has
                                                               // a small one: with the others that each pixel needs, it has to stay in 32 KB
    FULL = 4080,                                               // the brightest: 255 in steps of 1/16
    DOTS = 256,
    CLOSE = 10,                                                // nearer than this to the centre of the swirl, in points: no straight lines
};
enum { CORE, SPOT, BLOOM, RAYS, GLOWS };                       // what shines from the centre
enum { PORTHOLE, VOICEBOX, BETWEEN };                          // box 0, box 1, and the way from one to the other

static const double gold[3] = { 1.0, 0.82, 0.26 }, cyan[3] = { 0.32, 0.72, 1.0 };
static const double deep[3] = { 0.02, 0.05, 0.15 }, ultra[3] = { 0.08, 0.28, 0.68 };
static const double RIM = 0.40, bell_end = 3.3;                // lengths are parts of the smaller side of the screen

struct polar { uint32_t angle, r; };                           // angle: 2^32 is all around. r: in steps of 1/units pixel
struct point { uint16_t stroke, brush, rays, apart; };         // the sky at a point: angles of its waves. apart: see grid_row()
struct spot { int32_t x, y; };                                 // where that point has gone in the swirl, 65536 = 1
struct knot { rgb light, rays; int32_t shade; };
struct part { uint16_t of, from; uint32_t part; };             // x * part >> 16 makes 0..1023 of x, 0 to "of"
struct ray { rgb tint[2]; int32_t tip; uint32_t length, part, shine; };         // the bars at an angle; tint: outside of the rim, inside

struct hand {                                                  // the workplace of one core
    uint32_t busy;
    struct point *row, *near;
    struct spot *at;
    struct knot *knot;
    rgb *ink;
    uint32_t *rows;
};

struct flow {
    int width, height, side, groups, cell, shift, units;
    void (*over)(void *context, uint32_t *rows, size_t pitch_bytes, int width, int y0, int y1);
    void *context;
    uint32_t *to;
    size_t pitch;
    const unsigned char *spectrum;

    // made once
    struct polar *polar;                                       // the upper half of the picture, one place for each knot
    uint32_t (*root)[2];
    int16_t *sine;
    uint16_t *tone, *glow, *bell, *ease, *stroke, *brush, (*slot)[2], (*bins)[2];
    rgb *tint, *lick, (*parts)[3], *dots;
    // made when the size of the porthole or the form of the bars changes
    double scale, sharp;
    uint16_t (*shade)[3], *wide[GLOWS], *high[GLOWS];
    struct part *edge;
    // made for each frame
    struct part *flame;
    struct ray *ray;
    rgb *sky, *rim;
    int32_t *reach, *far;
    struct point *grid;                                        // of each cell-th pixel of each cell-th row
    rgb *dim;                                                  // and its colour outside of the porthole

    int kind, line, shade_shift;                               // line: points in a row of the grid, and some more
    int64_t unit;                                              // half a pixel in the swirl, 65536 * 65536 = 1
    int32_t push, bend[2], turn[2];
    uint32_t speed[3], aim_x[3], aim_y[3], brush_x, brush_y, brush_at, stroke_at;
    float sky_end;                                             // pixels: from here on the sky is only a dim backdrop, or nothing
    rgb light[GLOWS], warm, shock;
    int32_t radius, shine_from, shine_to, disc_from, disc_end, rim_at, rim_far, tip_far, shock_at, shock_far, flame_end;
    int32_t tip_side;
    uint32_t longest, gate, rim_bell, tip_bell, shock_bell, aura, aura_end;
    rgb bar_in, bar_out;
    int32_t ripple_at, ripple_half, ripple, box;
    uint32_t rim_phase[3], flame_phase[3];
    double rim_amount, glint, power;
    struct hand *hand[FLOW_HANDS];
};

TIGHT int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }
TIGHT int32_t most(int32_t a, int32_t b) { return a > b ? a : b; }
TIGHT int32_t size(int32_t a) { return a < 0 ? -a : a; }

TIGHT rgb limited(rgb x)                                       // each colour at most FULL; they come with less than 32768
{
    rgb over = (x + ALL(32767 - FULL)) >> 15 & ALL(1), all = (over << 15) - over;
    return (x & ~all) | (ALL(FULL) & all);
}
TIGHT rgb mixed(rgb a, rgb b, int32_t part)                    // part 0: a, 512: b. Up to FULL, as 4080 * 512 < 2^21
{
    return PART(a * (rgb)(512 - part) + b * (rgb)part, 9);
}
TIGHT rgb through(const uint16_t *table, rgb x)                // looks up the 13 upper bits of each colour
{
    return RGB(table[x >> 50 & 8191], table[x >> 29 & 8191], table[x >> 8 & 8191]);
}

// ---- the sky

TIGHT int32_t push(const struct flow *f, uint32_t turn) { return (f->sine[turn >> 20] * f->push) >> 14; }

// The sky at n places of a row, "apart" pixels from each other
static void field(const struct flow *f, int x, int y, int apart, int n, struct point *to, struct spot *at)
{
    int32_t y0 = (int32_t)((f->height - 1 - 2 * y) * f->unit >> 16);
    int32_t first = push(f, (uint32_t)y0 * f->speed[0] + f->aim_x[0]);                     // the first push along x is the same for the row
    for (int i = 0; i < n; i++) {
        int32_t px = (int32_t)((2 * (x + i * apart) + 1 - f->width) * f->unit >> 16);
        int32_t py = y0 + push(f, (uint32_t)px * f->speed[0] + f->aim_y[0]);
        px += first;
#pragma GCC unroll 2
        for (int k = 1; k < 3; k++) {
            int32_t dx = push(f, (uint32_t)py * f->speed[k] + f->aim_x[k]);
            py += push(f, (uint32_t)px * f->speed[k] + f->aim_y[k]);
            px += dx;
        }
        // The distance from the centre of the swirl, and its direction. No angle is needed: the waves turn two and six times as fast as
        // it, and the cosine and sine of such an angle are products of the two coordinates
        uint64_t rr = (uint64_t)((int64_t)px * px + (int64_t)py * py) + 1;
        int s = __builtin_clzll(rr) & ~1;
        uint32_t top = (uint32_t)(rr << s >> 32);              // from 2^30 on
        const uint32_t *e = f->root[(top >> 23) - 128];
        int64_t g = e[0] - ((uint64_t)e[1] * (top >> 7 & 0xffff) >> 16);                    // 1 / its root, 2^24 = 1
        uint32_t r = (uint32_t)((uint64_t)top * (uint64_t)g >> 24 >> s / 2);                  // 65536 = 1
        int32_t c = (int32_t)(px * g >> (41 - s / 2)), d = (int32_t)(py * g >> (41 - s / 2));                  // 32768 = 1
        int32_t c2 = (c * c - d * d) >> 15, d2 = c * d >> 14;
        int32_t c6 = c2 * ((c2 * c2 >> 13) - 3 * 32768) >> 15, d6 = d2 * (3 * 32768 - (d2 * d2 >> 13)) >> 15;
        int32_t ray = 16384 + 64 + (d6 * f->turn[0] >> 16) + (c6 * f->turn[1] >> 16);        // 64: colour() takes 8 bits of it
        int64_t bend = (d2 * (int64_t)f->bend[0] + c2 * (int64_t)f->bend[1]) >> 15;
        to[i].stroke = (uint16_t)(((uint64_t)r * 312911 >> 16) + (uint32_t)bend + f->stroke_at);
        to[i].brush = (uint16_t)(((uint32_t)px * f->brush_x + (uint32_t)py * f->brush_y + f->brush_at) >> 16);
        to[i].rays = (uint16_t)(ray < 0 ? 0 : ray > 32767 ? 32767 : ray);
        if (at) at[i] = (struct spot){ px, py };
    }
}

TIGHT const struct polar *polar(const struct flow *f, int y)  // of a row; in the lower half the angles go the other way round
{
    int up = y < f->height - 1 - y ? y : f->height - 1 - y;
    return f->polar + (size_t)up * (size_t)(f->groups + 3) + 1;
}

// What depends on the distance from the centre, at the knots a to b of a row: exp(-r * r) is exp(-x * x) * exp(-y * y).
// The last three bits of each colour are 0, so the eighth part of a difference is exact, even in one register
static void knots(const struct flow *f, int y, int a, int b, struct knot *to)
{
    if (y >= f->height) y = f->height - 1;
    const struct polar *p = polar(f, y);
    int up = y < f->height - 1 - y ? y : f->height - 1 - y;
    uint32_t high[GLOWS];
    for (int k = 0; k < GLOWS; k++) high[k] = f->high[k][up];
    const rgb core = f->light[CORE], spot = f->light[SPOT], bloom = f->light[BLOOM], sun = f->light[RAYS];     // here, or each knot loads them again
    const uint16_t (*const dark)[3] = f->shade;
    const int fine = f->shade_shift;
    for (int i = a; i <= b; i++) {
        uint32_t shade = dark[least((int32_t)(p[i].r >> fine), SHADES - 1)][0], part[GLOWS];
#pragma GCC unroll 4
        for (int k = 0; k < GLOWS; k++) {
            uint64_t all = f->wide[k][i] * high[k] >> 16;
            part[k] = (uint32_t)((all * shade + (1 << 22)) >> 23);                     // 512 = 1
        }
        to[i].light = (core * part[CORE] + spot * part[SPOT] + bloom * part[BLOOM]) & ~ALL(7);
        to[i].rays = PART(sun * part[RAYS] + ALL(288), 6) & ~ALL(7);
        to[i].shade = (int32_t)(shade << 8) + 32768;            // so that 8 bits of it are right to the half
    }
}

// Light becomes colour. light: 2^19 = 1, together less than 4
struct look_up { const uint16_t *stroke, *brush, *tone; const rgb *sky; rgb warm; };       // a copy of what it needs. From *f all pixels would load it again:
                                                               // the compiler cannot know that they do not write there
TIGHT struct look_up look_up(const struct flow *f) { return (struct look_up){ f->stroke, f->brush, f->tone, f->sky, f->warm }; }

TIGHT rgb colour(const struct look_up *l, uint32_t stroke, uint32_t brush, uint32_t rays, int32_t shade, rgb light, rgb ray)
{
    unsigned i = (unsigned)(l->stroke[stroke >> 21] + l->brush[brush >> 21]) >> 4;
    return through(l->tone, l->sky[i] * (rgb)(shade >> 16) + light + ray * (rgb)(rays >> 23)) + l->warm;
}

// The pixels of the knots a to b. p: the points there, "apart" pixels from each other
TIGHT void paint(const struct flow *f, const struct knot *restrict k, const struct point *restrict p, int a, int b, rgb *restrict ink, const int apart)
{
    const struct look_up l = look_up(f);
    const int often = apart == 8 ? 3 : apart / 2;
    ink += a * KNOT;
    for (int g = a; g < b; g++) {
        rgb light = k[g].light, rays = k[g].rays;
        const rgb more_light = (rgb)((int64_t)(k[g + 1].light - light) >> 3), more_rays = (rgb)((int64_t)(k[g + 1].rays - rays) >> 3);
        int32_t shade = k[g].shade;
        const int32_t more_shade = (k[g + 1].shade - shade) >> 3;
#pragma GCC unroll 8
        for (int i = 0; i < 8 / apart; i++, p++) {
            uint32_t s = p[0].stroke * 65536u, u = p[0].brush * 65536u, w = p[0].rays * 65536u;
            const uint32_t ds = (uint32_t)((int32_t)(p[1].stroke * 65536u - s) >> often);
            const uint32_t du = (uint32_t)((int32_t)(p[1].brush * 65536u - u) >> often);
            const uint32_t dw = (uint32_t)((int32_t)(p[1].rays * 65536u - w) >> often);
#pragma GCC unroll 8
            for (int j = 0; j < apart; j++) {
                *ink++ = colour(&l, s, u, w, shade, light, rays);
                s += ds;
                u += du;
                w += dw;
                light += more_light;
                rays += more_rays;
                shade += more_shade;
            }
        }
    }
}

// The knots between which a circle of this many pixels lies in row y; none: both in the middle
static void span(const struct flow *f, int y, float reach, int *from, int *to)
{
    float d = 0.5f * (float)(2 * y + 1 - f->height), half = reach > 0 ? reach * reach - d * d : 0, middle = 0.5f * (float)f->width;
    *from = *to = f->groups / 2;
    if (half <= 0) return;
    half = __builtin_sqrtf(half) + 0.5f;
    *from = middle > half ? (int)(middle - half) / KNOT : 0;
    *to = middle + half < (float)f->width ? ((int)(middle + half) + KNOT - 1) / KNOT : f->groups;
}

static void grid_row(struct flow *f, struct hand *h, int row)
{
    int cell = f->cell, shift = f->shift, y = row * cell, from = 0, to = (f->groups * KNOT) >> shift, a, b;
    int middle = f->height / 2, nearest = y - cell > middle ? y - cell : y + cell < middle ? y + cell : middle;
    struct point *p = f->grid + (size_t)row * (size_t)f->line;

    span(f, nearest, f->sky_end, &a, &b);
    if (f->kind == VOICEBOX) {                                 // there is no sky outside of the porthole
        if (a == b) return;
        from = (a * KNOT) >> shift;
        to = (b * KNOT) >> shift;
    }
    field(f, from * cell, y, cell, to - from + 1, p + from, h->at);

    // Between two points the angles get a straight line. That is not enough where the centre of the swirl is only some steps away:
    // p->apart says how many pixels there may be from point to point there
    for (int i = from; i <= to; i++) {
        const struct spot *s = h->at + (i < to ? i : to - 1) - from;
        float dx = (float)(s[1].x - s[0].x), dy = (float)(s[1].y - s[0].y), px = (float)s[0].x, py = (float)s[0].y;
        float step = (dx * dx + dy * dy) * (CLOSE * CLOSE), far = px * px + py * py;
        int apart = cell;
        while (apart > 1 && step > far) apart /= 2, far *= 4;
        p[i].apart = (uint16_t)apart;
    }

    if (f->kind == VOICEBOX) return;
    knots(f, y, 0, f->groups, h->knot);
    rgb *dim = f->dim + (size_t)row * (size_t)f->line;
    const struct look_up l = look_up(f);
    for (int i = 0; i <= to; i++) {
        const struct knot *k = h->knot + (i << shift >> 3);
        int part = (i << shift) & 7;
        rgb light = k->light, rays = k->rays;
        if (part) {
            light += (rgb)((int64_t)(k[1].light - light) >> 3) * (rgb)part;
            rays += (rgb)((int64_t)(k[1].rays - rays) >> 3) * (rgb)part;
        }
        // 0.15 of its colour, in steps of 1/64
        light = colour(&l, p[i].stroke * 65536u, p[i].brush * 65536u, p[i].rays * 65536u, k->shade, light, rays);
        dim[i] = PART(light * 307, 9);
    }
}

// The sky inside the porthole, in the knots a to b of row y
static void inside(const struct flow *f, struct hand *h, int y, int a, int b)
{
    int cell = f->cell, shift = f->shift;
    if (a >= b) return;
    knots(f, y, a, b, h->knot);
    if (cell == 1) {
        field(f, a * KNOT, y, 1, (b - a) * KNOT + 1, h->near, 0);
        paint(f, h->knot, h->near, a, b, h->ink, 1);
        return;
    }

    // the points of this row lie on a line between two rows of the grid
    int part = y & (cell - 1), first = (a * KNOT) >> shift, last = (b * KNOT) >> shift;
    const struct point *p = f->grid + (size_t)(y >> shift) * (size_t)f->line, *q = p + f->line;
    struct point *row = h->row;                                // row[0] is at pixel 0
    for (int i = first; i <= last; i++) {
        struct point *o = row + i;
        o->stroke = (uint16_t)(p[i].stroke + ((int16_t)(q[i].stroke - p[i].stroke) * part >> shift));
        o->brush = (uint16_t)(p[i].brush + ((int16_t)(q[i].brush - p[i].brush) * part >> shift));
        o->rays = (uint16_t)(p[i].rays + ((q[i].rays - p[i].rays) * part >> shift));
        o->apart = p[i].apart < q[i].apart ? p[i].apart : q[i].apart;
    }
    for (int g = a, e; g < b; g = e) {                         // runs of blocks whose points are equally far apart
        int apart = 0, now;
        for (e = g; e < b; e++) {
            const struct point *o = row + ((e * KNOT) >> shift);
            now = cell;
#pragma GCC unroll 4
            for (int i = 0; i < 8 / cell; i++)
                if (o[i].apart < now) now = o[i].apart;
            if (e > g && now != apart) break;
            apart = now;
        }
        const struct point *o = row + ((g * KNOT) >> shift);
        if (apart < cell) {
            field(f, g * KNOT, y, apart, (e - g) * KNOT / apart + 1, h->near, 0);
            o = h->near;
        }
        if (apart == 8) paint(f, h->knot, o, g, e, h->ink, 8);
        else if (apart == 4) paint(f, h->knot, o, g, e, h->ink, 4);
        else if (apart == 2) paint(f, h->knot, o, g, e, h->ink, 2);
        else paint(f, h->knot, o, g, e, h->ink, 1);
    }
}

// The dim sky around the porthole, at least in the knots a to b: colours can have a straight line here
TIGHT void straight(const rgb *p, const rgb *q, rgb part, int cells, rgb *ink, const int shift)
{
    const rgb rest = (1 << shift) - part;
    rgb now = p[0] * rest + q[0] * part;                       // 0.15 of 4080 in 64 parts are 2448; that * 8, and that * 8 below
    for (int i = 1; i <= cells; i++) {
        rgb next = p[i] * rest + q[i] * part, step = next - now, at = now << shift;    // step may be "negative": a borrow comes back later
#pragma GCC unroll 8
        for (int k = 0; k < 1 << shift; k++, at += step) *ink++ = at >> (2 * shift + 2) & ALL(1023);
        now = next;
    }
}

static void outside(const struct flow *f, struct hand *h, int y, int a, int b)
{
    const int from = (a * KNOT) >> f->shift, cells = ((b - a) * KNOT) >> f->shift;
    const rgb *p = f->dim + (size_t)(y >> f->shift) * (size_t)f->line + from, *q = p + f->line;
    const rgb part = (rgb)(y & (f->cell - 1));
    rgb *ink = h->ink + a * KNOT;
    if (f->cell == 8) straight(p, q, part, cells, ink, 3);
    else if (f->cell == 4) straight(p, q, part, cells, ink, 2);
    else straight(p, q, part, cells, ink, 1);
}

// ---- the ring: the rim of the porthole, the bars on it, the flames, and what is around it

TIGHT rgb bell(const struct flow *f, int32_t far, uint32_t part)  // exp(-x * x) of a distance, 1024 = 1
{
    uint32_t x = (uint32_t)size(far) * part >> 16;
    return f->bell[x < BELL - 1 ? x : BELL - 1] >> 6;
}

// One of the bars. Each angle has its own loudness; 96 slots cut that into bars
TIGHT rgb bars(const struct flow *f, int32_t d, uint32_t turn, const int kind)
{
    const struct ray *b = f->ray + turn / (4294967296u / FINE);
    const uint32_t slot = turn * 96, far = (uint32_t)size(d), on = far <= b->length, away = (uint32_t)size(d + b->tip) * f->tip_bell >> 16;
    uint32_t solid, tip;                                       // 512 = 1; 65536 = 1
    if (!on && away >= BELL - 1) return 0;
    if (kind == PORTHOLE) {
        solid = f->slot[slot >> 21][0];
        if (!solid) return 0;
    } else {                                                   // pointed bars: their edges come together along the way
        const struct part *e = f->edge + ((on ? far : b->length) * b->part >> 16);
        solid = f->ease[(uint32_t)least(most(e->from - size((int32_t)(slot >> 16) - 32768), 0), e->of) * e->part >> 16];
    }
    tip = f->bell[away < BELL - 1 ? away : BELL - 1] * solid >> 9;
    if (kind != PORTHOLE && on && d > 0) {
        uint32_t halo = f->slot[slot >> 21][1] * (STEPS - (far * b->part >> 16)) >> 10;
        tip += kind == BETWEEN ? halo * (uint32_t)f->box >> 9 : halo;
    }
    return through(f->glow, b->tint[(uint32_t)d >> 31] * (on ? solid : 0) + RGB(256, 210, 67) * (tip * b->shine >> 16));       // 2^18 = 1
}

// The window around the voice box, n blocks of it, in steps of 1/16. Each knot has its colour, for the last three bits see knots()
TIGHT rgb around(const struct flow *f, uint32_t r)
{
    static const rgb base = RGB(0.035 * 8 * FULL, 0.055 * 8 * FULL, 0.09 * 8 * FULL), rest = RGB(0.965 * 255, 0.765 * 255, 0.17 * 255);
    return (base + PART(rest * (r < f->aura_end ? (f->aura_end - r) * f->aura >> 16 : 0), 5)) & ~ALL(7);        // 4096 = 1
}

static void window(const struct flow *f, const struct polar *p, int n, rgb *to)
{
    static const rgb gleam = RGB(FULL, 0.82 * FULL, 0.26 * FULL);
    rgb at = around(f, p->r);
    for (; n > 0; n--, p++, to += KNOT) {
        const rgb next = around(f, p[1].r), step = (rgb)((int64_t)(next - at) >> 3);
        EACH_PIXEL(k) to[k] = PART(at, 3), at += step;
        at = next;
        const int32_t near = least((int32_t)p[0].r, (int32_t)p[1].r) - f->units;
        if (size(near - f->ripple_at) < f->ripple_half + 9 * f->units)
            for (int k = 0; k < KNOT; k++) {
                int32_t r = (int32_t)p[0].r + (int32_t)(p[1].r - p[0].r) * k / KNOT;
                to[k] = mixed(to[k], gleam, least(most(f->ripple_half - size(r - f->ripple_at), 0), f->units) * f->ripple >> 9);
            }
    }
}

// Eight pixels from a knot to the next one. "rim" says which of the lights there are, "place" what is behind them
enum { DARK, LINE, FLAMES };
enum { INSIDE, EDGE, OUTSIDE };

TIGHT void block(const struct flow *f, const struct polar *p, uint32_t lower, rgb *o, const rgb *back, const int kind, const int bar,
                 const int rim, const int place)
{
    // Distance and angle of each pixel. A straight line is not enough for a circle: the knots before and after tell the bend
    const int32_t r0 = (int32_t)p[0].r, r1 = (int32_t)p[1].r, bend = (int32_t)p[-1].r - r0 - r1 + (int32_t)p[2].r;
    const uint32_t a0 = (p[0].angle ^ lower) - lower, a1 = (p[1].angle ^ lower) - lower;
    const int64_t curve = (int32_t)(((p[-1].angle ^ lower) - lower) - a0 - a1 + ((p[2].angle ^ lower) - lower));
    const uint32_t more = (uint32_t)(curve >> 7);
    int32_t at = r0 << 8, step = (r1 - r0) * 32 - 7 * bend;
    uint32_t turn = a0, grow = (uint32_t)(((int32_t)(a1 - a0) >> 3) - (curve * 7 >> 8));
#pragma GCC unroll 2
    for (int k = 0; k < KNOT; k++, at += step, step += 2 * bend, turn += grow, grow += more) {
        const int32_t r = at >> 8, d = r - f->radius;
        rgb top = bar ? bars(f, d, turn, kind) : 0;
        if (rim != DARK) {
            rgb x = f->rim[turn >> 20] * bell(f, r - f->rim_at, f->rim_bell);
            if (rim == FLAMES) {
                const struct part *l = f->flame + (turn >> 20);
                x += f->shock * bell(f, r - f->shock_at, f->shock_bell);
                if (d >= 0) x += f->lick[(uint32_t)least(d, l->of) * l->part >> 16] * l->from;         // all three: up to 5.2 * 2^18
            }
            top += PART(x, 6);
        }
        if (rim == DARK && place != EDGE && kind != BETWEEN && !top) continue;
        if (place == INSIDE || (place == OUTSIDE && kind == PORTHOLE)) {
            o[k] = limited(o[k] + top);
            continue;
        }
        const uint16_t *shade = f->shade[least(r >> f->shade_shift, SHADES - 1)];
        const rgb engine = kind == VOICEBOX ? 0 : limited((place == OUTSIDE ? o[k] : PART(o[k] * shade[2], 9)) + top);
        if (kind == PORTHOLE) {
            o[k] = engine;
            continue;
        }
        const int32_t edge = place == OUTSIDE ? 0 : shade[1];                          // 512: all of the sky
        const int32_t bright = most(most((int32_t)(top >> 42), (int32_t)(top >> 21 & 0x1fffff)), (int32_t)(top & 0x1fffff));
        const rgb inner = place == OUTSIDE && rim == DARK ? top : limited((place == OUTSIDE ? 0 : PART(o[k] * (rgb)edge, 9)) + top);
        const rgb box = mixed(back[k], inner, most(edge, least(bright * 11514 >> 16, 512)));                   // 1.4 times as much
        o[k] = kind == VOICEBOX ? box : mixed(engine, box, f->box);
    }
}

// Adds the ring to the colours of a row. From knot "from" to knot "to" they are those of the sky inside the porthole
TIGHT void ring(const struct flow *f, int y, int from, int to, rgb *ink, const int kind)
{
    const struct polar *row = polar(f, y);
    uint32_t lower = y > f->height - 1 - y ? 0xffffffff : 0;
    int first, last, dark0, dark1;                             // blocks where something shines, and those in the middle where nothing does
    span(f, y, (float)f->shine_to / (float)f->units, &first, &last);
    span(f, y, (float)f->shine_from / (float)f->units - KNOT, &dark0, &dark1);
    if (dark0 < dark1) dark0++, dark1--;
    if (kind == VOICEBOX) {
        window(f, row, from, ink);
        window(f, row + to, f->groups - to, ink + to * KNOT);
    }
    for (int g = first; g < last; g++) {
        if (g >= dark0 && g < dark1) {
            g = dark1 - 1;
            continue;
        }
        const struct polar *p = row + g;
        const int32_t r0 = (int32_t)p[0].r, r1 = (int32_t)p[1].r;
        const int32_t near = least(r0, r1) - f->units, far = most(r0, r1);             // between two knots it may come nearer
        const uint32_t a0 = (p[0].angle ^ lower) - lower, a1 = (p[1].angle ^ lower) - lower;
        const int place = g < from || g >= to ? OUTSIDE : far > f->disc_from ? EDGE : INSIDE;
        const int wide = (a1 - a0 + (1u << 25)) >> 26 != 0;    // near the centre a block goes over more sectors than sectors() thinks of
        const int bar = wide ? far > f->shine_from && near < f->shine_to : far > f->reach[a0 >> 24] && near < f->far[a0 >> 24];
        const int flame = (far > f->radius && near < f->flame_end) || size(near - f->shock_at) < f->shock_far + 9 * f->units;
        const int line = far > f->rim_at - f->rim_far && near < f->rim_at + f->rim_far;
        const int rim = f->power > 0 && flame ? FLAMES : line ? LINE : DARK;
        rgb *o = ink + g * KNOT, window_here[KNOT], *back = o;
        if (kind == BETWEEN) window(f, p, 1, back = window_here);
        else if (!bar && rim == DARK && place != EDGE) continue;
        else if (kind == VOICEBOX && place == EDGE) window(f, p, 1, back = window_here);
#define PLACE(bar, rim, place) block(f, p, lower, o, back, kind, bar, rim, place)
#define BLOCK(bar, rim) (place == INSIDE ? PLACE(bar, rim, INSIDE) : place == EDGE ? PLACE(bar, rim, EDGE) : PLACE(bar, rim, OUTSIDE))
        if (bar) rim == DARK ? BLOCK(1, DARK) : rim == LINE ? BLOCK(1, LINE) : BLOCK(1, FLAMES);
        else rim == DARK ? BLOCK(0, DARK) : rim == LINE ? BLOCK(0, LINE) : BLOCK(0, FLAMES);
    }
}

// ---- rows

// What 8 bits cannot show becomes a pattern of dots, too fine to see: without it the dark sky has steps. A row of n blocks
static void dots_plain(const rgb *restrict ink, const rgb *restrict dots, uint32_t *restrict to, int y, int from, int n)
{
    uint64_t *restrict row = (uint64_t *)(void *)to;
    for (int g = from; g < n; g++) {
        const rgb *restrict dot = dots + ((y * 18 + g * 8) & (DOTS - 1)), *restrict in = ink + g * 8;
#pragma GCC unroll 4
        for (int k = 0; k < 4; k++) {                          // two at once: turned by half a register, one fits between the other's
            rgb a = PART(in[2 * k] + dot[2 * k], 4), b = PART(in[2 * k + 1] + dot[2 * k + 1], 4), x = a | b >> 32 | b << 32;
            row[4 * g + k] = (x & 0xff000000ff) | (x >> 13 & 0xff000000ff00) | ((x >> 26 | x << 38) & 0xff000000ff0000);
        }
    }
}

// The same with vectors, two blocks at once. A colour and its dot are less than 4096 together (FULL + 15), so nothing has to be cut off above. Then bits 25 to 53
// have the red and the green one, and half a register is enough for them
static void dots_quick(const rgb *ink, const rgb *dots, uint32_t *to, int y, int n)
{
#ifdef __ARM_NEON
    size_t at = (size_t)(y * 18 & (DOTS - 1)) * sizeof *dots, dot0, dot1, t0, t1, t2, t3, t4, t5;
    long pairs = n / 2;
    const rgb *in = ink;
    uint32_t *out = to;
    if (pairs)
        __asm__ volatile(DOTS_A53
            : [ink] "+&r"(in), [to] "+&r"(out), [at] "+&r"(at), [pairs] "+&r"(pairs), [dot0] "=&r"(dot0), [dot1] "=&r"(dot1), [t0] "=&r"(t0), [t1] "=&r"(t1),
              [t2] "=&r"(t2), [t3] "=&r"(t3), [t4] "=&r"(t4), [t5] "=&r"(t5)
            : [dots] "r"(dots)
            : "cc", "memory", "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19",
              "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27");
    dots_plain(ink, dots, to, y, n & ~1, n);
#else
    dots_plain(ink, dots, to, y, 0, n);
#endif
}

static int way;                                                // 1: dots_quick
void flow_way(int to) { way = to; }

static void band(const struct flow *f, struct hand *h, int y0, int y1)
{
    for (int y = y0; y < y1; y++) {
        rgb *ink = h->ink;
        int from, to;
        span(f, y, f->sky_end, &from, &to);
        if (f->kind == VOICEBOX) inside(f, h, y, from, to);
        else if (f->cell > 1) {
            outside(f, h, y, 0, from);
            outside(f, h, y, to, f->groups);
            inside(f, h, y, from, to);
        } else {
            inside(f, h, y, 0, f->groups);
            for (int g = 0; g < f->groups; g++)
                if (g < from || g >= to) EACH_PIXEL(k) ink[8 * g + k] = PART(ink[8 * g + k] * 77, 9);
        }
        if (f->kind == PORTHOLE) ring(f, y, from, to, ink, PORTHOLE);
        else if (f->kind == VOICEBOX) ring(f, y, from, to, ink, VOICEBOX);
        else ring(f, y, from, to, ink, BETWEEN);
        uint32_t *row = h->rows + (size_t)(y - y0) * (size_t)f->groups * KNOT;
        if (way) dots_quick(ink, f->dots, row, y, f->groups);
        else dots_plain(ink, f->dots, row, y, 0, f->groups);
    }
}

// ---- tables

static double limit(double x) { return x > 0 ? x < 1 ? x : 1 : 0; }
static double mix(double a, double b, double x) { return a + (b - a) * x; }

static uint32_t turns(double radians)                          // 2^32 is all around
{
    double t = radians / TAU;
    return (uint32_t)(int64_t)((t - (double)(int64_t)t) * 4294967296.0);
}

static double smoothstep(double e0, double e1, double x)
{
    double t = limit((x - e0) / (e1 - e0));
    return t * t * (3 - 2 * t);
}

static rgb pack(const double c[3], double times)
{
    return RGB(c[0] * times + 0.5, c[1] * times + 0.5, c[2] * times + 0.5);
}

static uint32_t parts(uint32_t of) { return of ? (STEPS * 65536u - 1) / of : 0; }        // x * this >> 16: 0..STEPS-1 for x from 0 to "of"

static int32_t sine(const struct flow *f, uint32_t turn) { return f->sine[turn >> 20]; }                  // 16384 = 1

// Bars, rim and flames at the angles of a piece
static void angles(struct flow *f, int piece)
{
    const unsigned char *s = f->spectrum;
    const int from = piece * (ANGLES / 16), to = from + ANGLES / 16;
    uint32_t loudest = 0;
    for (int i = piece * (FINE / 16); i < (piece + 1) * (FINE / 16); i++) {
        const uint16_t *at = f->bins[i];
        int32_t j = at[0] >> 8, x = at[0] & 255, v = s[j] * (256 - x) + s[j < 255 ? j + 1 : j] * x;
        if (f->kind != PORTHOLE) {                             // the app has half as many values: the larger one of each two
            int32_t a, b;
            j = at[1] >> 9;
            x = at[1] & 511;
            a = most(s[2 * j], s[2 * j + 1]);
            j += j < 127;
            b = most(s[2 * j], s[2 * j + 1]);
            v += (((a * (512 - x) + b * x) >> 1) - v) * f->box >> 9;
        }
        v = (int32_t)((uint32_t)v * (uint32_t)v >> 17);        // 32512 = 1
        struct ray *b = f->ray + i;
        const rgb tint = f->tint[v >> 4];
        b->tint[0] = PART(tint * f->bar_out + ALL(256), 9);
        b->tint[1] = PART(tint * f->bar_in + ALL(256), 9);
        b->length = (uint32_t)v * f->longest >> 15;
        b->tip = (int32_t)((int64_t)b->length * f->tip_side >> 15);
        b->part = parts(b->length);
        b->shine = (uint32_t)v * f->gate >> 15;                // 1024 = 1
        if (b->length > loudest) loudest = b->length;
        if (!(~i & (FINE / SECTORS - 1))) f->reach[i / (FINE / SECTORS)] = (int32_t)loudest, loudest = 0;
    }
    const int32_t warm = (int32_t)(f->rim_amount * 65536), white = (int32_t)(f->glint * 65536);
    const rgb burn = RGB(229 * f->power, 220 * f->power, 161 * f->power);
    for (int i = from; i < to; i++) {
        uint32_t a = (uint32_t)i * (uint32_t)(4294967296u / ANGLES) + (uint32_t)(2147483648u / ANGLES);
        int32_t sway = 9830 + (sine(f, a * 2 + f->rim_phase[1]) * 6554 >> 14);             // 0.6 + 0.4 * sin
        int32_t flowing = 11469 + ((sine(f, a * 5 + f->rim_phase[0]) * sway >> 14) * 4915 >> 14);
        int32_t spark = 8192 + sine(f, a + f->rim_phase[2]) / 2;
        for (int k = 0; k < 3; k++) spark = spark * spark >> 14;                           // its 8th power
        int32_t g = (int32_t)((int64_t)flowing * warm >> 16), w = (int32_t)((int64_t)spark * white >> 16);     // 16384 = 1, below 255 = 1
        f->rim[i] = burn + RGB((g * 255 + w * 255 + 8192) >> 14, (g * 209 + w * 240 + 8192) >> 14, (g * 66 + w * 166 + 8192) >> 14);
        if (f->power <= 0) continue;
        int32_t n = 8192 + (sine(f, a * 7 + f->flame_phase[0]) * sine(f, a * 13 + f->flame_phase[1]) >> 15);
        int32_t n2 = 8192 + sine(f, a * 23 + f->flame_phase[2]) / 2, up = 8192 + sine(f, a) / 2;
        double tall = (0.07 + 0.17 / 16384 * n + 0.05 / 16384 * n2) * (0.55 + 0.65 / 16384 * up) * f->power;
        struct part *l = f->flame + i;
        l->of = (uint16_t)((tall > 1e-3 ? tall : 1e-3) * f->side * f->scale * f->units);
        l->part = parts(l->of);
        l->from = (uint16_t)((0.9 + 0.5 / 16384 * n2) * f->power * 1024);
    }
}

// Between which distances there is something of the bars, in a sector and its neighbours; and of anything, in the whole picture
static void sectors(struct flow *f)
{
    int32_t reach[SECTORS], from = f->disc_from, to = f->disc_end;
    for (int i = 0; i < SECTORS; i++) {
        reach[i] = 0;
        for (int k = -3; k <= 3; k++) reach[i] = most(reach[i], f->reach[(i + k) & (SECTORS - 1)]);
    }
    for (int i = 0; i < SECTORS; i++) {
        int32_t in = f->bar_in ? reach[i] : 0, out = f->bar_out || f->kind != PORTHOLE ? reach[i] : 0;
        int32_t near = most(f->radius - in - f->tip_far, 0), far = f->radius + out + f->tip_far;
        if (reach[i] * 16 < f->units) near = 1 << 30, far = 0;                         // silence
        f->reach[i] = near;
        f->far[i] = far;
        from = least(from, near);
        to = most(to, far);
    }
    from = least(from, f->rim_at - f->rim_far);
    to = most(to, f->rim_at + f->rim_far);
    if (f->power > 0) to = most(to, most(f->flame_end, f->shock_at + f->shock_far));
    if (f->kind != PORTHOLE) to = most(to, f->ripple_at + f->ripple_half);
    if (f->kind == BETWEEN) to = 1 << 30;                      // two pictures get mixed, everywhere
    f->shine_from = from;
    f->shine_to = to;
}

static size_t after(char *memory, size_t end)                  // where the next table begins
{
    size_t next = ((end + 63) & ~(size_t)63) + GAP;
    if (memory) ASAN_POISON_MEMORY_REGION(memory + end, next - end);
    return next;
}

// Gives each table its place; without memory it only counts
static size_t arrange(struct flow *f, char *memory, int width, int height)
{
    size_t at = after(memory, sizeof *f), groups = (size_t)(width + 7) / 8, line = groups * 8 + 32, half = (size_t)(height + 1) / 2;
#define TAKE(p, n) ((p) = (void *)((uintptr_t)memory + at), at = after(memory, at + (n) * sizeof *(p)))
    TAKE(f->polar, half * (groups + 3));
    TAKE(f->root, 385);
    TAKE(f->sine, 4096);
    TAKE(f->tone, LIGHTS);
    TAKE(f->glow, LIGHTS);
    TAKE(f->bell, BELL);
    TAKE(f->ease, STEPS);
    TAKE(f->slot, 2048);
    TAKE(f->stroke, 2048);
    TAKE(f->brush, 2048);
    TAKE(f->bins, FINE);
    TAKE(f->tint, LOUD);
    TAKE(f->lick, STEPS);
    TAKE(f->parts, SKIES);
    TAKE(f->dots, DOTS + 8);
    TAKE(f->shade, SHADES);
    for (int i = 0; i < GLOWS; i++) {
        TAKE(f->wide[i], groups + 1);
        TAKE(f->high[i], half);
    }
    TAKE(f->edge, STEPS);
    TAKE(f->flame, ANGLES);
    TAKE(f->ray, FINE);
    TAKE(f->sky, SKIES);
    TAKE(f->rim, ANGLES);
    TAKE(f->reach, SECTORS);
    TAKE(f->far, SECTORS);
    TAKE(f->grid, line / 2 * (half + 2));                      // at the finest grid: each second pixel
    TAKE(f->dim, line / 2 * (half + 2));
    for (int i = 0; i < FLOW_HANDS; i++) {
        struct hand *h, none;
        TAKE(f->hand[i], 1);
        h = memory ? f->hand[i] : &none;
        TAKE(h->row, line);
        TAKE(h->near, line);
        TAKE(h->at, line);
        TAKE(h->knot, groups + 2);
        TAKE(h->ink, line);
        TAKE(h->rows, groups * 8 * BAND);
    }
#undef TAKE
    return at;
}

size_t flow_size(int width, int height)
{
    struct flow f;
    return arrange(&f, 0, width, height);
}

void flow_quality(struct flow *f, int cell)
{
    f->shift = cell >= 8 ? 3 : cell >= 4 ? 2 : cell >= 2 ? 1 : 0;
    f->cell = 1 << f->shift;
    f->line = ((f->groups * KNOT) >> f->shift) + 8;
}

static void make_dots(rgb *dots, int on)
{
    // Martin Roberts' R2 sequence spreads them evenly: a step to the right adds 0.7549, a step down 0.5698. In parts of 256 these are 193
    // and 146 = 18 * 193, so one row does for all, each is 18 places further on. The dots of green lie between those of red and blue: that
    // changes the brightness least
    for (int i = 0; i < DOTS + 8; i++) {
        int dot = (i * 193 & 255) >> 4;
        dots[i] = on ? RGB(dot, (dot + 8) & 15, dot) : ALL(8);
    }
}

void flow_dither(struct flow *f, int on) { make_dots(f->dots, on); }

void flow_over(struct flow *f, void (*over)(void *context, uint32_t *rows, size_t pitch_bytes, int width, int y0, int y1), void *context)
{
    f->over = over;
    f->context = context;
}

struct flow *flow_start(void *memory, int width, int height)
{
    struct flow *f = memory;
    __builtin_memset(f, 0, sizeof *f);
    arrange(f, memory, width, height);
    f->width = width;
    f->height = height;
    f->side = width < height ? width : height;
    f->groups = (width + 7) / 8;
    flow_quality(f, 4);
    flow_dither(f, 1);
    for (int i = 0; i < FLOW_HANDS; i++) f->hand[i]->busy = 0;

    f->units = f->side <= 1200 ? 64 : 32;
    for (int y = 0; y < (height + 1) / 2; y++)
        for (int i = -1; i <= f->groups + 1; i++) {
            double dx = i * 8 + 0.5 - 0.5 * width, dy = 0.5 * height - (y + 0.5);
            struct polar *p = f->polar + (size_t)y * (size_t)(f->groups + 3) + 1 + i;
            p->r = (uint32_t)(sqrt(dx * dx + dy * dy) * f->units + 0.5);
            p->angle = turns(atan2(dy, dx));
        }
    for (int i = 0; i < 385; i++) f->root[i][0] = (uint32_t)(16777216 / sqrt((i + 128) / 512.0) + 0.5);
    for (int i = 0; i < 384; i++) f->root[i][1] = f->root[i][0] - f->root[i + 1][0];
    for (int i = 0; i < 4096; i++) f->sine[i] = (int16_t)floor(sin((i + 0.5) * TAU / 4096) * 16384 + 0.5);
    for (int i = 0; i < 2048; i++) {
        double wave = 1 + sin((i + 0.5) * TAU / 2048), off = fabs(2 * (i + 0.5) / 2048 - 1);
        f->stroke[i] = (uint16_t)(0.3 * wave * 16 * (SKIES - 1) + 0.5);
        f->brush[i] = (uint16_t)(0.2 * wave * 16 * (SKIES - 1) + 0.5);
        f->slot[i][0] = (uint16_t)(smoothstep(0.60, 0.28, off) * 512 + 0.5);
        f->slot[i][1] = (uint16_t)(smoothstep(1, 0, off) * 0.35 * 65535 + 0.5);
    }
    for (int i = 0; i < LIGHTS; i++) {
        double x = (i + 0.5) / 2048;
        f->tone[i] = (uint16_t)(pow(x / (1 + x), 0.85) * FULL + 0.5);
        x *= 2;
        f->glow[i] = (uint16_t)(i ? x / (1 + x) * FULL + 0.5 : 0);
    }
    for (int i = 0; i < BELL - 1; i++) {
        double x = (i + 0.5) / BELL * bell_end;
        f->bell[i] = (uint16_t)(exp(-x * x) * 65503 + 32);     // 32: bell() takes the 10 upper bits
    }
    f->bell[BELL - 1] = 0;
    for (int i = 0; i < LOUD; i++) {
        double m = limit((i * 16 + 8) / 32512.0), c[3];
        for (int k = 0; k < 3; k++) c[k] = mix(gold[k], cyan[k], m);
        f->tint[i] = pack(c, (0.4 + 0.8 * m) * 1024);
    }
    for (int i = 0; i < SKIES; i++) {
        double tex = limit((i + 0.5) / (SKIES - 1)), c[3];
        for (int k = 0; k < 3; k++) c[k] = mix(deep[k], ultra[k], limit(tex * 0.9 + 0.14));
        f->parts[i][0] = pack(c, 2048);
        f->parts[i][1] = pack(cyan, tex * tex * tex * tex * 2048);
        f->parts[i][2] = pack(gold, smoothstep(0.78, 0.98, tex) * 2048);
    }
    for (int i = 0; i < STEPS; i++) {
        static const double hot[3] = { 1.0, 0.97, 0.75 }, ember[3] = { 1.0, 0.55, 0.12 };
        double x = (i + 0.5) / STEPS, c[3];
        for (int k = 0; k < 3; k++) c[k] = mix(hot[k], ember[k], x);
        f->lick[i] = pack(c, (1 - smoothstep(0, 1, x)) * 255);
        f->ease[i] = (uint16_t)(smoothstep(0, 1, x) * 512 + 0.5);
    }
    for (int i = 0; i < FINE; i++) {
        double a = (i + 0.5) / FINE + 0.75, x;
        a -= a >= 1;
        x = a * a < 0.003 ? 0.003 : a * a > 0.997 ? 0.997 : a * a;
        f->bins[i][0] = (uint16_t)((x * 256 - 0.5) * 256 + 0.5);
        f->bins[i][1] = (uint16_t)(x * 127 * 512 + 0.5);
    }
    f->scale = f->sharp = -1;
    return f;
}

static void gauss(struct flow *f, int light, double fall, double side)
{
    for (int i = 0; i <= f->groups; i++) {
        double x = (i * 8 + 0.5 - 0.5 * f->width) / side;
        f->wide[light][i] = (uint16_t)(exp(-x * x * fall) * 65535 + 0.5);
    }
    for (int i = 0; i < (f->height + 1) / 2; i++) {
        double y = (0.5 * f->height - i - 0.5) / side;
        f->high[light][i] = (uint16_t)(exp(-y * y * fall) * 65535 + 0.5);
    }
}

// The tables for the size of the porthole on the screen, and for the form of the bars
static void shape(struct flow *f, double scale, double sharp)
{
    double side = f->side * scale, u = side * f->units;
    if (scale != f->scale) {
        f->unit = (int64_t)(65536.0 * 65536.0 / (2 * side) + 0.5);
        f->sky_end = (float)(0.48 * side);
        for (f->shade_shift = 0; 0.48 * u / (1 << f->shade_shift) > SHADES - 2; f->shade_shift++) {}
        for (int i = 0; i < SHADES; i++) {
            double r = (i + 0.5) * (1 << f->shade_shift) / u;
            f->shade[i][0] = (uint16_t)((0.55 + 0.45 * smoothstep(0.40, 0.05, r)) * 65535);
            f->shade[i][1] = (uint16_t)((1 - smoothstep(RIM - 0.02, RIM + 0.08, r)) * 512 + 0.5);
            f->shade[i][2] = (uint16_t)(77 + f->shade[i][1] * 435 / 512);                  // 0.15 of the sky are left outside
        }
        gauss(f, SPOT, 90, side);
        gauss(f, BLOOM, 5, side);
        gauss(f, RAYS, 12, side);
        f->radius = (int32_t)(RIM * u + 0.5);
        f->disc_from = (int32_t)((RIM - 0.02) * u);
        f->disc_end = (int32_t)((RIM + 0.08) * u + 1);
        f->rim_bell = (uint32_t)(55 / bell_end * BELL / u * 65536);
        f->tip_bell = (uint32_t)(42 / bell_end * BELL / u * 65536);
        f->shock_bell = (uint32_t)(28 / bell_end * BELL / u * 65536);
        f->rim_far = (int32_t)(3.0 / 55 * u);
        f->tip_far = (int32_t)(3.0 / 42 * u);
        f->shock_far = (int32_t)(3.0 / 28 * u);
    }
    if (sharp != f->sharp)
        for (int i = 0; i < STEPS; i++) {
            double taper = mix(1, pow(1 - (i + 0.5) / STEPS, 0.9), sharp);
            f->edge[i].from = (uint16_t)((0.60 * taper + 0.002 * sharp) * 32768 + 0.5);
            f->edge[i].of = (uint16_t)((0.32 * taper + 0.002 * sharp) * 32768 + 0.5);
            f->edge[i].part = parts(f->edge[i].of);
        }
    f->scale = scale;
    f->sharp = sharp;
}

void flow_frame(struct flow *f, const struct flow_look *look, uint32_t *to, size_t pitch_bytes)
{
    static const double burst[3] = { 1.0, 0.92, 0.6 }, flush[3] = { 1.0, 0.91, 0.63 };     // bloom: half white, half gold
    double t = look->time > -1e6f && look->time < 1e6f ? look->time : 0, lv = limit(look->level), bass = limit(look->bass);
    double voice = limit(look->voice), peak = limit(look->peak), power = limit(look->power), flip = limit(look->flip);
    double box = limit(look->box), scale = mix(1, 0.68, box), side = f->side * scale, u = side * f->units, c[3];
    f->to = to;
    f->pitch = pitch_bytes;
    f->spectrum = look->spectrum;
    f->power = power > 0.001 ? power : 0;
    f->kind = box <= 0 ? PORTHOLE : box >= 1 ? VOICEBOX : BETWEEN;
    f->box = (int32_t)(box * 512 + 0.5);
    shape(f, scale, box);

    f->push = (int32_t)((0.26 + 0.50 * voice + 0.12 * lv) * 0.14 * 65536);
    for (int k = 0; k < 3; k++) {
        f->speed[k] = (uint32_t)((2.2 + k * 2.3) / TAU * 65536 + 0.5);
        f->aim_x[k] = turns(t * 0.55 + k * 1.7);
        f->aim_y[k] = turns(-t * 0.48 + k * 1.1 + TAU / 4);
    }
    f->brush_x = (uint32_t)(20 / TAU * 65536 + 0.5);
    f->brush_y = (uint32_t)(9 / TAU * 65536 + 0.5);
    f->brush_at = turns(t * 0.15);
    f->stroke_at = turns(-t * 1.1) >> 16;
    f->bend[0] = (int32_t)(5 / TAU * 65536 * cos(t * 0.2));
    f->bend[1] = (int32_t)(5 / TAU * 65536 * sin(t * 0.2));
    f->turn[0] = (int32_t)(32767 * cos(t * 0.3));
    f->turn[1] = (int32_t)(32767 * sin(t * 0.3));

    double drive = lv > bass ? lv : bass, dc = drive / (0.6 + drive), gate = 0.18 + 1.05 * voice + 0.9 * power;
    for (int k = 0; k < 3; k++) c[k] = mix(cyan[k], gold[k], 0.35 + 0.5 * dc);
    f->light[CORE] = pack(c, (0.30 + 0.9 * dc) * 1024);
    f->light[SPOT] = pack(gold, (0.40 + 0.8 * dc) * 1024);
    f->light[BLOOM] = pack(flush, peak * peak * 0.6 * 1024);
    f->light[RAYS] = pack(gold, (0.06 + 0.10 * (0.5 + 0.5 * sin(t * 0.6)) + 0.20 * voice) * 256);
    f->warm = f->power > 0 ? pack(gold, 0.12 * power * FULL) : 0;
    f->shock = pack(burst, (1 - power) * power * 3 * 255);
    gauss(f, CORE, 26 - 10 * dc, side);
    rgb crest = (rgb)((0.35 + 0.6 * lv) * 512 + 0.5), fleck = (rgb)((0.22 + 0.7 * voice) * 512 + 0.5);
    for (int i = 0; i < SKIES; i++) {
        const rgb *part = f->parts[i];
        f->sky[i] = part[0] + PART(part[1] * crest + ALL(256), 9) + PART(part[2] * fleck + ALL(256), 9);
    }

    f->longest = (uint32_t)(mix(0.20, 0.32, box) * (1 + 0.55 * power) * u * 32768 / 32512);
    f->gate = (uint32_t)(gate * 1024 * 32768 / 32512);
    f->bar_in = (rgb)((1 - flip) * gate * 256 + 0.5);
    f->bar_out = (rgb)(flip * gate * 256 + 0.5);
    f->tip_side = (int32_t)((1 - 2 * flip) * 32768);
    f->rim_at = (int32_t)((RIM + 0.006 * sin(t * 1.3)) * u + 0.5);
    f->rim_amount = 0.40 + 0.10 * sin(t * 1.3) + 0.55 * voice;
    f->glint = 0.5 + 0.6 * voice;
    f->rim_phase[0] = turns(-t * 1.6);
    f->rim_phase[1] = turns(t * 0.7);
    f->rim_phase[2] = turns(-t * 0.9);
    f->flame_phase[0] = turns(t * 9);
    f->flame_phase[1] = turns(-t * 6.5 + 1.3);
    f->flame_phase[2] = turns(-t * 14);
    f->shock_at = (int32_t)((RIM + 0.28 * power) * u + 0.5);
    f->flame_end = (int32_t)((RIM + 0.35 * power + 0.002) * u);

    double swell = limit(lv > voice * 0.4 ? lv : voice * 0.4), phase = t * 0.45 - floor(t * 0.45);
    double breath = limit(look->breath), end = (0.5 + 0.03 * breath) / scale;
    f->aura_end = (uint32_t)(end * u + 0.5);
    f->aura = (uint32_t)((0.08 + 0.32 * swell + 0.14 * breath) / ((end - 0.3) * u) * 4096 * 65536);
    f->ripple_at = (int32_t)(0.5 * mix(0.8 * scale, 1, phase) / scale * u + 0.5);
    f->ripple_half = (int32_t)((0.5 * (1 + 3 * swell * (1 - phase)) * f->side / 340 + 0.5) * f->units + 0.5);
    f->ripple = (int32_t)((1 - limit(look->rest)) * (1 - phase) * (0.08 + 0.5 * swell) * 512 * 512 / f->units);
}

int flow_pieces(const struct flow *f, int step)
{
    return step == 0 ? 16 : step == 2 ? (f->height + BAND - 1) / BAND : f->cell == 1 ? 1 : 3 + (f->height - 1) / f->cell;
}

static void copy(const uint32_t *from, uint32_t *to, int n)    // to slow memory: in few and wide steps, from left to right, and no memcpy
{
    typedef uint64_t wide __attribute__((vector_size(16)));
    volatile uint32_t *t = to;
    for (; n && ((uintptr_t)t & 15); n--) *t++ = *from++;
    for (; n >= 4; n -= 4, t += 4, from += 4) {
        wide v;
        __builtin_memcpy(&v, from, 16);
        *(volatile wide *)t = v;
    }
    while (n--) *t++ = *from++;
}

void flow_piece(struct flow *f, int step, int piece)
{
    int i = 0, y0 = piece * BAND, y1 = y0 + BAND < f->height ? y0 + BAND : f->height;
    size_t line = (size_t)f->groups * KNOT;
    if (step == 0) angles(f, piece);
    if (step == 1 && !piece) sectors(f);
    if (step == 0 || (step == 1 && !piece)) return;
    while (__atomic_exchange_n(&f->hand[i]->busy, 1, __ATOMIC_ACQUIRE)) i = (i + 1) % FLOW_HANDS;
    struct hand *h = f->hand[i];
    if (step == 1) grid_row(f, h, piece - 1);
    else {
        band(f, h, y0, y1);
        if (f->over) f->over(f->context, h->rows, line * 4, f->width, y0, y1);
        for (int y = y0; y < y1; y++) copy(h->rows + (size_t)(y - y0) * line, (uint32_t *)((char *)f->to + (size_t)y * f->pitch), f->width);
    }
    __atomic_store_n(&h->busy, 0, __ATOMIC_RELEASE);
}

void flow_one(struct flow *f, const struct flow_look *look, uint32_t *to, size_t pitch_bytes)
{
    flow_frame(f, look, to, pitch_bytes);
    for (int step = 0; step < FLOW_STEPS; step++)
        for (int piece = 0; piece < flow_pieces(f, step); piece++) flow_piece(f, step, piece);
}

// ---- which loop for the dots, see loops.h

enum { TRIED = 160 };                                          // blocks: rows of 1280 pixels
struct trial { rgb ink[TRIED * KNOT], dots[DOTS + 8]; uint32_t rows[2][BAND][TRIED * KNOT]; };
size_t flow_race_size(void) { return sizeof(struct trial); }

static void try_dots(void *context, int which)                 // three pieces of a picture
{
    struct trial *t = context;
    for (int i = 0; i < 3; i++)
        for (int y = 0; y < BAND; y++)
            if (which) dots_quick(t->ink, t->dots, t->rows[1][y], y, TRIED);
            else dots_plain(t->ink, t->dots, t->rows[0][y], y, 0, TRIED);
}

void flow_race(struct race *r, void *room, race_clock *clock)
{
    struct trial *t = room;
    uint32_t dice = 1;
    for (int i = 0; i < TRIED * KNOT; i++) {
        uint32_t c[3];
        for (int k = 0; k < 3; k++) dice = dice * 1664525 + 1013904223, c[k] = (dice >> 16) % (FULL + 1);
        t->ink[i] = RGB(c[0], c[1], c[2]);
    }
    make_dots(t->dots, 1);
    r->name = "dots";
    race(r, 2, try_dots, t, clock);
    way = race_won(r, !__builtin_memcmp(t->rows[0], t->rows[1], sizeof t->rows[0]), false);
}
