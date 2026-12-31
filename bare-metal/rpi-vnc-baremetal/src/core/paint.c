// Smooth shapes on the monitor: letters, icons, boxes with round corners, shadows, frosted glass, pictures. Whole numbers only.
#include "core.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

static uint32_t mix(uint32_t under, uint32_t over, int a)      // a: 0 to 256
{
    const uint32_t rb = ((under & 0xff00ff) * (256 - a) + (over & 0xff00ff) * a) >> 8 & 0xff00ff;
    return rb | (((under & 0xff00) * (256 - a) + (over & 0xff00) * a) >> 8 & 0xff00);
}

static uint32_t root(uint32_t n)
{
    uint32_t r = 0;
    for (uint32_t bit = 1u << 30; bit; bit >>= 2) {
        if (n >= r + bit) n -= r + bit, r = (r >> 1) + bit;
        else r >>= 1;
    }
    return r;
}

static struct rect on(const struct canvas *c, struct rect r)   // the part of it that is on the canvas
{
    const int x = most(r.x, 0), y = most(r.y, 0);
    r.w = most(least(r.x + r.w, c->w) - x, 0);
    r.h = most(least(r.y + r.h, c->h) - y, 0);
    r.x = x, r.y = y;
    return r;
}

// ---- outlines
// Each cell keeps how much the covered part changes there, in 1/65536 of a pixel; the sum from the left is what a pixel is covered.

struct mask { int w, h; int32_t *cell; };

static void across(struct mask *m, int row, int xa, int xb, int dy)                    // one piece of a line, inside of one row
{
    const int from = most(least(least(xa, xb), m->w * 256), 0), to = most(least(most(xa, xb), m->w * 256), 0);
    int32_t *cell = m->cell + (size_t)row * (m->w + 2);
    int done = 0;
    for (int x = from;;) {
        const int column = x >> 8, end = least((column + 1) * 256, to);
        const int upto = to == from ? dy * 256 : (int)((int64_t)dy * 256 * (end - from) / (to - from));
        const int part = upto - done, right = part / 256 * ((x + end) / 2 - column * 256);
        cell[column] += part - right;
        cell[column + 1] += right;
        done = upto;
        if (end >= to) return;
        x = end;
    }
}

static void edge(struct mask *m, int x0, int y0, int x1, int y1)                       // in 1/256 of a pixel
{
    const int sign = y0 < y1 ? 1 : -1;
    if (sign < 0) {
        int t = x0; x0 = x1, x1 = t;
        t = y0, y0 = y1, y1 = t;
    }
    for (int y = most(y0, 0), end = least(y1, m->h * 256); y < end;) {
        const int next = least((y | 255) + 1, end);
        const int64_t w = x1 - x0, h = y1 - y0;
        across(m, y >> 8, x0 + (int)(w * (y - y0) / h), x0 + (int)(w * (next - y0) / h), (next - y) * sign);
        y = next;
    }
}

static void outline(struct mask *m, const int16_t *p, int size, int left, int top)     // left, top: of the shape's origin in the mask, 1/256
{
#define X(i) (left + (int)((int64_t)(p[(i) * 2] >> 1) * size * 256 / 1000))
#define Y(i) (top + (int)((int64_t)p[(i) * 2 + 1] * size * 256 / 1000))
    const int steps = least(3 + size / 20, 24);
    for (int n; (n = *p++); p += n * 2) {
        int x = X(0), y = Y(0);
        for (int i = 1; i < n; i++) {
            if (!(p[i * 2] & 1)) edge(m, x, y, X(i), Y(i)), x = X(i), y = Y(i);
            else if (i + 1 < n) {
                const int64_t ax = x, ay = y, bx = X(i), by = Y(i), cx = X(i + 1), cy = Y(i + 1);
                for (int s = 1; s <= steps; s++) {
                    const int t = steps - s, all = steps * steps;
                    const int nx = (ax * t * t + 2 * bx * t * s + cx * s * s) / all, ny = (ay * t * t + 2 * by * t * s + cy * s * s) / all;
                    edge(m, x, y, nx, ny);
                    x = nx, y = ny;
                }
                i++;
            }
        }
        edge(m, x, y, X(0), Y(0));
    }
#undef X
#undef Y
}

static void bounds(const int16_t *p, int size, struct rect *r) // in pixels, around the origin
{
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    bool any = false;
    for (int n; (n = *p++); p += n * 2) {
        for (int i = 0; i < n; i++) {
            const int x = p[i * 2] >> 1, y = p[i * 2 + 1];
            x0 = any ? least(x0, x) : x, x1 = any ? most(x1, x) : x;
            y0 = any ? least(y0, y) : y, y1 = any ? most(y1, y) : y;
            any = true;
        }
    }
    r->x = x0 * size / 1000 - 2, r->y = y0 * size / 1000 - 2;
    r->w = x1 * size / 1000 + 3 - r->x, r->h = y1 * size / 1000 + 3 - r->y;
}

// Memory for one drawing, all 0. The heap of Circle never gives out a freed block above 512 KB again, and what moves is drawn 20 times a
// second: so it is one block that stays, and grows to the next power of two, which happens a few times at most.
static void *scratch(size_t bytes)
{
    static void *block;
    static size_t size;
#ifdef EXACT_SCRATCH
    size = 0;                                                  // test/all.sh: one of the exact size, to see one byte too far
#endif
    if (size < bytes) {
        size_t next = 65536;
        while (next < bytes) next *= 2;
#ifdef EXACT_SCRATCH
        next = bytes;
#endif
        free(block);
        block = malloc(next);
        size = block ? next : 0;
    }
    return block ? memset(block, 0, bytes) : NULL;
}

static void fill(struct canvas *c, const int16_t *points, int x, int y, int size, uint32_t color, int alpha)     // x: in 1/256 of a pixel
{
    if (!*points || size < 1 || size > 2000) return;
    struct rect r;
    bounds(points, size, &r);
    struct mask m = { r.w, r.h, scratch((size_t)(r.w + 2) * r.h * sizeof *m.cell) };
    if (!m.cell) return;
    const int column = x >> 8;
    outline(&m, points, size, (x & 255) - r.x * 256, -r.y * 256);
    for (int row = 0; row < m.h; row++) {
        const int to = y + r.y + row;
        if (to < 0 || to >= c->h) continue;
        uint32_t *px = c->px + (size_t)to * c->w;
        const int32_t *cell = m.cell + (size_t)row * (m.w + 2);
        for (int i = 0, sum = 0; i < m.w; i++) {
            sum += cell[i];
            const int covered = least((sum < 0 ? -sum : sum) >> 8, 256) * alpha >> 8, at = column + r.x + i;
            if (covered && at >= 0 && at < c->w) px[at] = mix(px[at], color, covered);
        }
    }
}

static void shape(struct canvas *c, int number, int x, int y, int size, uint32_t color, int alpha)
{
    fill(c, shape_points + shapes[number].at, x, y, size, color, alpha);
}

void paint_icon(struct canvas *c, enum icon icon, int x, int y, int size, uint32_t color, int alpha)
{
    shape(c, shape_icons + icon, x * 256, y, size, color, alpha);
}

void paint_pointer(struct canvas *c, int x, int y, int size)
{
    // As in shapes.c. The edge is the same arrow, a little larger on all sides
    static const int16_t arrow[] = { 7, 0, 0, 0, 844, 400, 667, 712, 1000, 1022, 933, 712, 600, 1244, 600, 0 };
    static const int16_t edge[] = { 7, -152, -178, -152, 1013, 348, 791, 636, 1098, 1226, 972, 948, 676, 1618, 676, 0 };
    fill(c, edge, x * 256, y, size, 0xffffff, 256);
    fill(c, arrow, x * 256, y, size, 0x111114, 256);
}

// ---- text: UTF-8. There is a "?" for each character that the font does not have, and for each byte that belongs to no character

static uint32_t next(const char **text)                        // takes the next character from a text that has one
{
    static const uint32_t smallest[] = { 0, 0x80, 0x800, 0x10000 };             // with 1, 2 or 3 more bytes; less is no UTF-8
    const uint8_t *t = (const uint8_t *)(*text)++;
    if (*t < 0x80) return *t;
    const int more = *t < 0xc0 || *t >= 0xf8 ? 0 : *t < 0xe0 ? 1 : *t < 0xf0 ? 2 : 3;
    uint32_t c = *t & 0x3f >> more;
    for (int i = 1; i <= more; i++) {
        if ((t[i] & 0xc0) != 0x80) return '?';                 // also at the end of the text
        c = c << 6 | (t[i] & 0x3f);
    }
    if (!more || c < smallest[more] || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) return '?';
    *text += more;
    return c;
}

static int letter(uint32_t character, bool bold)               // its shape
{
    int low = 0, high = letter_count[bold];
    while (low < high) {
        const int middle = (low + high) / 2;
        if (letters[bold][middle][0] < character) low = middle + 1;
        else high = middle;
    }
    if (low < letter_count[bold] && letters[bold][low][0] == character) return letters[bold][low][1];
    return character == '?' ? 0 : letter('?', bold);
}

int paint_width(const char *t, size_t n, int size, bool bold)  // of its first n bytes, in pixels, rounded up
{
    int64_t w = 0;
    for (const char *end = t + n; t < end && *t;) w += shapes[letter(next(&t), bold)].advance;
    w = (w * size + 999) / 1000;
    return w > 1000000 ? 1000000 : w;
}

int paint_text(struct canvas *c, int x, int y, int size, bool bold, uint32_t color, const char *t)     // y: of the line that letters stand on
{
    int64_t at = 0;
    while (*t) {
        const int s = letter(next(&t), bold), left = at * size * 256 / 1000;
        if (x + (left >> 8) >= c->w) break;
        shape(c, s, x * 256 + left, y, size, color, 256);
        at += shapes[s].advance;
    }
    return x + at * size / 1000;
}

// ---- boxes

static int outside(struct rect r, int radius, int x, int y)    // how far the middle of a pixel is from the box, in 1/16; inside: < 0
{
    const int px = x * 16 + 8, py = y * 16 + 8, k = radius * 16;
    const int qx = most(r.x * 16 + k - px, px - (r.x + r.w) * 16 + k), qy = most(r.y * 16 + k - py, py - (r.y + r.h) * 16 + k);
    if (qx <= 0 || qy <= 0) return most(qx, qy) - k;
    return (int)root((uint32_t)(qx * qx + qy * qy)) - k;
}

void paint_box(struct canvas *c, struct rect r, int radius, uint32_t top, uint32_t bottom, int alpha)
{
    radius = most(least(radius, least(r.w, r.h) / 2), 0);
    const struct rect p = on(c, r);
    for (int y = p.y; y < p.y + p.h; y++) {
        uint32_t *px = c->px + (size_t)y * c->w;
        const uint32_t color = mix(top, bottom, (y - r.y) * 256 / r.h);
        const bool corners = y < r.y + radius || y >= r.y + r.h - radius;
        for (int x = p.x; x < p.x + p.w; x++) {
            const bool corner = corners && (x < r.x + radius || x >= r.x + r.w - radius);
            const int covered = corner ? most(least(8 - outside(r, radius, x, y), 16), 0) : 16;
            if (covered) px[x] = mix(px[x], color, alpha * covered >> 4);
        }
    }
}

void paint_shadow(struct canvas *c, struct rect r, int radius, int width, int alpha)   // soft on both sides of the edge
{
    if (width < 1) return;
    const struct rect p = on(c, (struct rect){ r.x - width, r.y - width, r.w + 2 * width, r.h + 2 * width });
    const int64_t all = width * 32;
    const int deep = most(width, radius) + 1;                  // from here on inwards it has its full strength: most of a window
    for (int y = p.y; y < p.y + p.h; y++) {
        uint32_t *px = c->px + (size_t)y * c->w;
        const bool middle = y >= r.y + deep && y < r.y + r.h - deep;
        for (int x = p.x; x < p.x + p.w; x++) {
            if (middle && x >= r.x + deep && x < r.x + r.w - deep) {
                px[x] = mix(px[x], 0, alpha);
                continue;
            }
            const int64_t t = most(least(width * 16 - outside(r, radius, x, y), (int)all), 0);
            const int dark = t * t * (3 * all - 2 * t) * alpha / (all * all * all);
            if (dark) px[x] = mix(px[x], 0, dark);
        }
    }
}

static void smear(uint32_t *px, int step, int n, int radius, uint32_t *copy)           // the mean of 2 * radius + 1 pixels, for a row or column
{
    uint32_t r = 0, g = 0, b = 0;
    const uint32_t all = 2 * radius + 1;
    const uint64_t part = (1ull << 32) / all + 1;              // the same as "/ all", but a division takes long
    for (int i = 0; i < n; i++) copy[i] = px[(size_t)i * step];
#define AT(i) copy[most(least(i, n - 1), 0)]
#define ADD(op, p) r op (p) >> 16 & 255, g op (p) >> 8 & 255, b op (p) & 255
    for (int i = -radius; i <= radius; i++) ADD(+=, AT(i));
    for (int i = 0; i < n; i++) {
        px[(size_t)i * step] = (uint32_t)(r * part >> 32) << 16 | (uint32_t)(g * part >> 32) << 8 | (uint32_t)(b * part >> 32);
        ADD(+=, AT(i + radius + 1));
        ADD(-=, AT(i - radius));
    }
#undef ADD
#undef AT
}

static void ink(struct canvas *c, int x, int y, int w, int h, int high, const uint8_t *file, size_t n)
{
    // Makes darker what is there, as ink does. The file is "high" pixels high: smaller than that, each pixel is the mean of k x k, or lines get lost
    if (w < 1 || h < 1 || w > 2000 || h > 2000) return;
    const int k = h < high ? high / h : 1;
    struct canvas p = { malloc((size_t)w * k * h * k * sizeof *p.px), w * k, h * k };
    const struct rect r = on(c, (struct rect){ x, y, w, h });
    if (p.px && paint_picture(&p, file, n)) {
        for (int i = r.y; i < r.y + r.h; i++) {
            for (int at = r.x; at < r.x + r.w; at++) {
                uint32_t *px = &c->px[(size_t)i * c->w + at];
                unsigned sum = 0;
                for (int v = 0; v < k * k; v++) sum += p.px[(size_t)((i - y) * k + v / k) * p.w + (at - x) * k + v % k] & 255;
                *px = mix(0, *px, (int)((sum / (unsigned)(k * k) * 257 + 128) >> 8));
            }
        }
    }
    free(p.px);
}

void paint_cat(struct canvas *c, int x, int y, int high) { ink(c, x, y, high * 452 / 700, high, 700, cat, cat_size); }

void paint_badge(struct canvas *c, int x, int y, int size)
{
    paint_box(c, (struct rect){ x, y, size, size }, size * 23 / 100, 0xffffff, 0xffffff, 256);
    ink(c, x, y, size, size, 52, cat_head, cat_head_size);
}

void paint_glass(struct canvas *c, struct rect r, int radius, int blur, uint32_t color, int alpha)     // what is behind it shines through
{
    const struct rect p = on(c, r);
    if (!p.w || !p.h) return;
    uint32_t *sharp = scratch(((size_t)p.w * p.h + most(p.w, p.h)) * sizeof *sharp), *copy = sharp + (size_t)p.w * p.h;
    if (sharp) {
        uint32_t *first = c->px + (size_t)p.y * c->w + p.x;
        for (int y = 0; y < p.h; y++) memcpy(sharp + (size_t)y * p.w, first + (size_t)y * c->w, p.w * sizeof *sharp);
        for (int again = 0; blur && again < 2; again++) {
            for (int y = 0; y < p.h; y++) smear(first + (size_t)y * c->w, 1, p.w, blur, copy);
            for (int x = 0; x < p.w; x++) smear(first + x, c->w, p.h, blur, copy);
        }
        for (int y = 0; y < p.h; y++) {                        // the corners become sharp again
            for (int x = 0; x < p.w; x++) {
                if (x == radius && y >= radius && y < p.h - radius) x = most(p.w - radius, x);
                if (x >= p.w) break;
                const int covered = most(least(8 - outside(r, radius, p.x + x, p.y + y), 16), 0);
                uint32_t *px = first + (size_t)y * c->w + x;
                *px = mix(sharp[(size_t)y * p.w + x], *px, covered * 16);
            }
        }
    }
    paint_box(c, r, radius, color, color, alpha);
}

// ---- pictures: 4 bytes "ART1", width and height (2 bytes each, high one first), then a zlib stream: 3 bytes for each pixel, as the
// difference to the pixel above it. Made by tools/make-art.py

bool paint_picture(struct canvas *c, const uint8_t *file, size_t n)                    // fills the canvas; what does not fit is cut off
{
    if (n < 8 || memcmp(file, "ART1", 4)) return false;
    const int w = file[4] << 8 | file[5], h = file[6] << 8 | file[7];
    if (w < 2 || h < 2 || w > 4096 || h > 4096 || c->w < 1 || c->h < 1) return false;
    uint8_t *rows = calloc(2, (size_t)w * 3);                  // the last two of them
    z_stream z = { .next_in = (Bytef *)(file + 8), .avail_in = (uInt)(n - 8) };
    bool ok = rows && inflateInit(&z) == Z_OK;
    const bool wide = (int64_t)w * c->h > (int64_t)h * c->w;   // wider than the monitor: the height decides
    const int64_t step = wide ? (int64_t)h * 65536 / c->h : (int64_t)w * 65536 / c->w;
    const int64_t left = ((int64_t)w * 65536 - step * c->w) / 2, top = ((int64_t)h * 65536 - step * c->h) / 2;
    int have = -1;                                             // the number of the last row
    for (int y = 0; ok && y < c->h; y++) {
        int64_t sy = top + y * step + step / 2 - 32768;
        sy = sy < 0 ? 0 : sy > (int64_t)(h - 1) * 65536 - 1 ? (int64_t)(h - 1) * 65536 - 1 : sy;
        const int row = sy >> 16, fy = sy >> 8 & 255;
        while (ok && have < row + 1) {
            uint8_t *old = rows + (have & 1) * w * 3, *new = rows + (~have & 1) * w * 3;
            z.next_out = new, z.avail_out = (uInt)w * 3;
            const int e = inflate(&z, Z_SYNC_FLUSH);
            ok = !z.avail_out && (e == Z_OK || e == Z_STREAM_END);
            for (int i = 0; have >= 0 && i < w * 3; i++) new[i] += old[i];
            have++;
        }
        if (!ok) break;
        const uint8_t *a = rows + (row & 1) * w * 3, *b = rows + (~row & 1) * w * 3;
        uint32_t *px = c->px + (size_t)y * c->w;
        for (int x = 0; x < c->w; x++) {
            int64_t sx = left + x * step + step / 2 - 32768;
            sx = sx < 0 ? 0 : sx > (int64_t)(w - 1) * 65536 - 1 ? (int64_t)(w - 1) * 65536 - 1 : sx;
            const int i = (int)(sx >> 16) * 3, fx = sx >> 8 & 255;
            uint32_t p = 0;
            for (int k = 0; k < 3; k++) {
                const int up = a[i + k] * (256 - fx) + a[i + 3 + k] * fx, down = b[i + k] * (256 - fx) + b[i + 3 + k] * fx;
                p = p << 8 | (uint32_t)(up * (256 - fy) + down * fy + 32768) >> 16;
            }
            px[x] = p;
        }
    }
    inflateEnd(&z);
    free(rows);
    return ok;
}
