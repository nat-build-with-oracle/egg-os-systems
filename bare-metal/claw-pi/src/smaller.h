// One row of a picture for an H.264 encoder out of "rows" rows of the monitor, "factor" pixels of it for one of ours, each way: the mean of all of them. The colours as
// BT.601 with 16 to 235, as every decoder expects them in a small picture; those of a row (u, v) only for each second one, NULL: none. w is a multiple of 16.
// For one and for two pixels there is a way with the registers of an ARM, eight or sixteen at a time; row_plain() is the same slowly, for all others and for the test
#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

static inline void row_plain(const uint32_t *const *from, int rows, int factor, int w, uint8_t *to, uint8_t *u, uint8_t *v)
{
    const int all = rows * factor;
    int before[3] = { 0, 0, 0 };
    for (int x = 0; x < w; x++) {
        int c[3] = { all / 2, all / 2, all / 2 };              // blue, green, red
        for (int j = 0; j < rows; j++)
            for (int i = 0; i < factor; i++)
                for (int k = 0; k < 3; k++) c[k] += (int)(from[j][x * factor + i] >> 8 * k & 255);
        for (int k = 0; k < 3; k++) c[k] /= all;
        to[x] = (uint8_t)(((66 * c[2] + 129 * c[1] + 25 * c[0] + 128) >> 8) + 16);
        if (u && x & 1) {
            for (int k = 0; k < 3; k++) c[k] = (c[k] + before[k] + 1) >> 1;
            u[x / 2] = (uint8_t)(((112 * c[0] - 74 * c[1] - 38 * c[2] + 128) >> 8) + 128), v[x / 2] = (uint8_t)(((112 * c[2] - 94 * c[1] - 18 * c[0] + 128) >> 8) + 128);
        }
        for (int k = 0; k < 3; k++) before[k] = c[k];
    }
}

static inline void row_smaller(const uint32_t *const *from, int rows, int factor, int w, uint8_t *to, uint8_t *u, uint8_t *v)
{
#ifdef __ARM_NEON
    if (factor == 1) {
        const uint8_t *a = (const uint8_t *)from[0];
        for (int x = 0; x < w; x += 16, a += 64) {
            const uint8x16x4_t p = vld4q_u8(a);                // blue, green, red
            const uint16x8_t low = vmlal_u8(vmlal_u8(vmull_u8(vget_low_u8(p.val[2]), vdup_n_u8(66)), vget_low_u8(p.val[1]), vdup_n_u8(129)), vget_low_u8(p.val[0]), vdup_n_u8(25));
            const uint16x8_t high = vmlal_u8(vmlal_u8(vmull_u8(vget_high_u8(p.val[2]), vdup_n_u8(66)), vget_high_u8(p.val[1]), vdup_n_u8(129)), vget_high_u8(p.val[0]), vdup_n_u8(25));
            vst1q_u8(to + x, vaddq_u8(vcombine_u8(vrshrn_n_u16(low, 8), vrshrn_n_u16(high, 8)), vdupq_n_u8(16)));
            if (!u) continue;
            int16x8_t c[3];
            for (int i = 0; i < 3; i++) c[i] = vreinterpretq_s16_u16(vrshrq_n_u16(vpaddlq_u8(p.val[i]), 1));
            const int16x8_t cu = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(c[0], 112), c[1], -74), c[2], -38), cv = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(c[2], 112), c[1], -94), c[0], -18);
            vst1_u8(u + x / 2, vadd_u8(vreinterpret_u8_s8(vrshrn_n_s16(cu, 8)), vdup_n_u8(128)));
            vst1_u8(v + x / 2, vadd_u8(vreinterpret_u8_s8(vrshrn_n_s16(cv, 8)), vdup_n_u8(128)));
        }
        return;
    }
    if (factor == 2) {
        const uint8_t *a = (const uint8_t *)from[0], *b = (const uint8_t *)from[rows > 1];
        for (int x = 0; x < w; x += 8, a += 64, b += 64) {
            const uint8x16x4_t p = vld4q_u8(a), q = vld4q_u8(b);
            uint16x8_t c[3];
            for (int i = 0; i < 3; i++) c[i] = vrshrq_n_u16(vaddq_u16(vpaddlq_u8(p.val[i]), vpaddlq_u8(q.val[i])), 2);
            const uint16x8_t light = vmlaq_n_u16(vmlaq_n_u16(vmulq_n_u16(c[2], 66), c[1], 129), c[0], 25);
            vst1_u8(to + x, vadd_u8(vrshrn_n_u16(light, 8), vdup_n_u8(16)));
            if (!u) continue;
            int16x4_t d[3];
            for (int i = 0; i < 3; i++) d[i] = vreinterpret_s16_u16(vrshrn_n_u32(vpaddlq_u16(c[i]), 1));
            const int16x4_t cu = vmla_n_s16(vmla_n_s16(vmul_n_s16(d[0], 112), d[1], -74), d[2], -38), cv = vmla_n_s16(vmla_n_s16(vmul_n_s16(d[2], 112), d[1], -94), d[0], -18);
            const uint8x8_t both = vadd_u8(vreinterpret_u8_s8(vrshrn_n_s16(vcombine_s16(cu, cv), 8)), vdup_n_u8(128));
            uint32_t out[2];
            vst1_u8((uint8_t *)out, both);
            __builtin_memcpy(u + x / 2, out, 4), __builtin_memcpy(v + x / 2, out + 1, 4);
        }
        return;
    }
#endif
    row_plain(from, rows, factor, w, to, u, v);
}
