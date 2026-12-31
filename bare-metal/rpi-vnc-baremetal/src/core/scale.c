// Fits the remote picture into the monitor and keeps its shape. Bigger: linear interpolation. Smaller: every remote pixel
// counts, so that small text stays readable. Same size: a plain copy.
#include "core.h"
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

// ---- the tables: which remote pixels go into a pixel of the monitor, and how much each of them counts

// Each weight stands there four times, once for each byte of a pixel, and there are 2, 4, 8, 12 ... of them: the vector code
// takes them like that
static int group(int taps)
{
    return taps <= 2 ? 2 : (taps + 3) & ~3;
}

static uint8_t *weights(const struct axis *a, int i)
{
    return a->weight + (size_t)i * group(a->taps) * 4;
}

static int64_t share(int64_t far, int64_t reach)
{
    if (far < 0) far = -far;
    return far < reach ? reach - far : 0;
}

// Whole numbers only, so that every processor comes to the same picture. A remote pixel is 2 * dst units wide.
static bool axis_init(struct axis *a, int src, int dst)
{
    const int64_t pixel = 2 * (int64_t)dst, reach = 2 * (int64_t)(src > dst ? src : dst), most = (2 * reach + pixel - 1) / pixel;
    a->src = src;
    a->dst = dst;
    a->taps = most < src ? most : src;
    a->first = calloc(dst, sizeof *a->first);
    a->weight = calloc((size_t)dst * group(a->taps), 4);
    if (!a->first || !a->weight) return false;
    for (int i = 0; i < dst; i++) {
        const int64_t center = (2 * (int64_t)i + 1) * src - dst;             // of pixel i, from that of the first remote pixel
        int64_t first = center < reach ? 0 : (center - reach) / pixel + 1, all = 0, sum = 0;
        if (first > src - a->taps) first = src - a->taps;
        a->first[i] = first;
        for (int t = 0; t < a->taps; t++) all += share((first + t) * pixel - center, reach);
        for (int t = 0, before = 0; t < a->taps; t++) {        // rounds the sums: so all weights together are exactly 255
            sum += share((first + t) * pixel - center, reach);
            int now = (sum * 255 + all / 2) / all;
            memset(weights(a, i) + 4 * t, now - before, 4);
            before = now;
        }
    }
    return true;
}

bool scale_init(struct scale *s, int sw, int sh, int monitor_w, int monitor_h)
{
    scale_free(s);
    if (sw < 1 || sh < 1 || monitor_w < 1 || monitor_h < 1) return false;
    int dw = monitor_w, dh = monitor_h;
    if ((int64_t)sw * dh > (int64_t)sh * dw) dh = (int64_t)sh * dw / sw;
    else dw = (int64_t)sw * dh / sh;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    *s = (struct scale){ .sw = sw, .sh = sh, .dw = dw, .dh = dh, .left = (monitor_w - dw) / 2, .top = (monitor_h - dh) / 2 };
    s->row = calloc(((size_t)sw + 3) * 2, sizeof *s->row);     // two rows; a group may reach 3 pixels over the end, with weight 0
    if (s->row && axis_init(&s->x, sw, dw) && axis_init(&s->y, sh, dh)) return true;
    scale_free(s);
    return false;
}

void scale_free(struct scale *s)
{
    free(s->x.first), free(s->x.weight), free(s->y.first), free(s->y.weight), free(s->row);
    *s = (struct scale){ 0 };
}

// ---- pixels out of pixels. The vector code comes to the same results as mix(), which does what is left at the end of a row.

// The four bytes of a pixel are added up side by side in one number, with 16 bits for each: 255 * 255 fits
static inline uint32_t mix(const uint32_t *from, size_t next, const uint8_t *weight, int taps)
{
    uint64_t sum = 0x0080008000800080;
    for (int t = 0; t < taps; t++) {
        uint32_t p = from[t * next];
        sum += ((p & 0x00ff00ff) | (uint64_t)(p & 0xff00ff00) << 24) * weight[4 * t];
    }
    sum = (sum + (sum >> 8 & 0x00ff00ff00ff00ff)) >> 8 & 0x00ff00ff00ff00ff;         // divided by 255, and rounded
    return (uint32_t)(sum | sum >> 24);
}

#ifdef __ARM_NEON
#define INLINE static inline __attribute__((always_inline))    // with a fixed number of taps the inner loops disappear

INLINE uint32x4_t divide(uint16x8_t low, uint16x8_t high)      // by 255, and rounds
{
    uint8x8_t two = vraddhn_u16(low, vrshrq_n_u16(low, 8));
    return vreinterpretq_u32_u8(vraddhn_high_u16(two, high, vrshrq_n_u16(high, 8)));
}

// "restrict": no weight is among the pixels that get written, so each has to be read only once
INLINE int rows(uint32_t *to, const uint32_t *from, size_t next, const uint8_t *restrict weight, int taps, int n)
{
    int x = 0;
    for (; x + 4 <= n; x += 4) {
        uint16x8_t low = vdupq_n_u16(0), high = vdupq_n_u16(0);
#pragma GCC unroll 4
        for (int t = 0; t < taps; t++) {
            uint8x16_t p = vreinterpretq_u8_u32(vld1q_u32(from + t * next + x)), w = vdupq_n_u8(weight[4 * t]);
            low = vmlal_u8(low, vget_low_u8(p), vget_low_u8(w));
            high = vmlal_high_u8(high, p, w);
        }
        vst1q_u32(to + x, divide(low, high));
    }
    return x;
}

// The four sums twice, half of the taps in each: they still have to be added up
INLINE uint64x2_t halves(const uint32_t *from, const uint8_t *weight, int taps)
{
    if (taps == 2) return vreinterpretq_u64_u16(vmull_u8(vreinterpret_u8_u32(vld1_u32(from)), vld1_u8(weight)));
    uint16x8_t sum = vdupq_n_u16(0);
    for (int t = 0; t < taps; t += 4) {
        uint8x16_t p = vreinterpretq_u8_u32(vld1q_u32(from + t)), w = vld1q_u8(weight + 4 * t);
        sum = vmlal_high_u8(vmlal_u8(sum, vget_low_u8(p), vget_low_u8(w)), p, w);
    }
    return vreinterpretq_u64_u16(sum);
}

// Four pixels. No sum needs more than its 16 bits, so that 64 bits at once add up four of them.
INLINE uint32x4_t four(const uint32_t *row, const uint32_t *first, const uint8_t *weight, int taps)
{
    const uint8_t *w1 = weight + 4 * taps, *w2 = w1 + 4 * taps, *w3 = w2 + 4 * taps;
    uint64x2_t low = vpaddq_u64(halves(row + first[0], weight, taps), halves(row + first[1], w1, taps));
    uint64x2_t high = vpaddq_u64(halves(row + first[2], w2, taps), halves(row + first[3], w3, taps));
    return divide(vreinterpretq_u16_u64(low), vreinterpretq_u16_u64(high));
}

INLINE int columns(uint32_t *const to[2], uint32_t *const row[2], const struct axis *a, int taps, int x, int end)
{
    const uint32_t *first = (const uint32_t *)a->first;        // never less than 0, and faster without a sign
    const uint8_t *weight = weights(a, x);
    for (; x + 4 <= end; x += 4, weight += 16 * taps) {
        uint32x4_t one = four(row[0], first + x, weight, taps), two = four(row[1], first + x, weight, taps);
        vst1q_u32(to[0] + x, one);
        vst1q_u32(to[1] + x, two);
    }
    return x;
}
#endif

// One row out of "taps" rows that are "next" pixels apart
static void mix_rows(uint32_t *to, const uint32_t *from, size_t next, const uint8_t *weight, int taps, int n)
{
    int x = 0;
#ifdef __ARM_NEON
    switch (taps) {
    case 2: x = rows(to, from, next, weight, 2, n); break;
    case 3: x = rows(to, from, next, weight, 3, n); break;
    case 4: x = rows(to, from, next, weight, 4, n); break;
    default: x = rows(to, from, next, weight, taps, n);
    }
#endif
    for (; x < n; x++) to[x] = mix(from + x, next, weight, taps);
}

// The pixels x to end - 1 of two rows of the monitor
static void mix_columns(uint32_t *const to[2], uint32_t *const row[2], const struct axis *a, int x, int end)
{
#ifdef __ARM_NEON
    switch (group(a->taps)) {
    case 2: x = columns(to, row, a, 2, x, end); break;
    case 4: x = columns(to, row, a, 4, x, end); break;
    default: x = columns(to, row, a, group(a->taps), x, end);
    }
#endif
    for (; x < end; x++)
        for (int i = 0; i < 2; i++) to[i][x] = mix(row[i] + a->first[x], 1, weights(a, x), a->taps);
}

// Circle's memcpy goes byte by byte when one of the addresses is not a multiple of 8
static void copy(uint32_t *to, const uint32_t *from, int n)
{
#ifdef __ARM_NEON
    for (; n >= 8; n -= 8, to += 8, from += 8) vst1q_u32_x2(to, vld1q_u32_x2(from));
#endif
    memcpy(to, from, (size_t)n * sizeof *to);
}

// ---- the picture on the monitor

static bool clip(int *from, int *size, int limit)              // to 0 ... limit, whatever the numbers are. false: nothing is left
{
    if (*size <= 0 || *from >= limit) return false;
    if (*from < 0) *size += *from, *from = 0;
    if (*size > limit - *from) *size = limit - *from;
    return *size > 0;
}

// The first pixel of the monitor that begins with the remote pixel "from" or a later one
static int begins(const struct axis *a, int from)
{
    int low = 0, high = a->dst;
    while (low < high) {
        int middle = (low + high) / 2;
        if (a->first[middle] < from) low = middle + 1;
        else high = middle;
    }
    return low;
}

struct rect scale_draw(struct scale *s, const uint32_t *src, uint32_t *px, int monitor_w, struct rect r)
{
    if (!clip(&r.x, &r.w, s->sw) || !clip(&r.y, &r.h, s->sh)) return (struct rect){ 0 };
    px += (size_t)s->top * monitor_w + s->left;
    if (s->sw == s->dw && s->sh == s->dh) {
        for (int y = r.y; y < r.y + r.h; y++) copy(px + (size_t)y * monitor_w + r.x, src + (size_t)y * s->sw + r.x, r.w);
        return (struct rect){ s->left + r.x, s->top + r.y, r.w, r.h };
    }
    const int x0 = begins(&s->x, r.x - s->x.taps + 1), x1 = begins(&s->x, r.x + r.w);
    const int y0 = begins(&s->y, r.y - s->y.taps + 1), y1 = begins(&s->y, r.y + r.h);
    const int from = s->x.first[x0], n = s->x.first[x1 - 1] + s->x.taps - from;
    uint32_t *const row[2] = { s->row, s->row + s->sw + 3 }, *to[2];
    for (int y = y0; y < y1; y += 2) {                         // two rows at a time, which need the same tables
        for (int i = 0; i < 2; i++) {
            const int at = y + i < y1 ? y + i : y;             // the last one may be alone, and is drawn twice
            mix_rows(row[i] + from, src + (size_t)s->y.first[at] * s->sw + from, s->sw, weights(&s->y, at), s->y.taps, n);
            to[i] = px + (size_t)at * monitor_w;
        }
        mix_columns(to, row, &s->x, x0, x1);
    }
    return (struct rect){ s->left + x0, s->top + y0, x1 - x0, y1 - y0 };
}

static int back(int64_t at, int src, int dst)
{
    if (at < 0 || !dst) return 0;
    at = at * src / dst;
    return at < src ? at : src - 1;
}

void scale_back(const struct scale *s, int x, int y, int *sx, int *sy)
{
    *sx = back((int64_t)x - s->left, s->sw, s->dw);
    *sy = back((int64_t)y - s->top, s->sh, s->dh);
}
