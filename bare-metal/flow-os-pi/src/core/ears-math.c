// The arithmetic of the speech engine.
//
// A Cortex-A72 can multiply 4 pairs of floats a clock, or 8 pairs of bytes: its units for floating point are only 64 bits wide, and only
// one of its two vector units multiplies whole numbers. But it adds 32 pairs of bytes a clock. So the best way (HALVES) makes additions of
// half of the multiplications (S. Winograd, 1968). For two columns i and j of a row w and a frame x:
//
//     (x_i + w_j) * (x_j + w_i)  =  x_i * w_i + x_j * w_j  +  x_i * x_j  +  w_i * w_j
//
// The first two are what we want. The third belongs to the frame alone and the last to the row alone: each is added up once and taken away
// at the end. The sums must fit into a byte, so the weights go from -63 to 63 and the inputs from -64 to 64.
#include "ears-in.h"
#include <math.h>
#include <string.h>
#include "loops.h"
#ifdef __ARM_NEON
#include "loops-a53.h"
#include <arm_neon.h>
#endif

typedef float v4 __attribute__((vector_size(16), may_alias));
typedef float loose __attribute__((vector_size(16), may_alias, aligned(4)));               // anywhere in the memory
typedef uint32_t u4 __attribute__((vector_size(16), may_alias));
typedef int32_t i4 __attribute__((vector_size(16), may_alias));
#define ALL(x) ((v4){ (x), (x), (x), (x) })

TIGHT v4 pick(i4 where, v4 a, v4 b) { return (v4)(((i4)a & where) | ((i4)b & ~where)); }
#ifdef __ARM_NEON
TIGHT v4 lower(v4 a, v4 b) { return (v4)vminnmq_f32((float32x4_t)a, (float32x4_t)b); }              // if one is no number: the other one
TIGHT v4 higher(v4 a, v4 b) { return (v4)vmaxnmq_f32((float32x4_t)a, (float32x4_t)b); }
#else
TIGHT v4 lower(v4 a, v4 b) { return pick((i4)(a < b), a, b); }                                         // if "a" is no number: b
TIGHT v4 higher(v4 a, v4 b) { return pick((i4)(a > b), a, b); }
#endif
TIGHT float total(v4 x) { return x[0] + x[1] + (x[2] + x[3]); }
TIGHT float largest(v4 x) { return __builtin_fmaxf(__builtin_fmaxf(x[0], x[1]), __builtin_fmaxf(x[2], x[3])); }

// ---- curves
//
// Each step waits 4 to 7 clocks for the one before. So 16 numbers in four vectors go through all steps side by side
#define EACH(what) { { enum { k = 0 }; what; } { enum { k = 1 }; what; } { enum { k = 2 }; what; } { enum { k = 3 }; what; } }

static const float nearest = 12582912;                         // 1.5 * 2^23: a float this large has no digits after the point, so
                                                               // adding it rounds, and the whole number stands in its lowest bits

TIGHT void power(v4 x[4])                                      // e^x, right to about 2 units of the last place, from -87 to 88
{
    v4 n[4], y[4];
    EACH(x[k] = lower(higher(x[k], ALL(-87.0f)), ALL(88.0f)))
    EACH(n[k] = x[k] * ALL(1.44269504088896341f) + ALL(nearest))
    EACH(y[k] = n[k] - ALL(nearest))                           // so many times ln 2, taken away in two parts: the first one has no rounding
    EACH(x[k] = x[k] - y[k] * ALL(0.693359375f))
    EACH(x[k] = x[k] - y[k] * ALL(-2.12194440e-4f))
    EACH(y[k] = ALL(1.9875691500e-4f) * x[k] + ALL(1.3981999507e-3f))
    EACH(y[k] = y[k] * x[k] + ALL(8.3334519073e-3f))
    EACH(y[k] = y[k] * x[k] + ALL(4.1665795894e-2f))
    EACH(y[k] = y[k] * x[k] + ALL(1.6666665459e-1f))
    EACH(y[k] = y[k] * x[k] + ALL(5.0000001201e-1f))
    EACH(y[k] = y[k] * (x[k] * x[k]) + x[k] + ALL(1.0f))
    EACH(x[k] = (v4)((u4)y[k] + ((u4)n[k] << 23)))             // times 2^n
}

TIGHT void bent(v4 x[4])                                       // sigmoid: 1 / (1 + e^-x)
{
    EACH(x[k] = -x[k])
    power(x);
#ifdef __ARM_NEON
    // A division takes one of the two units for up to 18 clocks. An estimate that two steps make right (Newton) takes 5 clocks of both
    v4 y[4];
    EACH(x[k] = x[k] + ALL(1.0f))
    EACH(y[k] = (v4)vrecpeq_f32((float32x4_t)x[k]))
    EACH(y[k] = y[k] * (v4)vrecpsq_f32((float32x4_t)x[k], (float32x4_t)y[k]))
    EACH(x[k] = y[k] * (v4)vrecpsq_f32((float32x4_t)x[k], (float32x4_t)y[k]))
#else
    EACH(x[k] = ALL(1.0f) / (x[k] + ALL(1.0f)))
#endif
}

// The same to 1 in 50,000, in half the time: enough for what will be rounded to 8 bits. 2^x has a cube instead of the sixth power, and the
// estimate of the division is made better once instead of twice
TIGHT void bent_roughly(v4 x[4])
{
    v4 n[4], y[4];
    EACH(x[k] = lower(higher(x[k] * ALL(-1.44269504f), ALL(-126.0f)), ALL(126.0f)))
    EACH(n[k] = x[k] + ALL(nearest))
    EACH(x[k] = x[k] - (n[k] - ALL(nearest)))
    EACH(y[k] = ALL(0.0551714353f) * x[k] + ALL(0.242610809f))
    EACH(y[k] = y[k] * x[k] + ALL(0.693260991f))
    EACH(y[k] = y[k] * x[k] + ALL(0.999928093f))
    EACH(x[k] = (v4)((u4)y[k] + ((u4)n[k] << 23)) + ALL(1.0f))
#ifdef __ARM_NEON
    EACH(y[k] = (v4)vrecpeq_f32((float32x4_t)x[k]))
    EACH(x[k] = y[k] * (v4)vrecpsq_f32((float32x4_t)x[k], (float32x4_t)y[k]))
#else
    EACH(x[k] = ALL(1.0f) / x[k])
#endif
}

void silu(float *to, const float *x, int n, bool roughly)
{
    for (int i = 0; i < n; i += 16) {
        const v4 *a = (const v4 *)(x + i);
        v4 *y = (v4 *)(to + i), s[4];
        EACH(s[k] = a[k])
        if (roughly) bent_roughly(s); else bent(s);
        EACH(y[k] = a[k] * s[k])
    }
}

void gate(float *to, const float *a, const float *b, int n, bool roughly)
{
    for (int i = 0; i < n; i += 16) {
        v4 *y = (v4 *)(to + i), s[4];
        EACH(s[k] = ((const v4 *)(b + i))[k])
        if (roughly) bent_roughly(s); else bent(s);
        EACH(y[k] = ((const v4 *)(a + i))[k] * s[k])
    }
}

void sigmoid(float *x, int n)
{
    for (int i = 0; i < n; i += 16) bent((v4 *)(x + i));
}

// tanh(x) = 2 * sigmoid(2 x) - 1; small ones by their series, or half of their digits would go
void tangent(float *x, int n)
{
    for (int i = 0; i < n; i += 16) {
        v4 *a = (v4 *)(x + i), s[4], small[4];
        EACH(s[k] = a[k] * a[k])
        EACH(small[k] = a[k] + a[k] * s[k] * (ALL(-1 / 3.0f) + s[k] * (ALL(2 / 15.0f) + s[k] * ALL(-17 / 315.0f))))
        EACH(a[k] = a[k] + a[k])
        bent(a);
        EACH(a[k] = pick((i4)(s[k] < ALL(0.04f)), small[k], a[k] * ALL(2.0f) - ALL(1.0f)))
    }
}

void soften(float *x, int n)
{
    v4 *a = (v4 *)x, top = ALL(-1e30f), sum = ALL(0.0f);
    for (int i = 0; i < n / 4; i++) top = higher(a[i], top);
    const float t = largest(top);
    for (int i = 0; i < n / 4; i += 4) {
        EACH(a[i + k] = a[i + k] - ALL(t))
        power(a + i);
        sum += a[i] + a[i + 1] + (a[i + 2] + a[i + 3]);
    }
    const float part = 1 / total(sum);
    for (int i = 0; i < n / 4; i++) a[i] *= ALL(part);
}

void add(float *x, const float *y, int n)
{
    for (int i = 0; i < n; i += 4) *(v4 *)(x + i) += *(const loose *)(y + i);
}

// Mean 0 and deviation 1, then its own gains and offsets
void norm(float *to, const float *x, const float *gain, int n)
{
    v4 sum = ALL(0.0f), more = sum, squares = sum, more_squares = sum;
    for (int i = 0; i < n; i += 8) sum += *(const v4 *)(x + i), more += *(const v4 *)(x + i + 4);
    const float mean = total(sum + more) / (float)n;
    for (int i = 0; i < n; i += 8) {
        const v4 a = *(const v4 *)(x + i) - ALL(mean), b = *(const v4 *)(x + i + 4) - ALL(mean);
        squares += a * a, more_squares += b * b;
    }
    const float scale = 1 / __builtin_sqrtf(total(squares + more_squares) / (float)n + 1e-5f);
    for (int i = 0; i < n; i += 4) {
        const v4 a = *(const v4 *)(x + i) - ALL(mean), by = *(const v4 *)(gain + i) * ALL(scale);
        *(v4 *)(to + i) = a * by + *(const v4 *)(gain + n + i);
    }
}

// Each column has its own filter over the frames around t: "count" taps, then an offset
void deep(float *to, const float *taps, int count, const float *x, size_t step, int t, int frames, int n)
{
    memcpy(to, taps + count * n, (size_t)n * sizeof *to);
    for (int k = most(0, count / 2 - t); k < count && t + k - count / 2 < frames; k++) {
        const float *tap = taps + k * n, *from = x + (size_t)(t + k - count / 2) * step;
        for (int i = 0; i < n; i += 4) *(v4 *)(to + i) += *(const v4 *)(tap + i) * *(const v4 *)(from + i);
    }
}

// ---- the filters of 3 x 3 points
//
// Four channels go along all bands, four bands side by side: so their nine taps and the offset stay in the registers

#define THREE(what) { { enum { r = 0 }; what; } { enum { r = 1 }; what; } { enum { r = 2 }; what; } }
#define TAP(i) *(const v4 *)(taps + (i) * channels + c)
#define TAPS { TAP(0), TAP(1), TAP(2), TAP(3), TAP(4), TAP(5), TAP(6), TAP(7), TAP(8), TAP(9) }

// From one picture to one for each channel. Of each of its three rows the even bands, then the odd ones, after a zero
void filter_one(float *to, const float *taps, int channels, int n, const float *const row[3], int bands)
{
    for (int c = 0; c < n; c += 4) {
        const v4 tap[10] = TAPS;
        for (int b = 0; b < bands; b += 4) {
            v4 y[4] = { tap[9], tap[9], tap[9], tap[9] };
            THREE({
                const v4 below = *(const loose *)(row[r] + bands + 3 + b);
                const v4 here = *(const v4 *)(row[r] + b);
                const v4 above = *(const v4 *)(row[r] + bands + 4 + b);
                EACH(y[k] += tap[3 * r] * ALL(below[k]))
                EACH(y[k] += tap[3 * r + 1] * ALL(here[k]))
                EACH(y[k] += tap[3 * r + 2] * ALL(above[k]))
            })
            EACH(*(v4 *)(to + (b + k) * n + c) = higher(y[k], ALL(0.0f)))
        }
    }
}

// Each channel for itself, from three rows, which have a band of zeros before the first one
void filter_each(float *to, size_t step, const float *taps, int channels, int n, const float *const row[3], int bands)
{
    for (int c = 0; c < n; c += 4) {
        const v4 tap[10] = TAPS;
        int b = 0;
#define POINT(band, at) *(const v4 *)(row[r] + (2 * (band) + (at)) * n + c)
        for (; b + 4 <= bands; b += 4) {
            v4 y[4] = { tap[9], tap[9], tap[9], tap[9] };
            THREE({
                EACH(y[k] += tap[3 * r] * POINT(b + k, 0))
                EACH(y[k] += tap[3 * r + 1] * POINT(b + k, 1))
                EACH(y[k] += tap[3 * r + 2] * POINT(b + k, 2))
            })
            EACH(*(v4 *)(to + (size_t)(b + k) * step + c) = y[k])
        }
        for (; b < bands; b++) {
            v4 y = tap[9];
            THREE(y += tap[3 * r] * POINT(b, 0) + tap[3 * r + 1] * POINT(b, 1) + tap[3 * r + 2] * POINT(b, 2))
            *(v4 *)(to + (size_t)b * step + c) = y;
        }
    }
}

void positive(float *x, int n)
{
    for (int i = 0; i < n; i += 4) *(v4 *)(x + i) = higher(*(v4 *)(x + i), ALL(0.0f));
}

int best(const float *x, int n)
{
    int at = 0;
    float top = -INFINITY;
    v4 high = ALL(top);
    for (; at + 4 <= n; at += 4) high = higher(*(const loose *)(x + at), high);                    // whatever is no number loses
    top = largest(high);
    for (; at < n; at++) top = __builtin_fmaxf(top, x[at]);
    for (at = 0; at < n && !(x[at] == top); at++) {}
    return at < n ? at : 0;
}

// ---- products with floats

// The order of the instructions is for the Pi's Cortex-A72. It sends off up to 3 a clock, in their order, but at most one to each of its
// two units for vectors, and what was not sent then is lost. A product of 4 floats takes both units for a clock. So one load or address
// goes behind each of them, and never two together. In the last round all addresses go back to the beginning: nothing behind the end is
// ever read
#ifdef __ARM_NEON
#define ALL_VECTORS \
    "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", \
    "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31"
#define NONE ""
#define FRAME(y0, y1, u, v, x, k, a, b) \
    "fmla v" #y0 ".4s, v" #u ".4s, v" #x ".s[" #k "]\n " a "\n fmla v" #y1 ".4s, v" #v ".4s, v" #x ".s[" #k "]\n " b "\n"
#define COLUMN(u, v, k, a, b, c, d, e, f, g, h) \
    FRAME(0, 1, u, v, 16, k, a, b) FRAME(2, 3, u, v, 17, k, c, d) FRAME(4, 5, u, v, 18, k, e, f) FRAME(6, 7, u, v, 19, k, g, h)

static void band4(const float *w, const float *x, size_t x_step, int cols, float *y, size_t y_step)
{
    const float *begin = w, *x1 = x + x_step, *x2 = x1 + x_step, *x3 = x2 + x_step;
    float *y1 = y + y_step, *y2 = y1 + y_step, *y3 = y2 + y_step;
    size_t at = 0;
    __asm__ volatile(
        "ldp q0, q1, [%[y0]]\n ldp q2, q3, [%[y1]]\n ldp q4, q5, [%[y2]]\n ldp q6, q7, [%[y3]]\n"
        "ldr q16, [%[x0]]\n ldr q17, [%[x1]]\n ldr q18, [%[x2]]\n ldr q19, [%[x3]]\n"
        "ldp q20, q21, [%[w]]\n ldp q22, q23, [%[w], 32]\n ldp q24, q25, [%[w], 64]\n .balign 16\n 1:\n"
        COLUMN(20, 21, 0, "ldr q26, [%[w], 96]", "ldr q27, [%[w], 112]", "add %[at], %[at], 16", "add %[w], %[w], 128", "cmp %[at], %[end]",
               "csel %[at], xzr, %[at], eq", "csel %[w], %[begin], %[w], eq", NONE)
        COLUMN(22, 23, 1, "ldr q20, [%[w]]", NONE, "ldr q21, [%[w], 16]", NONE, NONE, NONE, NONE, NONE)
        COLUMN(24, 25, 2, "ldr q22, [%[w], 32]", NONE, "ldr q23, [%[w], 48]", NONE, NONE, "prfm pldl1keep, [%[w], 512]", NONE,
               "prfm pldl1keep, [%[w], 576]")
        COLUMN(26, 27, 3, "ldr q24, [%[w], 64]", "ldr q16, [%[x0], %[at]]", "ldr q25, [%[w], 80]", "ldr q17, [%[x1], %[at]]", NONE,
               "ldr q18, [%[x2], %[at]]", NONE, "ldr q19, [%[x3], %[at]]")
        "b.ne 1b\n"
        "stp q0, q1, [%[y0]]\n stp q2, q3, [%[y1]]\n stp q4, q5, [%[y2]]\n stp q6, q7, [%[y3]]\n"
        : [w] "+&r"(w), [at] "+&r"(at)                          // &: not in the same register as "begin", which has the same value
        : [x0] "r"(x), [x1] "r"(x1), [x2] "r"(x2), [x3] "r"(x3), [y0] "r"(y), [y1] "r"(y1), [y2] "r"(y2), [y3] "r"(y3), [begin] "r"(begin),
          [end] "r"((size_t)cols * 4)
        : "cc", "memory", ALL_VECTORS);
}
#undef FRAME
#undef COLUMN

static void band4_a53(const float *w, const float *x, size_t x_step, int cols, float *y, size_t y_step)            // the same for a Cortex-A53
{
    const float *begin = w, *x1 = x + x_step, *x2 = x1 + x_step, *x3 = x2 + x_step;
    float *y1 = y + y_step, *y2 = y1 + y_step, *y3 = y2 + y_step;
    size_t at = 0, half, t0, t1, t2, t3;
    __asm__ volatile(
        "ldp q0, q1, [%[y0]]\n ldp q2, q3, [%[y1]]\n ldp q4, q5, [%[y2]]\n ldp q6, q7, [%[y3]]\n"
        "ldp d8, d9, [%[x0]]\n ldp d10, d11, [%[x1]]\n ldp d12, d13, [%[x2]]\n ldp d14, d15, [%[x3]]\n"
        "ldp q16, q17, [%[w]]\n ldp q18, q19, [%[w], 32]\n ldp q20, q21, [%[w], 64]\n ldp q22, q23, [%[w], 96]\n"
        BAND_A53
        "stp q0, q1, [%[y0]]\n stp q2, q3, [%[y1]]\n stp q4, q5, [%[y2]]\n stp q6, q7, [%[y3]]\n"
        : [w] "+&r"(w), [at] "+&r"(at), [half] "=&r"(half), [t0] "=&r"(t0), [t1] "=&r"(t1), [t2] "=&r"(t2), [t3] "=&r"(t3)
        : [x0] "r"(x), [x1] "r"(x1), [x2] "r"(x2), [x3] "r"(x3), [y0] "r"(y), [y1] "r"(y1), [y2] "r"(y2), [y3] "r"(y3), [begin] "r"(begin),
          [end] "r"((size_t)cols * 4)
        : "cc", "memory", ALL_VECTORS);
}
#else
static void band4(const float *w, const float *x, size_t x_step, int cols, float *y, size_t y_step)
{
    typedef float v8 __attribute__((vector_size(32), may_alias, aligned(4)));
    v8 a = *(v8 *)y, b = *(v8 *)(y + y_step), c = *(v8 *)(y + 2 * y_step), d = *(v8 *)(y + 3 * y_step);
    for (int i = 0; i < cols; i++, w += BAND, x++) {
        const v8 u = *(const v8 *)w;
        a += u * x[0], b += u * x[x_step], c += u * x[2 * x_step], d += u * x[3 * x_step];
    }
    *(v8 *)y = a, *(v8 *)(y + y_step) = b, *(v8 *)(y + 2 * y_step) = c, *(v8 *)(y + 3 * y_step) = d;
}
#endif

#ifndef __ARM_NEON
#define band4_a53 band4
#endif
static int ways[MATH_RACES];                                   // for each "way" of a matrix the loop that does it, see loops.h
void math_way(int which, int way) { ways[which] = way; }

// The weights lie in bands of 8 rows, column after column
void band(const float *w, const float *x, size_t x_step, int cols, float *y, size_t y_step, int frames)
{
    if (frames == 4) {
        (ways[FLOATS] ? band4_a53 : band4)(w, x, x_step, cols, y, y_step);
        return;
    }
    for (int t = 0; t < frames; t++, x += x_step, y += y_step) {
        // one frame alone: four sums for each result, as a new one can only be added every third clock
        v4 a[4] = { *(v4 *)y }, b[4] = { *(v4 *)(y + 4) };
        a[1] = a[2] = a[3] = b[1] = b[2] = b[3] = ALL(0.0f);
        for (int c = 0; c < cols; c += 4)
            for (int k = 0; k < 4; k++) {
                const float *u = w + 8 * (c + k);
                a[k] += *(const v4 *)u * ALL(x[c + k]);
                b[k] += *(const v4 *)(u + 4) * ALL(x[c + k]);
            }
        *(v4 *)y = a[0] + a[1] + (a[2] + a[3]);
        *(v4 *)(y + 4) = b[0] + b[1] + (b[2] + b[3]);
    }
}

TIGHT float half(uint16_t h)                                   // IEEE half precision
{
    const uint32_t sign = (uint32_t)(h & 0x8000) << 16, rest = h & 0x7fff;
    union { uint32_t u; float f; } x = { .u = rest << 13 }, tiny = { .u = 0x38800000 };                // tiny: 2^-14
    if (rest >= 0x7c00) x.u += 0x70000000;                     // infinite, or no number
    else if (rest >= 0x0400) x.u += 0x38000000;
    else x.u += 0x38800000, x.f -= tiny.f;                     // too small for its exponent
    x.u |= sign;
    return x.f;
}

// The value in this row and column, without its scale. Slow: only for shapes that no loop is made for
static float value(const struct matrix *m, int row, int col)
{
    const size_t r = (size_t)row, c = (size_t)col, pack = (size_t)m->pack, deep = (size_t)m->deep;
    const size_t n = r / pack * pack * (size_t)m->wide + c / deep * pack * deep + r % pack * deep + c % deep;
    const uint8_t *v = m->values;
    union { uint32_t u; float f; } x;
    switch (m->format) {
    case F32: return ((const float *)(const void *)v)[n];
    case F16: return half(((const uint16_t *)(const void *)v)[n]);
    case BF16: return x.u = (uint32_t)((const uint16_t *)(const void *)v)[n] << 16, x.f;
    case I8: return (float)(int8_t)v[n];
    default: {                                                 // I4: 16 bytes have 32 columns, the first 16 in their lower halves
        const int two = v[n / 32 * 16 + n % 16], x4 = n % 32 < 16 ? two & 15 : two >> 4;
        return (float)((x4 ^ 8) - 8);
    }
    }
}

static float scale_of(const struct matrix *m, int row, int col)
{
    if (!m->scale) return 1;
    const size_t groups = (size_t)((m->cols + m->group - 1) / m->group);
    return m->scale[(size_t)(row / m->pack * m->pack) * groups + (size_t)(col / m->group * m->pack + row % m->pack)];
}

void matrix_row(const struct matrix *m, int row, float *to)
{
    for (int c = 0; c < m->cols; c++) to[c] = value(m, row, c) * scale_of(m, row, c);
}

// Rows row..row+7 of the columns col..col+n-1 as floats, in the order that band() likes
static const float *panel(const struct matrix *m, int row, int col, int n, float *room)
{
    const size_t at = (size_t)row * (size_t)m->wide + (size_t)col * BAND;
    if (m->pack == BAND && m->deep == 1 && m->format <= BF16) {
        if (m->format == F32) return (const float *)(const void *)m->values + at;
        const uint16_t *h = (const uint16_t *)(const void *)m->values + at;
#ifdef __ARM_NEON
        if (m->format == F16) {
            for (int i = 0; i < n * BAND; i += 4) vst1q_f32(room + i, vcvt_f32_f16(vreinterpret_f16_u16(vld1_u16(h + i))));
            return room;
        }
        for (int i = 0; i < n * BAND; i += 4) vst1q_f32(room + i, vreinterpretq_f32_u32(vshll_n_u16(vld1_u16(h + i), 16)));
        return room;
#else
        if (m->format == F16) {
            for (int i = 0; i < n * BAND; i++) room[i] = half(h[i]);
            return room;
        }
        for (int i = 0; i < n * BAND; i++) ((uint32_t *)(void *)room)[i] = (uint32_t)h[i] << 16;
        return room;
#endif
    }
    for (int r = 0; r < BAND; r++) {
        if (row + r >= m->rows) {
            for (int c = 0; c < n; c++) room[c * BAND + r] = 0;
            continue;
        }
        float s = scale_of(m, row + r, col);
        for (int c = 0; c < n; c++) {
            if (m->group && (col + c) % m->group == 0) s = scale_of(m, row + r, col + c);
            room[c * BAND + r] = value(m, row + r, col + c) * s;
        }
    }
    return room;
}

static void multiply_floats(const struct matrix *m, const struct input *x, float *y, size_t step, int from, int to, float *room)
{
    for (int t = 0; t < x->frames; t++)
        for (int r = from; r < to || r % BAND; r++) y[(size_t)t * step + (size_t)r] = m->offset && r < m->rows ? m->offset[r] : 0;
    for (int col = 0; col < m->cols; col += PART) {            // outside, so that these columns of all frames stay in the second cache
        const int n = least(PART, m->cols - col);
        for (int row = from; row < to; row += BAND) {
            const float *w = panel(m, row, col, n, room);
            for (int t = 0; t < x->frames; t += 4)
                band(w, x->f + (size_t)t * x->step + col, x->step, n, y + (size_t)t * step + row, step, least(4, x->frames - t));
        }
    }
}

// ---- products with whole numbers: the weights lie in bands of 4 rows, 32 columns of each row in one piece

enum { ROWS = 4, DEEP = 32 };

size_t matrix_sums(const struct matrix *m)
{
    const bool fits = m->format == I8 && m->pack == ROWS && m->deep == DEEP && m->group == m->cols;
    return fits ? up((size_t)m->rows, ROWS) * 2 * sizeof(int32_t) : 0;
}

void matrix_look(struct matrix *m, int32_t *sums)
{
    m->way = FLOATS;
    if (!matrix_sums(m)) return;
    m->sums = sums;
    const int8_t *w = (const int8_t *)m->values;
    int largest = 0;
    for (int row = 0; row < m->rows; row += ROWS, sums += 2 * ROWS) {
        int32_t sum[ROWS] = { 0 }, pairs[ROWS] = { 0 };
        for (int c = 0; c < m->wide; c += DEEP)
            for (int r = 0; r < ROWS; r++, w += DEEP) {
#ifdef __ARM_NEON
                const int8x16_t a = vld1q_s8(w), b = vld1q_s8(w + 16);
                sum[r] += vaddlvq_s8(a) + vaddlvq_s8(b);
                pairs[r] += vaddlvq_s16(vmull_s8(vget_low_s8(a), vget_low_s8(b))) + vaddlvq_s16(vmull_high_s8(a, b));
                largest = most(largest, vmaxvq_u8(vreinterpretq_u8_s8(vmaxq_s8(vabsq_s8(a), vabsq_s8(b)))));
#else
                for (int i = 0; i < 16; i++) {
                    const int a = w[i], b = w[i + 16];
                    sum[r] += a + b;
                    pairs[r] += a * b;
                    largest = most(largest, most(a < 0 ? -a : a, b < 0 ? -b : b));
                }
#endif
            }
        for (int r = 0; r < ROWS; r++) sums[r] = pairs[r], sums[ROWS + r] = sum[r];
    }
    m->way = largest <= 63 ? HALVES : WHOLE;
}

// A frame for the matrix. WHOLE: from -127 to 127, 0 stays 0. HALVES: from -64 to 64, and the smallest and the largest number are the ends
void feed(const struct matrix *m, const struct input *to, int frame, const float *x)
{
    const int n = m->cols;
    if (m->way == FLOATS) {
        memcpy(to->f + (size_t)frame * to->step, x, (size_t)n * sizeof *x);
        return;
    }
    v4 low = ALL(0.0f), high = ALL(0.0f);
    for (int i = 0; i < n; i += 4) {
        const v4 a = *(const v4 *)(x + i);
        low = lower(a, low);
        high = higher(a, high);
    }
    const float l = -largest(-low), h = largest(high);
    int32_t zero = 0;
    float scale;
    if (m->way == WHOLE) scale = __builtin_fmaxf(-l, h) / 127;
    else scale = (h - l) / 127;                                // one step less than there are: the zero gets rounded too
    if (!(scale > 1e-30f && scale < 1e30f)) scale = 1;         // all of them are 0, or something is broken
    const float turned = 1 / scale;
    if (m->way == HALVES) zero = (int32_t)__builtin_fmaxf(-64, __builtin_fminf(64, __builtin_nearbyintf(-64 - l * turned)));
    int8_t *q = to->q + (size_t)frame * to->step;
    const v4 by = ALL(turned);
    v4 shift = ALL(nearest + (float)zero);
    // Once in a million frames the zero has just been rounded down, and the smallest number comes out as -65. Beside weights of -63 four of
    // those would make a sum that is too large for 16 bits. What is broken (numbers beyond 1e30, or none) becomes any byte here, so there is a
    // limit too: with it eight products of a weight and an input are at most 8 * 63 * 64 = 32256, and deep4 can rely on that
    if (m->way == HALVES && (int8_t)(uint8_t)((u4)(ALL(l) * by + shift))[0] < -64) {
        zero++;
        shift = ALL(nearest + (float)zero);
    }
    const int most_ = m->way == HALVES ? 64 : 127;
#ifdef __ARM_NEON
    const int8x16_t top = vdupq_n_s8((int8_t)most_), bottom = vnegq_s8(top);
    for (int i = 0; i < n; i += 16) {
#define FOUR(k) vreinterpretq_s16_f32((float32x4_t)(*(const v4 *)(x + i + k) * by + shift))
        const int16x8_t a = vuzp1q_s16(FOUR(0), FOUR(4)), b = vuzp1q_s16(FOUR(8), FOUR(12));
#undef FOUR
        vst1q_s8(q + i, vmaxq_s8(vminq_s8(vuzp1q_s8(vreinterpretq_s8_s16(a), vreinterpretq_s8_s16(b)), top), bottom));
    }
#else
    for (int i = 0; i < n; i += 4) {
        const u4 a = (u4)(*(const v4 *)(x + i) * by + shift);
        for (int k = 0; k < 4; k++) q[i + k] = (int8_t)most(-most_, least(most_, (int8_t)(uint8_t)a[k]));
    }
#endif
    memset(q + n, 0, (size_t)(m->wide - n));                   // these columns do not exist, and their weights are 0
    int32_t sum = 0;
    if (m->way == HALVES)
        for (int i = 0; i < m->wide; i += DEEP)
#ifdef __ARM_NEON
        {
            const int8x16_t a = vld1q_s8(q + i), b = vld1q_s8(q + i + 16);
            sum += vaddlvq_s16(vmlal_high_s8(vmull_s8(vget_low_s8(a), vget_low_s8(b)), a, b));
        }
#else
            for (int k = 0; k < 16; k++) sum += q[i + k] * q[i + k + 16];
#endif
    to->scale[frame] = scale;
    to->zero[frame] = zero;
    to->sum[frame] = sum;
}

// Four frames, with what each product needs of them. There may be fewer: then the last one stands here more than once
struct four {
    const int8_t *x[4];
    float *y[4];
    i4 zero;
    v4 scale;
    i4 sum[4];                                                 // one number four times, for each frame
};
struct rows { const int8_t *w; const int32_t *sums; const float *scale, *offset; size_t row, wide; };              // and what of four rows

// The sums of all columns become results
TIGHT void finish(const struct rows *r, const struct four *f, int k, i4 sum, bool halves)
{
    const int32_t z = f->zero[k];
    if (halves) sum -= *(const i4 *)r->sums + f->sum[k] + *(const i4 *)(r->sums + ROWS) * (i4){ z, z, z, z };
    *(v4 *)(f->y[k] + r->row) = __builtin_convertvector(sum, v4) * (*(const v4 *)r->scale * ALL(f->scale[k])) + *(const v4 *)r->offset;
}

// 4 rows times 4 frames, then times the next 4 frames. The order of the instructions as above: only one of the two units multiplies (F0),
// only the other one adds up pairs (F1), both can add. So each line has one instruction for either, and then a load or an address. 32
// columns take 40 clocks this way (HALVES), or 64 (WHOLE); in the order of a compiler it is a third more. Between two blocks the results
// of the one wait again and again for the step before: meanwhile everything is made ready for the next one, or that would cost as much as
// 60 columns
#ifdef __ARM_NEON
#define ZERO(a, b) "movi v" #a ".16b, #0\n movi v" #b ".16b, #0\n"
#define PAIRS(to, a, b, to2, c, d) "addp v" #to ".4s, v" #a ".4s, v" #b ".4s\n addp v" #to2 ".4s, v" #c ".4s, v" #d ".4s\n"
#define OPERANDS \
    : [w] "+&r"(w), [at] "+&r"(at), [half] "+&r"(half), [f] "+&r"(f), [groups] "+&r"(groups), [x0] "=&r"(x0), [x1] "=&r"(x1), \
      [x2] "=&r"(x2), [x3] "=&r"(x3), [y0] "=&r"(y0), [y1] "=&r"(y1), [y2] "=&r"(y2), [y3] "=&r"(y3), [next] "=&r"(next) \
    : [wide] "r"(r->wide), [begin] "r"(w), [sums] "r"(r->sums), [scale] "r"(r->scale), [offset] "r"(r->offset), [row] "r"(r->row * 4) \
    : "cc", "memory", ALL_VECTORS

// Two frames (32 columns of them in xa, xb and ya, yb) and a row, which is in v24 and v25: five clocks
#define TWO(xa, xb, ya, yb, sum_x, sum_y, p, q, r, s, t) \
    "add v26.16b, v" #xa ".16b, v25.16b\n add v27.16b, v" #xb ".16b, v24.16b\n " p "\n" \
    "smull v28.8h, v26.8b, v27.8b\n add v29.16b, v" #ya ".16b, v25.16b\n " q "\n" \
    "smlal2 v28.8h, v26.16b, v27.16b\n add v30.16b, v" #yb ".16b, v24.16b\n " r "\n" \
    "smull v31.8h, v29.8b, v30.8b\n sadalp v" #sum_x ".4s, v28.8h\n " s "\n" \
    "smlal2 v31.8h, v29.16b, v30.16b\n sadalp v" #sum_y ".4s, v31.8h\n " t "\n"

// What comes before the loop over the columns, and after it; the loop itself is there twice
#define HALVES_BEGIN \
        "ldp %[x0], %[x1], [%[f]]\n ldp %[x2], %[x3], [%[f], 16]\n ldp q24, q25, [%[w]]\n" \
        ZERO(0, 1) ZERO(2, 3) ZERO(4, 5) ZERO(6, 7) ZERO(8, 9) ZERO(10, 11) ZERO(12, 13) ZERO(14, 15) \
        "ldp q16, q17, [%[x0]]\n ldp q18, q19, [%[x1]]\n .balign 16\n"
#define HALVES_END \
        /* minus the products of the row with itself (v20), of the frame with itself (v28 to v31) and of the row with the zero of the frame */ \
        PAIRS(0, 0, 1, 2, 2, 3) "ldr q20, [%[sums]]\n" PAIRS(4, 4, 5, 6, 6, 7) "ldp %[y0], %[y1], [%[f], 32]\n" \
        PAIRS(8, 8, 9, 10, 10, 11) "ldr q21, [%[sums], 16]\n" PAIRS(12, 12, 13, 14, 14, 15) "ldr q22, [%[f], 64]\n" \
        PAIRS(3, 0, 2, 7, 4, 6) "ldr q28, [%[f], 96]\n" PAIRS(11, 8, 10, 15, 12, 14) "ldr q29, [%[f], 112]\n" \
        ZERO(0, 1) "ldr q30, [%[f], 128]\n mla v28.4s, v21.4s, v22.s[0]\n movi v2.16b, #0\n ldr q31, [%[f], 144]\n" \
        "sub v3.4s, v3.4s, v20.4s\n mla v29.4s, v21.4s, v22.s[1]\n ldr q23, [%[f], 80]\n sub v7.4s, v7.4s, v20.4s\n movi v4.16b, #0\n" \
        "mla v30.4s, v21.4s, v22.s[2]\n ldr q26, [%[scale]]\n sub v11.4s, v11.4s, v20.4s\n movi v5.16b, #0\n" \
        "mla v31.4s, v21.4s, v22.s[3]\n ldp %[y2], %[y3], [%[f], 48]\n sub v15.4s, v15.4s, v20.4s\n movi v6.16b, #0\n" \
        "sub v3.4s, v3.4s, v28.4s\n sub v7.4s, v7.4s, v29.4s\n add %[next], %[f], 160\n" \
        "sub v11.4s, v11.4s, v30.4s\n sub v15.4s, v15.4s, v31.4s\n subs %[groups], %[groups], 1\n" \
        /* as floats, times the scales of row and frame, plus the offset of the row */ \
        "scvtf v3.4s, v3.4s\n fmul v28.4s, v26.4s, v23.s[0]\n ldr q20, [%[offset]]\n scvtf v7.4s, v7.4s\n fmul v29.4s, v26.4s, v23.s[1]\n" \
        "ldr q21, [%[offset]]\n scvtf v11.4s, v11.4s\n fmul v30.4s, v26.4s, v23.s[2]\n ldr q22, [%[offset]]\n scvtf v15.4s, v15.4s\n" \
        "fmul v31.4s, v26.4s, v23.s[3]\n ldr q27, [%[offset]]\n csel %[f], %[next], %[f], ne\n" \
        "fmla v20.4s, v3.4s, v28.4s\n fmla v21.4s, v7.4s, v29.4s\n ldp %[x0], %[x1], [%[f]]\n fmla v22.4s, v11.4s, v30.4s\n" \
        "fmla v27.4s, v15.4s, v31.4s\n ldp %[x2], %[x3], [%[f], 16]\n" \
        ZERO(8, 9) "ldp q16, q17, [%[x0]]\n" ZERO(10, 12) "ldp q18, q19, [%[x1]]\n" ZERO(13, 14) "str q20, [%[y0], %[row]]\n" \
        ZERO(3, 7) "str q21, [%[y1], %[row]]\n" ZERO(11, 15) "str q22, [%[y2], %[row]]\n str q27, [%[y3], %[row]]\n" \
        "b.ne 1b\n"

static void halves4(const struct rows *r, const struct four *f, long groups)
{
    const int8_t *w = r->w;
    size_t at = 0, half = 16, x0, x1, x2, x3, y0, y1, y2, y3, next;
    __asm__ volatile(
        HALVES_BEGIN "1:\n"
        TWO(16, 17, 18, 19, 0, 4, "ldr q20, [%[x2], %[at]]", "ldr q21, [%[x2], %[half]]", "ldr q22, [%[x3], %[at]]",
            "ldr q23, [%[x3], %[half]]", "add %[at], %[at], 32")
        TWO(20, 21, 22, 23, 8, 12, "cmp %[at], %[wide]", "prfm pldl1keep, [%[w], 512]", "ldr q24, [%[w], 32]", "ldr q25, [%[w], 48]",
            "csel %[at], xzr, %[at], eq")
        TWO(16, 17, 18, 19, 1, 5, "add %[half], %[at], 16", NONE, NONE, NONE, NONE)
        TWO(20, 21, 22, 23, 9, 13, NONE, NONE, "ldr q24, [%[w], 64]", "ldr q25, [%[w], 80]", NONE)
        TWO(16, 17, 18, 19, 2, 6, NONE, NONE, NONE, NONE, NONE)
        TWO(20, 21, 22, 23, 10, 14, NONE, "prfm pldl1keep, [%[w], 576]", "ldr q24, [%[w], 96]", "ldr q25, [%[w], 112]",
            "add %[w], %[w], 128")
        TWO(16, 17, 18, 19, 3, 7, "csel %[w], %[begin], %[w], eq", NONE, "ldr q16, [%[x0], %[at]]", "ldr q17, [%[x0], %[half]]",
            "ldr q18, [%[x1], %[at]]")
        TWO(20, 21, 22, 23, 11, 15, "ldr q19, [%[x1], %[half]]", NONE, "ldr q24, [%[w]]", "ldr q25, [%[w], 16]", NONE)
        "b.ne 1b\n"
        HALVES_END
        OPERANDS);
}

static void halves4_a53(const struct rows *r, const struct four *f, long groups)
{
    const int8_t *w = r->w;
    size_t at = 0, half = 0, x0, x1, x2, x3, y0, y1, y2, y3, next;
    __asm__ volatile(HALVES_BEGIN HALVES_A53 HALVES_END OPERANDS);
}
#undef TWO

// Four frames with 16 columns of a row, which is in "row": eight clocks. Each product is added up beside the next one; "last" is the sum
// for the one before
#define FOUR(row, last, a, b, c, p, q, r, s) \
    "smull v22.8h, v16.8b, v" #row ".8b\n sadalp v" #last ".4s, v25.8h\n smlal2 v22.8h, v16.16b, v" #row ".16b\n " p "\n" \
    "smull v23.8h, v17.8b, v" #row ".8b\n sadalp v" #a ".4s, v22.8h\n smlal2 v23.8h, v17.16b, v" #row ".16b\n " q "\n" \
    "smull v24.8h, v18.8b, v" #row ".8b\n sadalp v" #b ".4s, v23.8h\n smlal2 v24.8h, v18.16b, v" #row ".16b\n " r "\n" \
    "smull v25.8h, v19.8b, v" #row ".8b\n sadalp v" #c ".4s, v24.8h\n smlal2 v25.8h, v19.16b, v" #row ".16b\n " s "\n"

#define WHOLE_BEGIN \
        "ldp %[x0], %[x1], [%[f]]\n ldp %[x2], %[x3], [%[f], 16]\n ldr q20, [%[w]]\n" \
        ZERO(0, 1) ZERO(2, 3) ZERO(4, 5) ZERO(6, 7) ZERO(8, 9) ZERO(10, 11) ZERO(12, 13) ZERO(14, 15) \
        "movi v25.16b, #0\n ldr q16, [%[x0]]\n ldr q17, [%[x1]]\n ldr q18, [%[x2]]\n ldr q19, [%[x3]]\n .balign 16\n"
#define WHOLE_END \
        PAIRS(0, 0, 1, 2, 2, 3) "ldp %[y0], %[y1], [%[f], 32]\n" PAIRS(4, 4, 5, 6, 6, 7) "ldp %[y2], %[y3], [%[f], 48]\n" \
        PAIRS(8, 8, 9, 10, 10, 11) "ldr q23, [%[f], 80]\n" PAIRS(12, 12, 13, 14, 14, 15) "ldr q26, [%[scale]]\n" \
        PAIRS(3, 0, 2, 7, 4, 6) "add %[next], %[f], 160\n" PAIRS(11, 8, 10, 15, 12, 14) "subs %[groups], %[groups], 1\n" \
        ZERO(0, 1) "ldr q21, [%[offset]]\n" ZERO(2, 4) "ldr q22, [%[offset]]\n" ZERO(5, 6) "csel %[f], %[next], %[f], ne\n" \
        "scvtf v3.4s, v3.4s\n fmul v28.4s, v26.4s, v23.s[0]\n ldr q24, [%[offset]]\n scvtf v7.4s, v7.4s\n fmul v29.4s, v26.4s, v23.s[1]\n" \
        "ldr q27, [%[offset]]\n scvtf v11.4s, v11.4s\n fmul v30.4s, v26.4s, v23.s[2]\n scvtf v15.4s, v15.4s\n" \
        "fmul v31.4s, v26.4s, v23.s[3]\n ldp %[x0], %[x1], [%[f]]\n" \
        "fmla v21.4s, v3.4s, v28.4s\n fmla v22.4s, v7.4s, v29.4s\n ldp %[x2], %[x3], [%[f], 16]\n fmla v24.4s, v11.4s, v30.4s\n" \
        "fmla v27.4s, v15.4s, v31.4s\n ldr q16, [%[x0]]\n" \
        ZERO(8, 9) "ldr q17, [%[x1]]\n" ZERO(10, 12) "ldr q18, [%[x2]]\n" ZERO(13, 14) "ldr q19, [%[x3]]\n str q21, [%[y0], %[row]]\n" \
        ZERO(3, 7) "str q22, [%[y1], %[row]]\n" ZERO(11, 15) "str q24, [%[y2], %[row]]\n movi v25.16b, #0\n" \
        "str q27, [%[y3], %[row]]\n b.ne 1b\n"

static void whole4(const struct rows *r, const struct four *f, long groups)
{
    const int8_t *w = r->w;
    size_t at = 0, half = 0, x0, x1, x2, x3, y0, y1, y2, y3, next;
    __asm__ volatile(
        WHOLE_BEGIN "1:\n"
        FOUR(20, 15, 0, 4, 8, NONE, "ldr q21, [%[w], 32]", "add %[at], %[at], 16", NONE)
        FOUR(21, 12, 1, 5, 9, NONE, "ldr q20, [%[w], 64]", NONE, "prfm pldl1keep, [%[w], 512]")
        FOUR(20, 13, 2, 6, 10, NONE, "ldr q21, [%[w], 96]", NONE, "prfm pldl1keep, [%[w], 576]")
        FOUR(21, 14, 3, 7, 11, "ldr q16, [%[x0], %[at]]", "ldr q17, [%[x1], %[at]]\n ldr q20, [%[w], 16]", "ldr q18, [%[x2], %[at]]",
             "ldr q19, [%[x3], %[at]]")
        FOUR(20, 15, 0, 4, 8, NONE, "ldr q21, [%[w], 48]", "add %[at], %[at], 16", NONE)
        FOUR(21, 12, 1, 5, 9, NONE, "ldr q20, [%[w], 80]", "cmp %[at], %[wide]", NONE)
        FOUR(20, 13, 2, 6, 10, "csel %[at], xzr, %[at], eq", "ldr q21, [%[w], 112]", "add %[w], %[w], 128", "csel %[w], %[begin], %[w], eq")
        FOUR(21, 14, 3, 7, 11, "ldr q16, [%[x0], %[at]]", "ldr q17, [%[x1], %[at]]\n ldr q20, [%[w]]", "ldr q18, [%[x2], %[at]]",
             "ldr q19, [%[x3], %[at]]")
        "b.ne 1b\n sadalp v15.4s, v25.8h\n"
        WHOLE_END
        OPERANDS);
}

static void whole4_a53(const struct rows *r, const struct four *f, long groups)
{
    const int8_t *w = r->w;
    size_t at = 0, half = 0, x0, x1, x2, x3, y0, y1, y2, y3, next;
    __asm__ volatile(WHOLE_BEGIN WHOLE_A53 WHOLE_END OPERANDS);
}
#undef FOUR
#undef ZERO
#undef PAIRS

TIGHT int32x4_t pairs(int32x4_t sum, int8x16_t a, int8x16_t b)
{
    return vpadalq_s16(sum, vmlal_high_s8(vmull_s8(vget_low_s8(a), vget_low_s8(b)), a, b));
}

static void halves1(const int8_t *w, const int8_t *x, size_t wide, i4 *to)
{
    int32x4_t a = vdupq_n_s32(0), b = a, c = a, d = a;
    for (const int8_t *end = x + wide; x < end; x += DEEP, w += ROWS * DEEP) {
        const int8x16_t p = vld1q_s8(x), q = vld1q_s8(x + 16);
        a = pairs(a, vaddq_s8(p, vld1q_s8(w + 16)), vaddq_s8(q, vld1q_s8(w)));
        b = pairs(b, vaddq_s8(p, vld1q_s8(w + 48)), vaddq_s8(q, vld1q_s8(w + 32)));
        c = pairs(c, vaddq_s8(p, vld1q_s8(w + 80)), vaddq_s8(q, vld1q_s8(w + 64)));
        d = pairs(d, vaddq_s8(p, vld1q_s8(w + 112)), vaddq_s8(q, vld1q_s8(w + 96)));
    }
    *to = (i4)vpaddq_s32(vpaddq_s32(a, b), vpaddq_s32(c, d));
}

static void whole1(const int8_t *w, const int8_t *x, size_t wide, i4 *to)
{
    int32x4_t a = vdupq_n_s32(0), b = a, c = a, d = a;
    for (const int8_t *end = x + wide; x < end; x += DEEP, w += ROWS * DEEP) {
        const int8x16_t p = vld1q_s8(x), q = vld1q_s8(x + 16);
        a = pairs(pairs(a, p, vld1q_s8(w)), q, vld1q_s8(w + 16));
        b = pairs(pairs(b, p, vld1q_s8(w + 32)), q, vld1q_s8(w + 48));
        c = pairs(pairs(c, p, vld1q_s8(w + 64)), q, vld1q_s8(w + 80));
        d = pairs(pairs(d, p, vld1q_s8(w + 96)), q, vld1q_s8(w + 112));
    }
    *to = (i4)vpaddq_s32(vpaddq_s32(a, b), vpaddq_s32(c, d));
}

// The same results as halves4 without its trick, for a processor with only one vector unit (Cortex-A53): there an addition of 16 bytes costs
// as much as a multiplication. A product of a weight (at most 63: matrix_look) and an input (at most 64: feed) has so few bits that a sum of
// eight still fits into 16. So 64 columns are added up before anything becomes 32 bits: 72 vector instructions for 512 products, not 96. It
// does two rows at once, for more there are not enough registers, and then the same frames with the other two
static void deep4(const struct rows *r, const struct four *f, long groups)
{
    const size_t most_ = r->wide & ~(size_t)63;
    for (; groups; groups--, f++) {
        const int32x4_t none = vdupq_n_s32(0);
        int32x4_t first[4];                                    // rows 0 and 1 of each frame, two sums for either. Rows 2 and 3 are in a to d
        i4 sum[4];
        v4 y[4], by[4];
        register int32x4_t a __asm__("v0") = none, b __asm__("v1") = none, c __asm__("v2") = none, d __asm__("v3") = none;
        if (most_) {
            const int8_t *w = r->w, *then = w + 2 * DEEP, *y0 = f->x[0], *y1 = f->x[1], *y2 = f->x[2], *y3 = f->x[3];
            size_t at = 0;
            long half = 2;
            __asm__ volatile(
                "ldp d16, d17, [%[y0]]\n movi v4.16b, #0\n ldp d18, d19, [%[y1]]\n movi v5.16b, #0\n ldp d20, d21, [%[y2]]\n"
                "movi v6.16b, #0\n ldp d22, d23, [%[y3]]\n movi v7.16b, #0\n ldp d24, d25, [%[w]]\n ldp d28, d29, [%[w], 16]\n"
                "ldp d26, d27, [%[w], 32]\n ldp d30, d31, [%[w], 48]\n"
                DEEP_A53
                "addp v0.4s, v0.4s, v4.4s\n subs %[half], %[half], 1\n addp v1.4s, v1.4s, v5.4s\n addp v2.4s, v2.4s, v6.4s\n"
                "addp v3.4s, v3.4s, v7.4s\n b.eq 2f\n"         // the loop has loaded what comes first again: the frames, and the weights of "then"
                "stp q0, q1, [%[first]]\n movi v0.16b, #0\n movi v1.16b, #0\n stp q2, q3, [%[first], 32]\n movi v2.16b, #0\n"
                "movi v3.16b, #0\n movi v4.16b, #0\n movi v5.16b, #0\n movi v6.16b, #0\n movi v7.16b, #0\n b 1b\n 2:\n"
                : [w] "+&r"(w), [at] "+&r"(at), [half] "+&r"(half), [y0] "+&r"(y0), [y1] "+&r"(y1), [y2] "+&r"(y2), [y3] "+&r"(y3),
                  "+w"(a), "+w"(b), "+w"(c), "+w"(d)
                : [most] "r"(most_), [then] "r"(then), [x0] "r"(f->x[0]), [x1] "r"(f->x[1]), [x2] "r"(f->x[2]), [x3] "r"(f->x[3]),
                  [first] "r"(first)
                : "cc", "memory", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19",
                  "v20", "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31");
        } else EACH(first[k] = none)
        const int32x4_t second[4] = { a, b, c, d };
        EACH(sum[k] = (i4)vpaddq_s32(first[k], second[k]))
        if (most_ < r->wide)                                   // 32 columns are left
            for (int k = 0; k < 4; k++) {
                i4 rest;
                whole1(r->w + most_ * ROWS, f->x[k] + most_, r->wide - most_, &rest);
                sum[k] += rest;
            }
        // what finish() does, for all four side by side: each step waits several clocks for the one before
        EACH(sum[k] -= *(const i4 *)(r->sums + ROWS) * (i4)vdupq_n_s32(f->zero[k]))
        EACH(by[k] = *(const v4 *)r->scale * ALL(f->scale[k]))
        EACH(y[k] = __builtin_convertvector(sum[k], v4))
        EACH(y[k] = y[k] * by[k] + *(const v4 *)r->offset)
        EACH(*(v4 *)(f->y[k] + r->row) = y[k])
    }
}
#else
typedef int8_t b16 __attribute__((vector_size(16), may_alias));
typedef int16_t h16 __attribute__((vector_size(32)));
typedef int32_t i8 __attribute__((vector_size(32)));
typedef uint32_t u8 __attribute__((vector_size(32)));
TIGHT void products(i8 *sum, b16 a, b16 b)                     // 16 of them, each two beside each other added up
{
    const h16 p = __builtin_convertvector(a, h16) * __builtin_convertvector(b, h16);
    *sum += ((i8)((u8)(i8)p << 16) >> 16) + ((i8)p >> 16);
}
TIGHT int32_t all_of(const i8 *x) { return (*x)[0] + (*x)[1] + (*x)[2] + (*x)[3] + (*x)[4] + (*x)[5] + (*x)[6] + (*x)[7]; }

static void halves1(const int8_t *w, const int8_t *x, size_t wide, i4 *to)
{
    for (int r = 0; r < ROWS; r++) {
        i8 sum = { 0 };
        for (size_t c = 0; c < wide; c += DEEP) {
            const b16 *a = (const b16 *)(x + c), *b = (const b16 *)(w + c * ROWS + r * DEEP);
            products(&sum, a[0] + b[1], a[1] + b[0]);
        }
        (*to)[r] = all_of(&sum);
    }
}

static void whole1(const int8_t *w, const int8_t *x, size_t wide, i4 *to)
{
    for (int r = 0; r < ROWS; r++) {
        i8 sum = { 0 };
        for (size_t c = 0; c < wide; c += DEEP) {
            const b16 *a = (const b16 *)(x + c), *b = (const b16 *)(w + c * ROWS + r * DEEP);
            products(&sum, a[0], b[0]);
            products(&sum, a[1], b[1]);
        }
        (*to)[r] = all_of(&sum);
    }
}

static void halves4(const struct rows *r, const struct four *f, long groups)
{
    i4 sum;
    for (long i = 0; i < 4 * groups; i++) halves1(r->w, f[i / 4].x[i % 4], r->wide, &sum), finish(r, f + i / 4, (int)(i % 4), sum, true);
}

static void whole4(const struct rows *r, const struct four *f, long groups)
{
    i4 sum;
    for (long i = 0; i < 4 * groups; i++) whole1(r->w, f[i / 4].x[i % 4], r->wide, &sum), finish(r, f + i / 4, (int)(i % 4), sum, false);
}
#define halves4_a53 halves4
#define deep4 halves4
#define whole4_a53 whole4
#endif

static void multiply_whole(const struct matrix *m, const struct input *x, float *y, size_t step, int from, int to)
{
    static const float none[ROWS] __attribute__((aligned(16)));
    enum { GROUPS = 16 };
    const int near = most(4, least(4 * GROUPS, 8192 / m->wide & ~3));                              // so many frames stay in the first cache
    for (int first = 0; first < x->frames; first += near) {
        const int n = least(near, x->frames - first), groups = (n + 3) / 4;
        struct four f[GROUPS];
        for (int t = 0; t < 4 * groups; t++) {
            const int k = t % 4, at = first + least(t, n - 1);
            struct four *g = f + t / 4;
            g->x[k] = x->q + (size_t)at * x->step;
            g->y[k] = y + (size_t)at * step;
            g->zero[k] = x->zero[at];
            g->scale[k] = x->scale[at];
            g->sum[k] = (i4){ x->sum[at], x->sum[at], x->sum[at], x->sum[at] };
        }
        for (int row = from; row < to; row += ROWS) {
            const struct rows r = { (const int8_t *)m->values + (size_t)row * (size_t)m->wide, m->sums + 2 * row, m->scale + row,
                                    m->offset ? m->offset + row : none, (size_t)row, (size_t)m->wide };
            const int full = n / 4 + (n % 4 > 1);
            const int loop = ways[m->way];
            if (full) (m->way == WHOLE ? loop ? whole4_a53 : whole4 : loop == DEEP_LOOP ? deep4 : loop ? halves4_a53 : halves4)(&r, f, full);
            if (n % 4 == 1) {
                i4 sum;
                (m->way == WHOLE ? whole1 : halves1)(r.w, f[n / 4].x[0], r.wide, &sum);
                finish(&r, f + n / 4, 0, sum, m->way == HALVES);
            }
        }
    }
}

void multiply(const struct matrix *m, const struct input *x, float *y, size_t step, int from, int to, float *room)
{
    if (m->way == FLOATS) multiply_floats(m, x, y, step, from, to, room);
    else multiply_whole(m, x, y, step, from, to);
}

// ---- which loops, see loops.h: a matrix with random weights times 16 frames

enum { HIGH = 128, LONG = 256, SEEN = 16 };                    // the weights are 32 KB, about as much as a piece of the model
struct trial {
    uint8_t weights[HIGH * LONG];
    int8_t q[SEEN * LONG];
    float f[SEEN * LONG], y[LOOPS][SEEN * HIGH], scale[HIGH], offset[HIGH], room[BAND * PART], frame_scale[SEEN];
    int32_t zero[SEEN], sum[SEEN], sums[2 * HIGH];
    struct matrix m;
    struct input x;
} __attribute__((aligned(LINE)));
size_t math_race_size(void) { return sizeof(struct trial); }

static void try_matrix(void *context, int way)
{
    struct trial *t = context;
    ways[t->m.way] = way;
    for (int i = 0; i < 3; i++) multiply(&t->m, &t->x, t->y[way], HIGH, 0, t->m.rows, t->room);
}

void math_race(struct race r[MATH_RACES], void *room, race_clock *clock)
{
    static const char *const name[MATH_RACES] = { "floats", "whole", "halves" };
    struct trial *t = room;
    uint32_t dice = 1;
#define DICE (dice = dice * 1664525 + 1013904223, (int32_t)dice)
    for (int way = 0; way < MATH_RACES; way++) {
        const int rows = way == FLOATS ? HIGH / 4 : HIGH;
        for (int i = 0; i < rows * LONG; i++) {
            if (way == FLOATS) ((float *)(void *)t->weights)[i] = (float)DICE / 2147483648.0f;
            else t->weights[i] = (uint8_t)(int8_t)(DICE / (way == HALVES ? 34087042 : 16909321));
        }
        if (way == WHOLE) t->weights[0] = 127;
        for (int i = 0; i < HIGH; i++) t->scale[i] = 0.01f, t->offset[i] = (float)i;
        t->m = (struct matrix){ .values = t->weights, .scale = t->scale, .offset = t->offset, .rows = rows, .cols = LONG, .wide = LONG,
                                .format = way == FLOATS ? F32 : I8, .pack = way == FLOATS ? BAND : ROWS, .deep = way == FLOATS ? 1 : DEEP,
                                .group = way == FLOATS ? 0 : LONG };
        matrix_look(&t->m, t->sums);
        t->x = (struct input){ SEEN, LONG, t->f, t->q, t->frame_scale, t->zero, t->sum };
        for (int k = 0; k < SEEN; k++) {
            for (int i = 0; i < LONG; i++) t->room[i] = (float)DICE / 2147483648.0f;
            feed(&t->m, &t->x, k, t->room);
        }
        r[way].name = name[way];
        memset(t->y, 0, sizeof t->y);
        race(r + way, way == HALVES ? 3 : 2, try_matrix, t, clock);
        bool same[LOOPS];
        for (int i = 0; i < LOOPS; i++) same[i] = !memcmp(t->y[0], t->y[i], sizeof t->y[0]);
        ways[way] = race_won(r + way, same[A53_LOOP], same[DEEP_LOOP]);
    }
#undef DICE
}
