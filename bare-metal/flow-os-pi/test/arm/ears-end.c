// Does a loop for the Arm read behind the last weights of a matrix? Here they stand at the very end of 2 MB of memory, and no address
// behind that is valid: a read there is an exception, which ends the program with code 99. (A prefetch may point there: that is none.)
// The sanitizers on the computer cannot see it, because other loops run there.
#include "../../src/core/ears-in.h"
#include "../../src/core/loops.h"
#include <stdio.h>
#include <string.h>

__asm__(".balign 2048\nvectors: .rept 16\n mov w0, #0x18\n adr x1, 9f\n hlt #0xf000\n b .\n .balign 8\n"
        "9: .quad 0x20026, 99\n .balign 128\n .endr\n");         // semihosting: the program ends with code 99
extern char vectors[];
#define END ((uint8_t *)0x80200000)
#define APART __attribute__((aligned(64)))

int main(void)
{
    static float x[2048] APART, f[8 * 2048] APART, y[2][8 * 64] APART, scale[64] APART, offset[64] APART, room[BAND * PART] APART;
    static float frame_scale[8] APART;
    static int8_t q[8 * 2048] APART;
    static int32_t zero[8] APART, sum[8] APART, sums[128] APART;
    static uint64_t two[512] __attribute__((aligned(4096)));   // 2 MB each, only the first of them is there
    uint64_t *table;
    __asm__ volatile("msr vbar_el1, %1; isb; mrs %0, ttbr0_el1" : "=&r"(table) : "r"(vectors));
    two[0] = 0x50000000 | 0x705;
    table[2] = (uint64_t)two | 3;
    __asm__ volatile("dsb ish; tlbi vmalle1; dsb ish; isb");
    uint32_t dice = 1;
    int failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int loop = 0; loop < 7; loop++)                       // each way with both of its loops, and the halves with their third one
        for (int cols = 32; cols <= 2048; cols *= 2)
            for (int frames = 1; frames <= 8; frames++) {
                const int way = loop < 6 ? loop % 3 : HALVES;
                math_way(way, loop / 3);
                const int rows = 16;
                const size_t bytes = (size_t)(rows * cols) * (way == FLOATS ? 4 : 1);
                uint8_t *at[2] = { (uint8_t *)0x51000000, END - bytes };
                for (size_t i = 0; i < bytes; i++) {
                    dice = dice * 1664525 + 1013904223;
                    if (way == FLOATS) { if (i % 4 == 0) { float v = (float)(int32_t)dice / 2147483648.0f; memcpy(at[0] + i, &v, 4); } }
                    else at[0][i] = (uint8_t)(int8_t)((int32_t)dice / (way == HALVES ? 34087042 : 16909321));
                }
                if (way == WHOLE) at[0][0] = 127;
                memcpy(at[1], at[0], bytes);
                for (int r = 0; r < rows; r++) scale[r] = 0.01f, offset[r] = (float)r;
                for (int k = 0; k < 2; k++) {
                    struct matrix m = { .values = at[k], .scale = scale, .offset = offset, .rows = rows, .cols = cols, .wide = cols,
                                        .format = way == FLOATS ? F32 : I8, .pack = way == FLOATS ? 8 : 4, .deep = way == FLOATS ? 1 : 32,
                                        .group = way == FLOATS ? 0 : cols };
                    matrix_look(&m, sums);
                    if ((int)m.way != way) printf("FAILED  another way\n"), failed++;
                    const struct input in = { frames, 2048, f, q, frame_scale, zero, sum };
                    for (int t = 0; t < frames; t++) {
                        for (int c = 0; c < cols; c++) x[c] = (float)((c * 7 + t * 13) % 101 - 50);
                        feed(&m, &in, t, x);
                    }
                    memset(y[k], 0, sizeof y[k]);
                    multiply(&m, &in, y[k], 64, 0, rows, room);
                }
                if (memcmp(y[0], y[1], sizeof y[0])) printf("FAILED  way %d, %d columns, %d frames\n", way, cols, frames), failed++;
            }
    printf(failed ? "%d FAILED\n" : "ok      nothing is read behind the last weights\n", failed);
    return failed != 0;
}
