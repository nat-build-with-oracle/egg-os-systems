// The loops that exist more than once (src/core/loops.h) give the same bits: whole pictures, and products for random weights in many shapes
#include "../../src/core/ears-in.h"
#include "../../src/core/flow.h"
#include "../../src/core/loops.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t dice = 1;
static int32_t roll(void) { return (int32_t)(dice = dice * 1664525 + 1013904223); }
static uint64_t ticks(void)                                    // us
{
    uint64_t t, rate;
    __asm__ volatile("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r"(t), "=r"(rate));
    return t * 1000 / (rate / 1000);
}

static int pictures(int width, int height)
{
    unsigned char spectrum[256];
    for (int i = 0; i < 256; i++) spectrum[i] = (unsigned char)(i * 37);
    uint32_t *to = malloc((size_t)width * (size_t)height * 4);
    struct flow *f = flow_start(aligned_alloc(64, (flow_size(width, height) + 63) / 64 * 64), width, height);
    int n = 0, wrong = 0;
    for (int cell = 2; cell <= 8; cell *= 2)
        for (int i = 0; i < 12; i++, n++) {
            const struct flow_look l = { .time = (float)i * 7.7f, .level = (float)(i % 4) * .3f, .peak = (float)(i % 3) * .4f, .bass = (float)(i % 5) * .2f,
                .voice = (float)(i % 2) * .8f, .flip = (float)(i % 3) * .5f, .box = (float)(i % 3) * .5f, .power = i % 4 == 3 ? .6f : 0, .spectrum = spectrum,
                .rest = .3f, .breath = .4f };
            uint64_t sum[2];
            flow_quality(f, cell);
            for (int way = 0; way < 2; way++) {
                flow_way(way);
                memset(to, 0xaa, (size_t)width * (size_t)height * 4);
                flow_one(f, &l, to, (size_t)width * 4);
                sum[way] = 14695981039346656037u;              // FNV-1a, a pixel at a time
                for (int k = 0; k < width * height; k++) sum[way] = (sum[way] ^ to[k]) * 1099511628211u;
            }
            wrong += sum[0] != sum[1];
            if (i == 7) printf("        %d x %d, soft parts of %d, look %d: checksum %016lx and %016lx\n", width, height, cell, i, sum[0], sum[1]);
        }
    printf("%s %d pictures of %d x %d are the same with both loops for the dots\n", wrong ? "FAILED " : "ok     ", n, width, height);
    return wrong;
}

#define APART __attribute__((aligned(64)))
static int products(void)
{
    static uint8_t values[2560 * 32 * 4] APART;
    static float x[2560] APART, f[24 * 2560] APART, y[LOOPS][24 * 64] APART, scale[64] APART, offset[64] APART, room[BAND * PART] APART, frame_scale[24] APART;
    static int8_t q[24 * 2560] APART;
    static int32_t zero[24] APART, sum[24] APART, sums[128] APART;
    static const char *const name[] = { "floats", "whole numbers", "halves" };
    // the models have 256, 512, 640, 1024, 2048 and 2560
    static const int shape[] = { 32, 64, 96, 128, 160, 192, 224, 256, 512, 544, 640, 768, 1024, 1280, 1312, 1536, 1792, 2048, 2560 };
    int wrong = 0;
    for (int way = 0; way < 3; way++) {
        const int loops = way == HALVES ? 3 : 2;
        int n = 0, bad = 0;
        for (size_t s = 0; s < sizeof shape / sizeof *shape; s++)
            for (int frames = 1; frames <= 24; frames += frames < 9 ? 1 : 5, n++) {
                const int rows = 32, cols = shape[s];
                for (int i = 0; i < rows * cols; i++) {
                    if (way == FLOATS) ((float *)(void *)values)[i] = (float)roll() / 2147483648.0f;
                    else values[i] = (uint8_t)(int8_t)(roll() / (way == HALVES ? 34087042 : 16909321));
                }
                if (way == WHOLE) values[0] = 127;
                for (int r = 0; r < rows; r++) scale[r] = (float)roll() / 2147483648.0f, offset[r] = (float)roll() / 2147483648.0f;
                struct matrix m = { .values = values, .scale = scale, .offset = offset, .rows = rows, .cols = cols, .wide = cols, .format = way == FLOATS ? F32 : I8,
                                    .pack = way == FLOATS ? 8 : 4, .deep = way == FLOATS ? 1 : 32, .group = way == FLOATS ? 0 : cols };
                matrix_look(&m, sums);
                bad += (int)m.way != way;
                const struct input in = { frames, 2560, f, q, frame_scale, zero, sum };
                for (int t = 0; t < frames; t++) {
                    for (int c = 0; c < cols; c++) x[c] = (float)roll() / 2147483648.0f * (float)(t + 1);
                    feed(&m, &in, t, x);
                }
                for (int k = 0; k < loops; k++) {
                    math_way(way, k);
                    memset(y[k], 0xaa, sizeof y[k]);
                    multiply(&m, &in, y[k], 64, 0, rows, room);
                }
                for (int k = 1; k < loops; k++) bad += memcmp(y[0], y[k], sizeof y[0]) != 0;
            }
        printf("%s %d products with %s are the same with all %d loops\n", bad ? "FAILED " : "ok     ", n, name[way], loops);
        wrong += bad;
    }

    // The ends of what can occur, weights of 63 and inputs of 64, where a sum of 16 bits has the least room. The right answer comes from plain C. Then a
    // weight of 64: with that no loop of the halves may run. And at last inputs that are broken
    int n = 0, bad = 0, refused = 0;
    enum { ROWS = 8, FRAMES = 4 };
    for (int cols = 32; cols <= 2048; cols *= 2)
        for (int look = 0; look < 16; look++, n++) {
            int8_t *w = (int8_t *)values;
            for (int i = 0; i < ROWS * cols; i++) w[i] = (int8_t)(look & 4 ? roll() < 0 ? 63 : -63 : look & 1 ? 63 : -63);
            for (int i = 0; i < FRAMES * 2560; i++) q[i] = (int8_t)(look & 8 ? roll() < 0 ? 64 : -64 : look & 2 ? 64 : -64);
            struct matrix m = { .values = values, .scale = scale, .rows = ROWS, .cols = cols, .wide = cols, .format = I8, .pack = 4, .deep = 32, .group = cols };
            for (int r = 0; r < ROWS; r++) scale[r] = 1;
            for (int t = 0; t < FRAMES; t++) {
                frame_scale[t] = 1, zero[t] = t % 2 ? 64 : -64, sum[t] = 0;
                for (int c = 0; c < cols; c++) if (c % 32 < 16) sum[t] += q[t * 2560 + c] * q[t * 2560 + c + 16];
            }
            matrix_look(&m, sums);
            const struct input in = { FRAMES, 2560, f, q, frame_scale, zero, sum };
            bad += m.way != HALVES;
            for (int k = 0; k < 3; k++) {
                math_way(HALVES, k);
                multiply(&m, &in, y[k], 64, 0, ROWS, room);
                for (int t = 0; t < FRAMES; t++)
                    for (int r = 0; r < ROWS; r++) {
                        int32_t all = 0;
                        for (int c = 0; c < cols; c++) all += (q[t * 2560 + c] - zero[t]) * w[r / 4 * 4 * cols + c / 32 * 128 + r % 4 * 32 + c % 32];
                        bad += y[k][t * 64 + r] != (float)all;
                    }
            }
            w[look * 7] = look % 2 ? 64 : -64;
            matrix_look(&m, sums);
            refused += m.way == WHOLE;
        }
    printf("%s %d products of the largest numbers are right with all 3 loops, and a weight of 64 or -64 is refused %d times\n",
           bad || refused != n ? "FAILED " : "ok     ", n, refused);
    wrong += bad + (refused != n);

    // infinite, no numbers, too large
    static const uint32_t broken[] = { 0x7f800000, 0xff800000, 0x7fc00000, 0x7fc0007f, 0xffc00080, 0x7f7fffff, 0xff7fffff, 0x7a000081, 0xfa00007f };
    const int kinds = sizeof broken / sizeof *broken;
    bad = 0;
    for (int kind = 0; kind < 2 * kinds; kind++) {
        for (int i = 0; i < ROWS * 256; i++) values[i] = (uint8_t)(int8_t)(kind < kinds ? 63 : roll() / 34087042);
        struct matrix m = { .values = values, .scale = scale, .rows = ROWS, .cols = 256, .wide = 256, .format = I8, .pack = 4, .deep = 32, .group = 256 };
        matrix_look(&m, sums);
        const struct input in = { FRAMES, 2560, f, q, frame_scale, zero, sum };
        for (int t = 0; t < FRAMES; t++) {
            for (int c = 0; c < 256; c++) x[c] = t % 2 ? (float)roll() : 1e35f * (float)roll();
            for (int c = 0; c < 256; c += 1 + 17 * t) memcpy(x + c, broken + kind % kinds, 4);
            feed(&m, &in, t, x);
            for (int c = 0; c < 256; c++) bad += q[t * 2560 + c] < -64 || q[t * 2560 + c] > 64;
        }
        for (int k = 0; k < 3; k++) {
            math_way(HALVES, k);
            memset(y[k], 0xaa, sizeof y[k]);
            multiply(&m, &in, y[k], 64, 0, ROWS, room);
            bad += memcmp(y[0], y[k], sizeof y[0]) != 0;
        }
    }
    printf("%s broken inputs stay between -64 and 64, and all 3 loops make the same of them\n", bad ? "FAILED " : "ok     ");
    return wrong + bad;
}

static int rules(void)                                         // who wins a race: made up times
{
    static const struct { uint32_t us[3]; int ways; bool same, deep; int way; } made[] = {
        { { 100, 90, 84 }, 3, true, true, DEEP_LOOP }, { { 100, 70, 80 }, 3, true, true, A53_LOOP }, { { 100, 84, 80 }, 3, true, true, DEEP_LOOP },
        { { 100, 84, 50 }, 3, true, false, A53_LOOP }, { { 100, 50, 84 }, 3, false, true, DEEP_LOOP }, { { 100, 85, 85 }, 3, true, true, OLD_LOOP },
        { { 100, 50, 50 }, 3, false, false, OLD_LOOP }, { { 100, 84, 0 }, 2, true, false, A53_LOOP }, { { 100, 85, 0 }, 2, true, true, OLD_LOOP },
    };
    int bad = 0;
    for (size_t i = 0; i < sizeof made / sizeof *made; i++) {
        struct race r = { .us = { made[i].us[0], made[i].us[1], made[i].us[2] }, .ways = made[i].ways };
        bad += race_won(&r, made[i].same, made[i].deep) != made[i].way || r.way != made[i].way;
    }
    printf("%s a loop wins only with a clear margin and the same bits, and of two such ones the faster\n", bad ? "FAILED " : "ok     ");
    return bad;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    int wrong = rules() + products() + pictures(1280, 720) + pictures(808, 480) + pictures(1366, 400);           // 101 and 171 blocks: one is left over
    struct race r[MATH_RACES + 1];
    void *room = aligned_alloc(64, (flow_race_size() + math_race_size() + 63) / 64 * 64);
    flow_race(r + MATH_RACES, room, ticks);
    math_race(r, room, ticks);
    for (int i = 0; i <= MATH_RACES; i++) {
        bool same = true;
        for (int k = 1; k < r[i].ways; k++) same = same && r[i].same[k];
        printf("%s %s: %u us as always, %u for a Cortex-A53, %u eight deep here, takes number %d\n",
               same ? "ok     " : "FAILED ", r[i].name, r[i].us[0], r[i].us[1], r[i].us[2], r[i].way);
        wrong += !same;
    }
    return wrong != 0;
}
