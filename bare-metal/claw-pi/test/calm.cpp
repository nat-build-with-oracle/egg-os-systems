// src/calm.h on this computer: how long the way takes, never past the aim, no jolt, and the same at 30 and 60 pictures a second. test/bars.sh
#include "../src/calm.h"
#include <stdio.h>
#include <string.h>
static int bad;
static void see(const char *what, bool good) { printf("%s  %s\n", good ? "ok " : "BAD", what); bad += !good; }

int main()
{
    printf("\nHow the orb moves\n");
    float way[2][4][400];                                      // up and down for 2 s each, every 1/30 s: a line, and a light
    double done[2][2] = { };
    float most = 0, least = 1, step[2] = { };
    for (int k = 0; k < 2; k++) {
        const int fps = k ? 60 : 30;
        static struct calm c;
        memset(&c, 0, sizeof c);
        float before = 0;
        for (int i = 0; i < 4 * fps; i++) {
            const bool up = i < 2 * fps;
            unsigned char s[256];
            memset(s, up ? 255 : 0, sizeof s);
            float light[4] = { (float)up, (float)up, (float)up, (float)up };
            float *const four[4] = { &light[0], &light[1], &light[2], &light[3] };
            calm_moves(&c, s, four, 1.f / fps, 220, 800);
            const float at = c.line[7].at, t = (float)(i % (2 * fps) + 1) / fps;
            if ((up ? at >= .9f : at <= .1f) && !done[k][!up]) done[k][!up] = t;
            most = fmaxf(most, at), least = fminf(least, at);
            if (!k) step[!up] = fmaxf(step[!up], fabsf(at - before));
            before = at;
            if (i % (fps / 30) == fps / 30 - 1) way[k][0][i / (fps / 30)] = at, way[k][1][i / (fps / 30)] = light[2];
        }
    }
    float apart = 0;
    for (int i = 0; i < 120; i++) for (int j = 0; j < 2; j++) apart = fmaxf(apart, fabsf(way[0][j][i] - way[1][j][i]));
    printf("nine tenths up after %.0f ms, down after %.0f ms; the largest step of a picture at 30 a second: %.0f and %.0f %%\n", done[1][0] * 1000, done[1][1] * 1000, step[0] * 100, step[1] * 100);
    see("up in 220 ms, down in 800 ms, to a sixtieth of a second", fabs(done[1][0] - .22) < .018 && fabs(done[1][1] - .8) < .018);
    see("never past its aim", most <= 1.0001f && least >= -.0001f);
    see("30 pictures a second move as 60 do", apart < .002f);
    see("no jolt: less than a quarter of the way in one picture", step[0] < .25f && step[1] < .1f);
    static struct calm c;                                      // the clock stands still, or jumps
    unsigned char s[256];
    memset(s, 255, sizeof s);
    float x[4] = { 1, 1, 1, 1 };
    float *const four[4] = { &x[0], &x[1], &x[2], &x[3] };
    calm_moves(&c, s, four, 0, 220, 800);
    const bool still = s[9] == 0 && x[1] == 0;
    memset(s, 255, sizeof s), x[1] = 1;
    calm_moves(&c, s, four, 3600, 20, 20);
    see("a clock that stands still or jumps an hour", still && s[9] == 255 && x[1] > .999f);
    return bad > 0;
}
