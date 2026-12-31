// Letters, icons, boxes, glass, shadows and pictures: how much they cover, where they end, and what they do with nonsense.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static int failed;
static uint32_t px[400 * 300];
static struct canvas c = { px, 400, 300 };

static void check(const char *what, long got, long least, long most)
{
    const bool good = got >= least && got <= most;
    printf("%s %s: %ld\n", good ? "ok" : "FAILED", what, got);
    if (!good) printf("       wanted %ld to %ld\n", least, most);
    failed |= !good;
}

static void clear(uint32_t color) { for (int i = 0; i < c.w * c.h; i++) px[i] = color; }
static uint32_t at(int x, int y) { return px[y * c.w + x]; }

static long ink(struct rect *r)                                // white on black: how many pixels are covered; r: where
{
    long sum = 0;
    int x0 = c.w, x1 = -1, y0 = c.h, y1 = -1;
    for (int y = 0; y < c.h; y++)
        for (int x = 0; x < c.w; x++) {
            const int p = at(x, y) & 255;
            sum += p;
            if (!p) continue;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    if (r) *r = (struct rect){ x0, y0, x1 - x0 + 1, y1 - y0 + 1 };
    return sum / 255;
}

static void boxes(void)
{
    struct rect r;
    clear(0);
    paint_box(&c, (struct rect){ 10, 20, 100, 50 }, 0, 0xffffff, 0xffffff, 256);
    check("a box of 100 x 50 covers", ink(&r), 5000, 5000);
    check("... and starts at the left at", r.x, 10, 10);
    check("... and is as high as", r.h, 50, 50);
    clear(0);
    paint_box(&c, (struct rect){ 10, 20, 100, 100 }, 50, 0xffffff, 0xffffff, 256);
    check("a round one of 100 x 100 is a circle (7854)", ink(NULL), 7800, 7900);
    clear(0);
    paint_box(&c, (struct rect){ -50, -50, 100, 100 }, 0, 0xffffff, 0xffffff, 256);
    check("a quarter of it is on the canvas", ink(NULL), 2500, 2500);
    clear(0);
    paint_box(&c, (struct rect){ 0, 0, 10, 101 }, 0, 0x000000, 0xffffff, 256);
    check("from black to white: the middle is", at(5, 50) & 255, 120, 134);
    clear(0x808080);
    paint_glass(&c, (struct rect){ 50, 50, 100, 60 }, 10, 8, 0xffffff, 0);
    long changed = 0;
    for (int i = 0; i < c.w * c.h; i++) changed += px[i] != 0x808080;
    check("clear glass on one color changes so many pixels", changed, 0, 0);
    clear(0xffffff);
    paint_shadow(&c, (struct rect){ 100, 100, 100, 100 }, 10, 20, 128);
    check("a shadow in the middle", at(150, 150) & 255, 126, 129);
    check("... on the edge", at(100, 150) & 255, 180, 200);
    check("... and behind its end", at(75, 150) & 255, 255, 255);
}

static void text_(void)
{
    struct rect r;
    clear(0);
    int end = paint_text(&c, 10, 100, 100, true, 0xffffff, "H");
    check("an H of size 100 covers", ink(&r), 2200, 3400);
    check("... it stands on the line, so ends at", r.y + r.h, 100, 101);
    check("... and is as high as (Inter: 727 of 1000)", r.h, 72, 74);
    check("... the next letter begins at", end, 80, 90);
    check("paint_width says the same", paint_width("H", 1, 100, true) - (end - 10), 0, 1);
    check("a clock does not dance: 1:11 and 8:88", paint_width("1:11", 4, 40, false) - paint_width("8:88", 4, 40, false), 0, 0);
    check("one letter of two bytes", paint_width("\xc3\xa9", 2, 100, false) - paint_width("e", 1, 100, false), -3, 3);
    const int unknown = paint_width("?", 1, 100, false);
    check("a character that it does not have", paint_width("\xe0\xb8\x81", 3, 100, false) - unknown, 0, 0);
    check("three bytes that are none", paint_width("\xff\x80\xc3", 3, 100, false) - 3 * unknown, -3, 0);
    clear(0);
    paint_text(&c, -30, 20, 60, false, 0xffffff, "cut off on all sides, and there is much more of it than fits");
    paint_text(&c, 390, 299, 200, false, 0xffffff, "MMM");
    check("text that does not fit", ink(NULL), 100, 20000);
    int empty = 0;
    for (int icon = ICON_PLUG; icon <= ICON_CROSS; icon++) {
        clear(0);
        paint_icon(&c, icon, 100, 100, 100, 0xffffff, 256);
        const long n = ink(&r);
        if (n < 300 || n > 9000 || r.x < 100 || r.y < 100 || r.x + r.w > 201 || r.y + r.h > 201) empty++, printf("icon %d: %ld\n", icon, n);
    }
    check("icons that are empty or larger than they should be", empty, 0, 0);
    // Each icon is the one that its name says: a place that only it covers, and one that it leaves free
    static const struct { enum icon icon; int x, y, free_x, free_y; } look[] = {
        { ICON_PLUG, 50, 95, 10, 50 }, { ICON_PIN, 50, 15, 50, 38 }, { ICON_FIND, 85, 85, 42, 42 }, { ICON_SCREEN, 11, 40, 50, 45 },
        { ICON_CHECK, 43, 65, 50, 20 }, { ICON_CROSS, 50, 50, 50, 20 },
    };
    int wrong = 0;
    for (int i = 0; i < 6; i++) {
        clear(0);
        paint_icon(&c, look[i].icon, 100, 100, 100, 0xffffff, 256);
        wrong += at(100 + look[i].x, 100 + look[i].y) != 0xffffff || at(100 + look[i].free_x, 100 + look[i].free_y);
    }
    check("icons that are not what their name says", wrong, 0, 0);
    clear(0xffffff);
    paint_cat(&c, 100, 20, 250);
    long dark = 0;
    for (int i = 0; i < c.w * c.h; i++) dark += (px[i] & 255) < 128;
    check("the kitten has so many dark pixels", dark, 3000, 9000);
    check("... and nothing beside it", at(99, 150) == 0xffffff && at(262, 150) == 0xffffff && at(180, 19) == 0xffffff && at(180, 270) == 0xffffff, 1, 1);
    clear(0x336699);
    paint_cat(&c, 100, 20, 250);
    check("... where there is no ink, everything stays", at(180, 180), 0x336699, 0x336699);
    clear(0);
    paint_badge(&c, 50, 50, 100);
    ink(&r);
    check("the small square ends where it should", r.x == 50 && r.y == 50 && r.w == 100 && r.h == 100, 1, 1);
}

static size_t pack(uint8_t *to, size_t room, int w, int h)     // each row: red grows to the right, green down
{
    uint8_t *raw = malloc((size_t)w * h * 3);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *p = raw + ((size_t)y * w + x) * 3;
            p[0] = y ? 0 : x * 255 / (w - 1), p[1] = y ? 255 / (h - 1) : 0, p[2] = y ? 0 : 7;
        }
    uLongf n = room - 8;
    compress(to + 8, &n, raw, (uLong)w * h * 3);
    memcpy(to, (uint8_t[]){ 'A', 'R', 'T', '1', w >> 8, w, h >> 8, h }, 8);
    free(raw);
    return n + 8;
}

static void pictures(void)
{
    static uint8_t file[100000];
    size_t n = pack(file, sizeof file, 256, 192);              // the shape of the canvas
    clear(0);
    check("a picture", paint_picture(&c, file, n), 1, 1);
    check("... red on the left", at(0, 150) >> 16, 0, 2);
    check("... red on the right", at(399, 150) >> 16, 253, 255);
    check("... red in the middle", at(200, 0) >> 16, 126, 130);
    check("... green at the top", at(200, 0) >> 8 & 255, 0, 2);
    check("... green below", at(200, 299) >> 8 & 255, 188, 192);                       // 191 rows of 1
    check("... blue everywhere", at(200, 299) & 255, 7, 7);
    n = pack(file, sizeof file, 512, 192);                     // twice as wide: a quarter is cut off on each side
    paint_picture(&c, file, n);
    check("a wide one: red on the left", at(0, 0) >> 16, 62, 66);
    int taken = 0;
    for (size_t cut = 0; cut < n - 4; cut += 7) {
        uint8_t *part = malloc(cut ? cut : 1);                 // so that one byte too far is noticed
        memcpy(part, file, cut);
        taken += paint_picture(&c, part, cut);
        free(part);
    }
    check("files that end too early, and that it takes", taken, 0, 0);
}

int main(void)
{
    boxes();
    text_();
    pictures();
    return failed;
}
