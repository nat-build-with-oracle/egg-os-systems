// G.722: a voice as wide as a room gives it, up to 7000 Hz, in as many bits as a telephone takes for 3400. 16000 samples a second, 64 kbit/s, no delay worth
// speaking of, and every browser has it. Written after ITU-T Recommendation G.722 (09/2012); ../test/g722.c holds it against another one, bit for bit.
//
// Two samples make one byte. A pair of mirror filters cuts the sound at 4000 Hz: the lower half gets 6 of the 8 bits, the upper one 2. In each half only the
// difference to what was expected goes over the wire, in steps that grow and shrink with it. Both sides expect the same, as both know only what was sent: so a
// lost packet is forgotten after a while.
#pragma once
#include <stdint.h>
#include <string.h>

struct g722_half {
    int expects, zero, scale, step;                            // the next value; the part of it that comes from the six last differences; how large the differences are, as a logarithm, and as a number
    int is[3], sum[3], pole[3], was[7], weight[7];             // the last values; the same without what the poles add; two poles; six differences and their weights. [0]: of this moment
};
struct g722 { struct g722_half half[2]; int line[24]; };       // one for each direction

static inline void g722_begin(struct g722 *g) { memset(g, 0, sizeof *g), g->half[0].step = 32, g->half[1].step = 8; }

static inline int g722_16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline int g722_part(int v, int of) { return (v * of) >> 15; }

static const int16_t g722_mirror[12] = { 3, -11, 12, 32, -210, 951, 3876, -805, 362, -156, 53, -11 };       // each second one of 24, the others are the same backwards

// A difference has come: learn from it, and say what is expected next. Block 4 of the Recommendation
static inline void g722_learn(struct g722_half *h, int d)
{
    h->was[0] = d, h->is[0] = g722_16(h->expects + d), h->sum[0] = g722_16(h->zero + d);
    const int s0 = h->sum[0] < 0, s1 = h->sum[1] < 0, s2 = h->sum[2] < 0;
    int up = g722_16(h->pole[1] * 4), two = g722_16(s0 == s1 ? -up : up) >> 7;
    two += (s0 == s2 ? 128 : -128) + g722_part(h->pole[2], 32512);
    two = two > 12288 ? 12288 : two < -12288 ? -12288 : two;
    int one = g722_16((s0 == s1 ? 192 : -192) + g722_part(h->pole[1], 32640));
    const int most = g722_16(15360 - two);
    h->pole[1] = one > most ? most : one < -most ? -most : one, h->pole[2] = two;
    for (int i = 6; i; i--) h->weight[i] = g722_16((d ? (h->was[i] < 0) == (d < 0) ? 128 : -128 : 0) + g722_part(h->weight[i], 32640));
    memmove(h->was + 1, h->was, 6 * sizeof *h->was), memmove(h->is + 1, h->is, 2 * sizeof *h->is), memmove(h->sum + 1, h->sum, 2 * sizeof *h->sum);
    const int poles = g722_16(g722_part(h->pole[1], g722_16(2 * h->is[1])) + g722_part(h->pole[2], g722_16(2 * h->is[2])));
    h->zero = 0;
    for (int i = 6; i; i--) h->zero += g722_part(h->weight[i], g722_16(2 * h->was[i]));
    h->zero = g722_16(h->zero), h->expects = g722_16(poles + h->zero);
}

// How large the next differences may be. Block 3
static inline void g722_grow(struct g722_half *h, int by, int most, int shift)
{
    static const int16_t power[32] = { 2048, 2093, 2139, 2186, 2233, 2282, 2332, 2383, 2435, 2489, 2543, 2599, 2656, 2714, 2774, 2834,
                                       2896, 2960, 3025, 3091, 3158, 3228, 3298, 3371, 3444, 3520, 3597, 3676, 3756, 3838, 3922, 4008 };
    const int s = ((h->scale * 127) >> 7) + by;
    h->scale = s < 0 ? 0 : s > most ? most : s;
    const int down = shift - (h->scale >> 11), p = power[h->scale >> 6 & 31];
    h->step = (down < 0 ? p << -down : p >> down) * 4;
}

// What both sides make of the bits: the difference in each half. low: the upper 4 of its 6 bits, the other two only make the sound finer
static inline int g722_low(struct g722_half *h, int low)
{
    static const int16_t size[16] = { 0, -20456, -12896, -8968, -6288, -4240, -2584, -1200, 20456, 12896, 8968, 6288, 4240, 2584, 1200, 0 };
    static const int16_t grows[16] = { -60, 3042, 1198, 538, 334, 172, 58, -30, 3042, 1198, 538, 334, 172, 58, -30, -60 };
    const int d = g722_part(h->step, size[low]);
    g722_grow(h, grows[low], 18432, 8), g722_learn(h, d);
    return d;
}
static inline int g722_high(struct g722_half *h, int high)
{
    static const int16_t size[4] = { -7408, -1616, 7408, 1616 }, grows[4] = { 798, -214, 798, -214 };
    const int d = g722_part(h->step, size[high]);
    g722_grow(h, grows[high], 22528, 10), g722_learn(h, d);
    return d;
}

static inline void g722_code(struct g722 *g, const int16_t *from, int bytes, uint8_t *to)          // 2 samples -> 1 byte
{
    static const int16_t edge[30] = { 0, 35, 72, 110, 150, 190, 233, 276, 323, 370, 422, 473, 530, 587, 650, 714, 786, 858, 940, 1023, 1121, 1219, 1339, 1458, 1612, 1765, 1980, 2195, 2557, 2919 };
    for (int n = 0; n < bytes; n++) {
        memmove(g->line, g->line + 2, 22 * sizeof *g->line), g->line[22] = from[2 * n], g->line[23] = from[2 * n + 1];
        int a = 0, b = 0;
        for (int i = 0; i < 12; i++) a += g->line[2 * i] * g722_mirror[i], b += g->line[2 * i + 1] * g722_mirror[11 - i];
        struct g722_half *low = &g->half[0], *high = &g->half[1];
        const int l = g722_16(((b + a) >> 14) - low->expects), h = g722_16(((b - a) >> 14) - high->expects);
        int k = 1;
        for (const int size = l < 0 ? ~l : l; k < 30 && size >= (edge[k] * low->step) >> 12; ) k++;
        const int six = l < 0 ? k < 3 ? 64 - k : 34 - k : 62 - k, far = (h < 0 ? ~h : h) >= (564 * high->step) >> 12, two = h < 0 ? !far : 3 - far;
        g722_low(low, six >> 2), g722_high(high, two);
        to[n] = (uint8_t)(two << 6 | six);
    }
}

static inline void g722_sound(struct g722 *g, const uint8_t *from, int bytes, int16_t *to)         // 1 byte -> 2 samples
{
    static const int16_t size[64] = {
        -136, -136, -136, -136, -24808, -21904, -19008, -16704, -14984, -13512, -12280, -11192, -10232, -9360, -8576, -7856, -7192, -6576, -6000, -5456, -4944, -4464, -4008, -3576,
        -3168, -2776, -2400, -2032, -1688, -1360, -1040, -728, 24808, 21904, 19008, 16704, 14984, 13512, 12280, 11192, 10232, 9360, 8576, 7856, 7192, 6576, 6000, 5456, 4944, 4464,
        4008, 3576, 3168, 2776, 2400, 2032, 1688, 1360, 1040, 728, 432, 136, -432, -136,
    };
    for (int n = 0; n < bytes; n++) {
        struct g722_half *low = &g->half[0], *high = &g->half[1];
        int l = low->expects + g722_part(low->step, size[from[n] & 63]), h = high->expects;
        g722_low(low, from[n] >> 2 & 15), h += g722_high(high, from[n] >> 6);
        l = l > 16383 ? 16383 : l < -16384 ? -16384 : l, h = h > 16383 ? 16383 : h < -16384 ? -16384 : h;
        memmove(g->line, g->line + 2, 22 * sizeof *g->line), g->line[22] = l + h, g->line[23] = l - h;
        int a = 0, b = 0;
        for (int i = 0; i < 12; i++) a += g->line[2 * i] * g722_mirror[i], b += g->line[2 * i + 1] * g722_mirror[11 - i];
        to[2 * n] = (int16_t)g722_16(b >> 11), to[2 * n + 1] = (int16_t)g722_16(a >> 11);
    }
}
