// ../src/g722.h by itself, and as a program for g722.py, which holds it against ffmpeg:   g722 code < SAMPLES > BYTES   g722 sound < BYTES > SAMPLES   g722 time
#include "../src/g722.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
int main(int n, char **a)
{
    static int16_t x[320];
    static uint8_t b[160];
    static struct g722 g;
    g722_begin(&g);
    if (n > 1 && !strcmp(a[1], "code")) for (size_t k; (k = fread(x, 4, 160, stdin)); ) g722_code(&g, x, (int)k, b), fwrite(b, 1, k, stdout);
    else if (n > 1 && !strcmp(a[1], "sound")) for (size_t k; (k = fread(b, 1, 160, stdin)); ) g722_sound(&g, b, (int)k, x), fwrite(x, 4, k, stdout);
    else if (n > 1 && !strcmp(a[1], "time")) {
        static struct g722 back;
        g722_begin(&back);
        const clock_t t = clock();
        for (int s = 0; s < 50 * 200; s++) { for (int i = 0; i < 320; i++) x[i] = (int16_t)(rand() % 20000 - 10000); g722_code(&g, x, 160, b), g722_sound(&back, b, 160, x); }
        printf("%.2f\n", (double)(clock() - t) / CLOCKS_PER_SEC / 200 * 1000);
    } else return fprintf(stderr, "g722 code|sound|time\n"), 2;
    return 0;
}
