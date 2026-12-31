// turn.c: a picture of numbers is turned pixel by pixel, the slow way, and compared with what turn_row() gives for each part of it
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 7, H = 5 };
static int failed;

static void check(bool good, const char *what, int turn)
{
    printf("%s %s, %d degrees\n", good ? "ok" : "FAILED", what, turn);
    failed |= !good;
}

static uint32_t slow(const struct canvas *c, int turn, int x, int y)           // what a monitor shows at x, y
{
    static uint32_t from[100], to[100];
    int w = c->w, h = c->h;
    memcpy(from, c->px, (size_t)w * h * 4);
    for (; turn; turn -= 90) {                                 // a quarter to the right: the lower left corner comes to the upper left one
        for (int row = 0; row < w; row++)
            for (int column = 0; column < h; column++) to[row * h + column] = from[(h - 1 - column) * w + row];
        memcpy(from, to, sizeof from);
        const int old = w;
        w = h, h = old;
    }
    return from[y * w + x];
}

int main(void)
{
    uint32_t *px = malloc(W * H * 4);                          // ends where the picture ends
    struct canvas c = { px, W, H };
    for (int i = 0; i < W * H; i++) px[i] = 1000 + i;
    for (int turn = 0; turn < 360; turn += 90) {
        const int w = turn % 180 ? H : W, h = turn % 180 ? W : H;                      // of the monitor
        bool rows = true, inside = true, all = true, back = true;
        for (int i = 0; i < W * H * W * H; i++) {              // every part of the picture, given by two of its corners
            const int x = i % W, y = i / W % H, right = i / (W * H) % W, low = i / (W * H * W);
            if (right < x || low < y) continue;
            const struct rect r = turn_rect((struct rect){ x, y, right - x + 1, low - y + 1 }, turn, W, H);
            inside &= r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h;
            uint64_t want = 0, got = 0;                        // the pixels of this part, as a set
            for (int b = y; b <= low; b++) for (int a = x; a <= right; a++) want |= 1ull << (b * W + a);
            for (int b = r.y; inside && b < r.y + r.h; b++) {
                int step;
                const uint32_t *from = turn_row(&c, turn, r.x, b, &step);
                for (int a = 0; a < r.w; a++) {
                    rows &= from[a * step] == slow(&c, turn, r.x + a, b);
                    got |= 1ull << (from[a * step] - 1000);
                }
            }
            all &= got == want;
        }
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {                      // a finger on this pixel of the monitor
                int at_x = x, end_x = w - 1, at_y = y, end_y = h - 1;
                turn_place(turn, &at_x, &end_x, &at_y, &end_y);
                back &= end_x == W - 1 && end_y == H - 1 && at_x >= 0 && at_y >= 0 && at_x < W && at_y < H &&
                        px[at_y * W + at_x] == slow(&c, turn, x, y);
            }
        }
        check(rows, "the rows of the monitor", turn);
        check(inside && all, "each part is where it belongs, and nothing else", turn);
        check(back, "a finger points at what it touches", turn);
    }
    free(px);
    static const int sizes[][4] = { { 1920, 1080, 1920, 1080 }, { 1280, 720, 1280, 720 }, { 800, 480, 800, 480 }, { 720, 1280, 720, 1280 },
                                    { 1080, 1920, 1080, 1920 }, { 3840, 2160, 1920, 1080 }, { 2160, 3840, 1080, 1920 }, { 2560, 1080, 1920, 810 },
                                    { 1600, 1200, 1440, 1080 }, { 1200, 1600, 1080, 1440 }, { 1280, 1024, 1280, 1024 }, { 1200, 1200, 1080, 1080 },
                                    { 1920, 1200, 1728, 1080 }, { 1200, 1920, 1080, 1728 } };
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        const int *s = sizes[i];
        int w = s[0], h = s[1];
        turn_fit(&w, &h);
        const bool good = w == s[2] && h == s[3];
        printf("%s a monitor of %dx%d gets a picture of %dx%d\n", good ? "ok" : "FAILED", s[0], s[1], w, h);
        failed |= !good;
    }
    return failed;
}
