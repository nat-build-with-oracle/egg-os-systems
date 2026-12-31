// The time of a frame: a ball that is where it has to be at the moment when its picture comes on the monitor. So it runs evenly, however long a picture takes
#include "pi.h"
#include <math.h>
#include <stdio.h>

enum { W = 320, H = 180, R = 14 };
static uint32_t picture[H][W];

int main(void)
{
    const uint64_t begin = pi_frame();
    uint64_t last = begin;
    unsigned pictures = 0;
    double longest = 0;
    for (;;) {
        const uint64_t at = pi_frame();                        // for this moment it is drawn
        const double t = (double)(at - begin) / 1e9, ms = (double)(at - last) / 1e6;
        if (ms > longest) longest = ms;
        last = at;
        if (t > 10) break;
        const double x = W / 2 + (W / 2 - R - 4) * sin(t * 1.7), y = H - R - 12 - (H - 2 * R - 24) * fabs(sin(t * 3));
        for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) picture[j][i] = j > H - 12 ? 0x2a3f5f : 0x0b1020;
        for (int j = -R; j <= R; j++)
            for (int i = -R; i <= R; i++) {
                const int px = (int)x + i, py = (int)y + j;
                if (i * i + j * j <= R * R && px >= 0 && px < W && py >= 0 && py < H) picture[py][px] = 0xffb469 - (uint32_t)(i + j + 2 * R) * 0x010201;
            }
        if (pi_show(&picture[0][0], W, H)) return puts("there is no monitor"), 1;
        pictures++;
    }
    printf("%u pictures in 10 s, and never more than %.1f ms from one to the next\n", pictures, longest);
}
