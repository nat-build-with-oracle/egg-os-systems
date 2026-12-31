// See orb3d.h. G: Broadcom's "VideoCore IV 3D Architecture Reference Guide" (VideoCoreIV-AG100-R), with the page. The order of the records is that of flow-os-pi/src/core/v3d.c
#include "orb3d.h"
#include "orb3d-code.h"
#include <math.h>
#include <string.h>

const struct orb3d_size orb3d_sizes[ORB3D_SIZES] = { { 768, 432 }, { 640, 360 }, { 480, 270 } };

enum { TILE_SIDE = 64, CORNERS = 6, BARS = 96, ANGLES = 1024, BARS_BYTES = 768, TONGUES_BYTES = 8192 };
// Inside the page of the records: nine records, six rectangles (page and sky of each size), nine lists of the binner. In that of the numbers: one part for each program
enum { RECTANGLES = 0x100, RECTANGLE = 0x50, BINNERS = 0x400, BINNER = 0x40, BINNER_BYTES = 62, STREAM = 0x400, SECOND = 0x800 };

_Static_assert(sizeof(struct orb3d_values) % 4 == 0 && sizeof(struct orb3d_values) / 4 == 64, "only floats, no gaps: orb3d-code.h counts in them");
_Static_assert(RECTANGLE >= CORNERS * 12 && RECTANGLES + 2 * ORB3D_SIZES * RECTANGLE <= BINNERS && BINNERS + ORB3D_SIZES * ORB3D_PROGRAMS * BINNER <= 0x1000, "one page is enough");

// ---- a list: records without gaps, each begins with its number (G p. 66). The lowest byte of a value comes first

struct list { uint8_t *at; };

static void b1(struct list *l, unsigned v) { *l->at++ = (uint8_t)v; }
static void b2(struct list *l, unsigned v) { b1(l, v), b1(l, v >> 8); }
static void b4(struct list *l, uint32_t v) { b2(l, v), b2(l, v >> 16); }
static void number(struct list *l, float v) { uint32_t u; memcpy(&u, &v, 4); b4(l, u); }

enum {
    FLUSH = 4, START_BINNING = 6, SUB_LIST = 17, STORE = 24, STORE_LAST = 25, STORE_GENERAL = 28, VERTICES = 33, KIND = 56, SHADER = 65, SWITCHES = 96, WINDOW = 102,
    CENTRE = 103, SCALE = 105, BINNING = 112, RENDERING = 113, CLEAR = 114, TILE = 115,
};

static struct orb3d_size target(int size, int p)
{
    const struct orb3d_size s = orb3d_sizes[size];
    return p == ORB3D_SKY ? (struct orb3d_size){ s.w / 2, s.h / 2 } : s;
}

static int tiles(int pixels) { return (pixels + TILE_SIDE - 1) / TILE_SIDE; }
static uint32_t pool(int size, int p) { return ORB3D_POOL * (uint32_t)(size * ORB3D_PROGRAMS + p); }
static uint32_t record(int size, int p) { return ORB3D_RECORDS_AT + 16 * (uint32_t)(size * ORB3D_PROGRAMS + p); }
static uint32_t rectangle(int size, int p) { return ORB3D_RECORDS_AT + RECTANGLES + RECTANGLE * (uint32_t)(size * 2 + (p != ORB3D_SKY)); }
static uint32_t binner(int size, int p) { return ORB3D_RECORDS_AT + BINNERS + BINNER * (uint32_t)(size * ORB3D_PROGRAMS + p); }
static uint32_t stream(int p) { return ORB3D_NUMBERS_AT + STREAM * (uint32_t)p; }

static uint32_t words(int p)                    // each program begins at a multiple of 64
{
    uint32_t at = ORB3D_WORDS_AT;
    for (int i = 0; i < p; i++) at += ((uint32_t)orb3d_code[i].words * 8 + 63) & ~63u;
    return at;
}

// ---- once: what stays the same for every picture

// The list that finds out which tiles the rectangle touches: all. BINNER_BYTES long
static void write_binner(struct orb3d *o, int size, int p)
{
    const struct orb3d_size s = target(size, p);
    struct list l = { o->block + binner(size, p) };
    b1(&l, BINNING), b4(&l, o->at + pool(size, p)), b4(&l, ORB3D_POOL), b4(&l, o->at + ORB3D_STATES_AT), b1(&l, (unsigned)tiles(s.w)), b1(&l, (unsigned)tiles(s.h));
    b1(&l, 1 << 2);                                            // the chip clears the states by itself. Blocks of 32 bytes
    b1(&l, START_BINNING);
    b1(&l, KIND), b1(&l, 1 << 4 | 2);                          // the lists of the tiles hold triangles, by numbers of 16 bits. Mesa says it in each list, too
    b1(&l, WINDOW), b2(&l, 0), b2(&l, 0), b2(&l, (unsigned)s.w), b2(&l, (unsigned)s.h);
    b1(&l, SWITCHES), b1(&l, 3), b1(&l, 7 << 4), b1(&l, 0);    // both sides of a triangle count, and any depth
    b1(&l, CENTRE), b2(&l, (unsigned)s.w * 8), b2(&l, (unsigned)s.h * 8);                    // in 1/16 of a pixel, so a height of 135 has a middle, too
    b1(&l, SCALE), number(&l, (float)s.w * 8), number(&l, (float)s.h * 8);
    b1(&l, SHADER), b4(&l, o->at + record(size, p));
    b1(&l, VERTICES), b1(&l, 4), b4(&l, CORNERS), b4(&l, 0);   // triangles: six corners, from the first one on
    b1(&l, FLUSH);                                             // no semaphore: the tiles are drawn again and again, and a wait for a binner would stand for ever at the second picture
}

static void write_rectangle(uint8_t *to, struct orb3d_size s)
{
    static const signed char corner[CORNERS][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { -1, 1 }, { 1, -1 }, { 1, 1 } };
    struct list l = { to };
    for (int i = 0; i < CORNERS; i++)                          // from the middle, in 1/16 of a pixel; depth; 1 / W (G p. 81)
        b2(&l, (unsigned)(corner[i][0] * s.w * 8)), b2(&l, (unsigned)(corner[i][1] * s.h * 8)), number(&l, 0.5f), number(&l, 1);
}

void orb3d_start(struct orb3d *o, void *block, uint32_t at)
{
    o->block = block, o->at = at;
    memset(o->block, 0, ORB3D_BLOCK);
    for (int p = 0; p < ORB3D_PROGRAMS; p++) memcpy(o->block + words(p), orb3d_code[p].word, (size_t)orb3d_code[p].words * 8);
    for (int size = 0; size < ORB3D_SIZES; size++) {
        write_rectangle(o->block + rectangle(size, ORB3D_SKY), target(size, ORB3D_SKY)), write_rectangle(o->block + rectangle(size, ORB3D_TOP), target(size, ORB3D_TOP));
        for (int p = 0; p < ORB3D_PROGRAMS; p++) {
            struct list l = { o->block + record(size, p) };
            b1(&l, 1), b1(&l, 12), b1(&l, 0), b1(&l, 0);       // one thread; bytes of a corner; numbers: not used by the chip; none that changes from corner to corner (G p. 80)
            b4(&l, at + words(p)), b4(&l, at + stream(p)), b4(&l, at + rectangle(size, p));
            write_binner(o, size, p);
        }
    }
    for (uint32_t i = 0; i < ORB3D_GUARD; i += 4) {
        struct list l = { o->block + ORB3D_GUARD_AT + i }, m = { o->block + ORB3D_GUARD2_AT + i };
        b4(&l, ORB3D_WHOLE), b4(&m, ORB3D_WHOLE);
    }
    for (int i = 0; i < ANGLES; i++) {
        const double a = (i + 0.5) * 2 * 3.14159265358979323846 / (double)ANGLES;
        static const int times[3] = { 7, 13, 23 };
        for (int k = 0; k < 3; k++) o->angle[i][2 * k] = (float)sin(a * times[k]), o->angle[i][2 * k + 1] = (float)cos(a * times[k]);
        o->angle[i][6] = (float)(0.55 + 0.65 * (0.5 + 0.5 * sin(a)));                        // flames stand higher at the top
    }
}

struct orb3d_list orb3d_binning(struct orb3d *o, int size, enum orb3d_program p)
{
    memset(o->block + ORB3D_STATES_AT, 0, ORB3D_STATES);       // Linux does this before each binning
    const uint32_t from = o->at + binner(size, (int)p);
    return (struct orb3d_list){ from, from + BINNER_BYTES };
}

// ---- for each picture: the numbers. What every pixel would work out the same way is done here

static float limit(float x) { return x > 0 ? x < 1 ? x : 1 : 0; }                            // also for what is no number
static float mix(float a, float b, float x) { return a + (b - a) * x; }
static float around(double radians) { return (float)fmod(radians, 2 * 3.14159265358979323846); }              // the chip counts in 24 bits: large angles would jump

static void wave(float to[2], double radians) { to[0] = (float)sin(radians), to[1] = (float)cos(radians); }

void orb3d_values(struct orb3d_values v[2], const struct flow_look *l, int size, bool grey)
{
    static const float gold[3] = { 1, 0.82f, 0.26f }, cyan[3] = { 0.32f, 0.72f, 1 }, white_gold[3] = { 1, 0.94f, 0.65f };
    static const float bell = -1.44269504f;                    // e^-x = 2^(bell x): the chip has powers of two
    const struct orb3d_size page = orb3d_sizes[size];
    const double t = l->time > -1e6f && l->time < 1e6f ? l->time : 0;
    const float level = limit(l->level), voice = limit(l->voice), peak = limit(l->peak), bass = limit(l->bass), power = limit(l->power);
    const float drive = level > bass ? level : bass, dc = drive / (0.6f + drive), sway = (float)sin(t * 1.3);
    const float least = (float)(page.w < page.h ? page.w : page.h), side = least * (1 - 0.5f * limit(2 * l->smaller));
    const float soft = fminf(fmaxf(92 / least, 0.10f), 0.32f); // the sides of a bar: as sharp as pixels allow
    struct orb3d_values *const s = &v[0];
    memset(v, 0, 2 * sizeof *v);
    for (int i = 0; i < 3; i++) s->across[i] = around(t * 0.55 + 1.7 * i), s->down[i] = around(-t * 0.48 + 1.1 * i + 1.57079632679);          // + a quarter turn: a cosine
    s->push = 0.14f * (0.26f + 0.50f * voice + 0.12f * level);
    wave(s->slow, t * 0.2), wave(s->ray, t * 0.3), wave(s->five, t * 1.6), wave(s->two, t * 0.7), wave(s->one, t * 0.9);
    s->same[0] = around(t * 1.1), s->same[1] = around(t * 0.15);
    s->fall[0] = bell * (26 - 10 * dc), s->fall[1] = bell * 90, s->fall[2] = bell * 12;
    for (int c = 0; c < 3; c++) {
        s->c_crest[c] = cyan[c] * (0.35f + 0.6f * level), s->c_spark[c] = gold[c] * (0.22f + 0.7f * voice);
        s->c_glow[c] = mix(cyan[c], gold[c], 0.35f + 0.5f * dc) * (0.30f + 0.9f * dc), s->c_flush[c] = mix(1, gold[c], 0.5f) * peak * peak * 0.6f;
        s->c_add[c] = gold[c] * 0.12f * power, s->c_rim[c] = gold[c] * (0.40f + 0.10f * sway + 0.55f * voice), s->c_shine[c] = white_gold[c] * (0.5f + 0.6f * voice);
    }
    s->c_spot = 0.40f + 0.8f * dc, s->f_rays = 0.06f + 0.10f * (0.5f + 0.5f * (float)sin(t * 0.6)) + 0.20f * voice;
    s->bar4[0] = 0.20f * (1 - 0.9f * limit(l->shorter)) * (1 + 0.55f * power), s->bar4[1] = 0.18f + 1.05f * voice + 0.9f * power;
    s->bar4[2] = 55 * (0.40f + 0.006f * sway), s->bar4[3] = 3 * (1 - power) * power;
    s->soft_from = (0.44f + soft / 2) / soft, s->soft_by = -1 / soft, s->colour = grey ? 0 : 1;
    s->fire[0] = power, s->fire[1] = 1 / (0.36f * fmaxf(power, 1e-3f)), s->fire[2] = 0.40f + 0.28f * power, s->fire[3] = 1.4f * power;
    v[1] = v[0];
    for (int i = 0; i < 2; i++) {                              // both passes see the same place, only their pixels differ. Half a pixel more: gl_FragCoord of the chip counts whole ones
        const float w = (float)page.w / (i ? 1 : 2), h = (float)page.h / (i ? 1 : 2), x = (float)page.w / side, y = (float)page.h / side;
        const float view[4] = { x / w, -y / h, -0.5f * x + 0.5f * x / w, 0.5f * y - 0.5f * y / h }, texel[4] = { 1 / w, 1 / h, 0.5f / w, 0.5f / h };
        memcpy(v[i].view, view, sizeof view), memcpy(v[i].texel, texel, sizeof texel);
    }
}

// Small textures lie in blocks of 64 bytes, one after the other (LT-format, G p. 105). Of each block only the first row is used
static void write_bars(uint8_t *to, const unsigned char *spectrum)
{
    for (int k = 0; k < BARS; k++) {                           // a bar is as loud as its middle. The table begins at half a turn
        const float turn = ((float)k + 0.5f) / (float)BARS + 0.25f, p = turn - floorf(turn), at = fminf(fmaxf(p * p, 0.003f), 0.997f) * 256 - 0.5f;
        const int i = (int)at;                                 // at >= 0.268
        const float a = spectrum[i], b = spectrum[i < 255 ? i + 1 : 255];
        to[64 * (k / 8) + k % 8] = (uint8_t)(mix(a, b, at - (float)i) + 0.5f);
    }
}

static void write_tongues(uint8_t *to, float angle[ANGLES][7], double t)               // two bytes for each angle: how far a flame reaches, of 0.36, and how strong it is, of 1.4
{
    float a[2], b[2], c[2];
    wave(a, t * 9), wave(b, 1.3 - t * 6.5), wave(c, -t * 14);
    for (int i = 0; i < ANGLES; i++) {
        const float *const s = angle[i];                       // sin(x + y) out of the sines and cosines of both
        const float n = 0.5f + 0.5f * (s[0] * a[1] + s[1] * a[0]) * (s[2] * b[1] + s[3] * b[0]), n2 = 0.5f + 0.5f * (s[4] * c[1] + s[5] * c[0]);
        uint8_t *const o = to + 64 * (i / 8) + 2 * (i % 8);
        o[0] = (uint8_t)((0.07f + 0.17f * n + 0.05f * n2) * s[6] / 0.36f * 255 + 0.5f), o[1] = (uint8_t)((0.9f + 0.5f * n2) / 1.4f * 255 + 0.5f);
    }
}

// One word for each time the program asks, in the order in which it does. -> its bytes
static uint32_t write_numbers(struct orb3d *o, int p, const struct orb3d_values *v, struct orb3d_size sky)
{
    const struct orb3d_code *const c = &orb3d_code[p];
    uint8_t *const to = o->block + stream(p);
    memcpy(to, c->number, (size_t)c->numbers * 4);
    for (int i = 0; i < c->values; i++) memcpy(to + 4 * c->value[i][0], (const uint8_t *)v + 4 * c->value[i][1], 4);
    const uint32_t here = o->at + stream(p);
    for (int i = 0; i < c->heres; i++) memcpy(to + 4 * c->here[i], &here, 4);
    for (int i = 0; i < c->textures; i++) {
        static const uint32_t place[3] = { ORB3D_SKY_AT, ORB3D_BARS_AT, ORB3D_TONGUES_AT };
        const struct orb3d_texture *const x = &c->texture[i];
        const uint32_t p0 = (o->at + place[x->what]) | x->bits0, p1 = x->bits1 | (x->what ? 0 : (uint32_t)sky.h << 20 | (uint32_t)sky.w << 8);
        memcpy(to + 4 * x->p0, &p0, 4), memcpy(to + 4 * x->p1, &p1, 4);
    }
    return (uint32_t)c->numbers * 4;
}

// The list that makes the picture, tile after tile. at: where it goes in the block
static struct orb3d_list write_tiles(struct orb3d *o, uint32_t at, int size, int p, uint32_t to)
{
    const struct orb3d_size s = target(size, p);
    const int across = tiles(s.w), n = across * tiles(s.h);
    struct list l = { o->block + at };
    b1(&l, CLEAR), b4(&l, 0), b4(&l, 0), b4(&l, 0), b1(&l, 0); // the rectangle covers every pixel, so no colour of this is ever seen
    b1(&l, RENDERING), b4(&l, to), b2(&l, (unsigned)s.w), b2(&l, (unsigned)s.h), b2(&l, 1 << 2 | (p == ORB3D_SKY ? 1 << 6 : 0));       // 8 bits for each colour; the sky in T-format
    b1(&l, TILE), b1(&l, 0), b1(&l, 0);                        // storing a tile also clears the buffer for the next one. For the first one: store
    b1(&l, STORE_GENERAL), b2(&l, 0), b4(&l, 0);               // nothing, nowhere
    for (int i = 0; i < n; i++) {
        b1(&l, TILE), b1(&l, (unsigned)(i % across)), b1(&l, (unsigned)(i / across));
        b1(&l, SUB_LIST), b4(&l, o->at + pool(size, p) + 32 * (uint32_t)i);                  // what the binner wrote for this tile begins there
        b1(&l, i < n - 1 ? STORE : STORE_LAST);
    }
    return (struct orb3d_list){ o->at + at, o->at + (uint32_t)(l.at - o->block) };
}

struct orb3d_picture orb3d_picture(struct orb3d *o, const struct flow_look *l, int size, bool grey, uint32_t page)
{
    const int second = (int)orb3d_which(l);
    const struct orb3d_size sky = target(size, ORB3D_SKY);
    struct orb3d_values v[2];
    struct orb3d_picture r = { .cleans = 0 };
    orb3d_values(v, l, size, grey);
    write_numbers(o, ORB3D_SKY, &v[0], sky);
    const uint32_t numbers = stream(second) + write_numbers(o, second, &v[1], sky);
    r.sky = write_tiles(o, ORB3D_LISTS_AT, size, ORB3D_SKY, o->at + ORB3D_SKY_AT), r.top = write_tiles(o, ORB3D_LISTS_AT + SECOND, size, second, page);
    write_bars(o->block + ORB3D_BARS_AT, l->spectrum);
    #define CLEAN(from, length) (r.clean[r.cleans][0] = (from), r.clean[r.cleans++][1] = (length))
    CLEAN(ORB3D_NUMBERS_AT, numbers - ORB3D_NUMBERS_AT);
    CLEAN(ORB3D_LISTS_AT, r.top.end - o->at - ORB3D_LISTS_AT);
    CLEAN(ORB3D_BARS_AT, BARS_BYTES);
    if (second == ORB3D_FLAMES) write_tongues(o->block + ORB3D_TONGUES_AT, o->angle, l->time > -1e6f && l->time < 1e6f ? l->time : 0), CLEAN(ORB3D_TONGUES_AT, TONGUES_BYTES);
    #undef CLEAN
    return r;
}

// ---- afterwards

unsigned orb3d_guards(const struct orb3d *o)
{
    unsigned changed = 0;
    for (uint32_t i = 0; i < ORB3D_GUARD; i += 4)
        for (int k = 0; k < 2; k++) {
            uint32_t w;
            memcpy(&w, o->block + (k ? ORB3D_GUARD2_AT : ORB3D_GUARD_AT) + i, 4);
            changed += w != ORB3D_WHOLE;
        }
    return changed;
}

// T-format (G p. 105, 106): blocks of 4x4 pixels, 16 of them in a square of 16x16, four of those in a tile of 32x32. Every second row of tiles runs backwards,
// and the four squares in a tile have another order there
uint32_t orb3d_t(int x, int y, int w)
{
    static const unsigned char square[2][4] = { { 0, 3, 1, 2 }, { 2, 1, 3, 0 } };
    const int across = (w + 31) / 32, row = y / 32, back = row & 1, column = back ? across - 1 - x / 32 : x / 32;
    return (uint32_t)(4096 * (row * across + column) + 1024 * square[back][(y >> 4 & 1) * 2 + (x >> 4 & 1)] + 64 * ((y >> 2 & 3) * 4 + (x >> 2 & 3)) + 4 * ((y & 3) * 4 + (x & 3)));
}
