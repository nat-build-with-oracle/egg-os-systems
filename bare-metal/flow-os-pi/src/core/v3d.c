#include "v3d.h"
#include <string.h>

_Static_assert(offsetof(struct v3d_work, states) % 16 == 0 && offsetof(struct v3d_work, record) % 16 == 0 && offsetof(struct v3d_work, shader) % 8 == 0,
               "the hardware leaves out the lowest bits of these addresses");

// ---- a list: records without gaps, each begins with its number (section 9 of the guide). The lowest byte of a value comes first

struct list { uint8_t *at; };

static void b1(struct list *l, unsigned v) { *l->at++ = (uint8_t)v; }
static void b2(struct list *l, unsigned v) { b1(l, v), b1(l, v >> 8); }
static void b4(struct list *l, uint32_t v) { b2(l, v), b2(l, v >> 16); }
static void number(struct list *l, float v) { uint32_t u; memcpy(&u, &v, 4); b4(l, u); }

enum {
    FLUSH = 4, START_BINNING = 6, SUB_LIST = 17, STORE = 24, STORE_LAST = 25, STORE_GENERAL = 28, CORNERS = 33, SHADER = 65, SWITCHES = 96, WINDOW = 102,
    CENTRE = 103, SCALE = 105, BINNING = 112, RENDERING = 113, CLEAR = 114, TILE = 115,
};

int v3d_tiles(const struct v3d_page *p)
{
    if (p->w < 64 || p->h < 64 || p->w > 2048 || p->h > 2048 || p->w % 16) return 0;
    int n = (p->w + V3D_TILE - 1) / V3D_TILE * ((p->h + V3D_TILE - 1) / V3D_TILE);
    return n <= V3D_MOST ? n : 0;
}

// The list that makes the picture, tile after tile. lists: where the tiles have their own ones, 32 bytes for the beginning of each; 0: there are none
static size_t rendering(struct v3d_work *w, const struct v3d_page *p, uint32_t colour, uint32_t lists)
{
    struct list l = { w->rendering };
    if (!v3d_tiles(p)) return 0;
    b1(&l, CLEAR), b4(&l, colour), b4(&l, colour), b4(&l, 0), b1(&l, 0);           // the colour twice, depth and mask, stencil
    b1(&l, RENDERING), b4(&l, p->at), b2(&l, p->w), b2(&l, p->h), b2(&l, 1 << 2);  // no gaps, 8 bits for each colour
    b1(&l, TILE), b1(&l, 0), b1(&l, 0);                        // storing a tile also clears the buffer for the next one. For the first one: store
    b1(&l, STORE_GENERAL), b2(&l, 0), b4(&l, 0);               // nothing, nowhere
    const int across = (p->w + V3D_TILE - 1) / V3D_TILE, n = v3d_tiles(p);
    for (int i = 0; i < n; i++) {
        b1(&l, TILE), b1(&l, i % across), b1(&l, i / across);
        if (lists) b1(&l, SUB_LIST), b4(&l, lists + 32 * (uint32_t)i);
        b1(&l, i < n - 1 ? STORE : STORE_LAST);
    }
    return (size_t)(l.at - w->rendering);
}

size_t v3d_fill(struct v3d_work *w, const struct v3d_page *p, uint32_t colour)
{
    return rendering(w, p, colour, 0);
}

// ---- the triangle: one corner at the top in the middle, two at the bottom. Red goes from left to right, green from top to bottom, blue is
// what red leaves

static int margin(const struct v3d_page *p) { return p->h / 8; }

// Each instruction has two halves, the lower one first. u and v are the numbers of the corners. The hardware has them half done for each
// pixel: they want to be multiplied with W, which is in register a15, and r5, which comes with them, has to be added
static const uint32_t shader[] = {
    0x203e303e, 0x100049e0,                                    // r0 = u * a15
    0x213e317e, 0x10024821,                                    // r0 = r0 + r5;  r1 = v * a15
    0x019e7340, 0x10020867,                                    // r1 = r1 + r5
    0x029e0e00, 0xd00208a7,                                    // r2 = 1 - r0
    0xff000000, 0xe00208e7,                                    // r3 = 0xff000000
    0x209e0007, 0xd16049e3,                                    // r3, bits 16 to 23 = r0 * 1, from 0..1 to 0..255
    0x209e000f, 0xd15049e3,                                    // r3, bits 8 to 15 = r1 * 1
    0x209e0017, 0xd14049e3,                                    // r3, bits 0 to 7 = r2 * 1
    0x159e76c0, 0x50020ba7,                                    // the pixel = r3. The next one at this place may come
    0x009e7000, 0x300009e7,                                    // the end, after two more
    0x009e7000, 0x100009e7,
    0x009e7000, 0x100009e7,
};

static void corner(float to[5], const struct v3d_page *p, int x, int y, float u, float v)
{
    const int16_t place[2] = { (int16_t)((x - p->w / 2) * 16), (int16_t)((y - p->h / 2) * 16) };       // from the centre, in 1/16
    memcpy(to, place, 4);
    to[1] = 0.5f, to[2] = 1, to[3] = u, to[4] = v;
}

size_t v3d_triangle(struct v3d_work *w, uint32_t at, const struct v3d_page *p, uint32_t around, size_t *binning)
{
    #define BUS(part) (at + (uint32_t)offsetof(struct v3d_work, part))
    if (!v3d_tiles(p)) return 0;
    const int m = margin(p);
    memcpy(w->shader, shader, sizeof shader);
    memset(w->nothing, 0, sizeof w->nothing);
    corner(w->corners[0], p, p->w / 2, m, 0.5f, 0);
    corner(w->corners[1], p, m, p->h - m, 0, 1);
    corner(w->corners[2], p, p->w - m, p->h - m, 1, 1);
    w->record[0] = 1 | sizeof w->corners[0] << 8 | 2u << 24;   // one thread, bytes of a corner, two numbers that change
    w->record[1] = BUS(shader), w->record[2] = BUS(nothing), w->record[3] = BUS(corners);

    struct list l = { w->binning };                            // the list that finds out which tiles the triangle touches
    b1(&l, BINNING), b4(&l, BUS(pool)), b4(&l, V3D_POOL), b4(&l, BUS(states));
    b1(&l, (p->w + V3D_TILE - 1) / V3D_TILE), b1(&l, (p->h + V3D_TILE - 1) / V3D_TILE);
    b1(&l, 1 << 2);                                            // the hardware clears the states by itself. Blocks of 32 bytes
    b1(&l, START_BINNING);
    b1(&l, WINDOW), b2(&l, 0), b2(&l, 0), b2(&l, p->w), b2(&l, p->h);
    b1(&l, SWITCHES), b1(&l, 3), b1(&l, 7 << 4), b1(&l, 0);    // both sides of a triangle count, and any depth
    b1(&l, CENTRE), b2(&l, (unsigned)p->w / 2 * 16), b2(&l, (unsigned)p->h / 2 * 16);
    b1(&l, SCALE), number(&l, (float)p->w / 2 * 16), number(&l, (float)p->h / 2 * 16);
    b1(&l, SHADER), b4(&l, BUS(record));
    b1(&l, CORNERS), b1(&l, 4), b4(&l, 3), b4(&l, 0);          // triangles: three corners, from the first one on
    b1(&l, FLUSH);
    *binning = (size_t)(l.at - w->binning);
    return rendering(w, p, around, BUS(pool));
}

// ---- were they drawn?

unsigned v3d_fill_wrong(const uint32_t *page, const struct v3d_page *p, uint32_t colour, int y0, int y1)
{
    unsigned wrong = 0;
    for (const uint32_t *px = page + (size_t)y0 * p->w, *end = page + (size_t)y1 * p->w; px < end; px++) wrong += *px != colour;
    return wrong;
}

static int far(uint32_t a, uint32_t b)                         // the largest difference of a colour
{
    int most = 0;
    for (int i = 0; i < 32; i += 8) {
        int d = (int)(a >> i & 255) - (int)(b >> i & 255);
        if (d < 0) d = -d;
        if (d > most) most = d;
    }
    return most;
}

unsigned v3d_triangle_wrong(const uint32_t *page, const struct v3d_page *p, uint32_t around, int y0, int y1)
{
    const float m = (float)margin(p), half = (float)(p->w / 2), high = (float)p->h - 2 * m, wide = (float)p->w - 2 * m;
    unsigned wrong = 0;
    for (int y = y0; y < y1; y++) {
        const float down = ((float)y + 0.5f - m) / high, reach = down * (half - m);                    // how far it goes to both sides in this row
        for (int x = 0; x < p->w; x++) {
            const uint32_t px = page[(size_t)y * p->w + x];
            const float across = (float)x + 0.5f - half, side = across < 0 ? -across : across;
            const float in = reach - side, rows = (down < 0.5f ? down : 1 - down) * high;              // pixels from the sides, and from top or bottom
            uint32_t want = around;
            if (in > -1 && rows > -1) {
                float u = ((float)x + 0.5f - m) / wide, v = down;
                u = u < 0 ? 0 : u > 1 ? 1 : u, v = v < 0 ? 0 : v > 1 ? 1 : v;
                want = 0xff000000 | (uint32_t)(u * 255 + 0.5f) << 16 | (uint32_t)(v * 255 + 0.5f) << 8 | (uint32_t)((1 - u) * 255 + 0.5f);
                if ((in < 1 || rows < 1) && px == around) continue;                                    // at the very edge both are right
            }
            wrong += far(px, want) > (want == around ? 0 : 2);
        }
    }
    return wrong;
}
