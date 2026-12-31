// 60 pictures of the orb, for test/fire.sh: into a file, and how long they take. WIDTH HEIGHT FLAMES SMALLER [FILE]
#include "flow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
int main(int argc, char **argv)
{
    const int W = atoi(argv[1]), H = atoi(argv[2]); const float power = atof(argv[3]), smaller = atof(argv[4]); FILE *o = argc > 5 ? fopen(argv[5], "wb") : NULL;
    void *m = aligned_alloc(64, (flow_size(W, H) + 63) & ~63ul); struct flow *f = flow_start(m, W, H); uint32_t *px = malloc(W * H * 4); static unsigned char sp[256]; double best = 1e9, all = 0;
    flow_quality(f, getenv("CELL") ? atoi(getenv("CELL")) : 2);                          // 2: as the small orb has it. half.sh wants 8
    for (int i = 0; i < 60; i++) {
        struct flow_look l = {0}; l.time = i * 1.37f; l.level = i % 7 / 9.f; l.voice = i % 5 / 6.f; l.flip = 1; l.power = power < 0 ? (i % 11) / 10.f : power; l.smaller = smaller; l.spectrum = sp; for (int k = 0; k < 256; k++) sp[k] = i % 3 ? (k * 7 + i * 13) % 200 : 0;
        struct timespec a, b; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a); flow_one(f, &l, px, W * 4); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        double t = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6; all += t; if (t < best) best = t; if (o) fwrite(px, 4, (size_t)W * H, o);
    }
    fprintf(o ? stderr : stdout, "%dx%d power %.2f: mean %.2f ms\n", W, H, power, all / 60); return 0;
}
