// The text over the picture: each letter where it belongs, cut off at every border, and never a pixel or a byte outside
//   letters                    the test
//   letters PICTURE.ppm        and a picture of all of them
//   letters DIRECTORY          and texts for fuzz-letters.c to begin with
#include "../src/core/letters.h"
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 150, H = 90, BACK = 0x203040, EMPTY = 0x7e7e7e7e };
extern const uint16_t letters_signs[];
static int failed;

static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok" : "FAILED", what);
    failed |= !ok;
}

// The picture of a text at x, y, drawn a few rows at a time. Its block has the size that letters_draw is told, not one byte more
static uint32_t *draw(int w, int h, int rows, const struct letters *l, int x, int y, const char *text, uint32_t colour, int strength)
{
    int pitch = w + 3;
    uint32_t *all = malloc((size_t)(w * h) * 4 + 1);
    char *copy = malloc(strlen(text) + 1);                     // the sanitizer sees who reads on after its end
    strcpy(copy, text);
    for (int y0 = 0; y0 < h; y0 += rows) {
        int n = y0 + rows < h ? rows : h - y0;
        uint32_t *to = malloc((size_t)(pitch * n) * 4);
        for (int i = 0; i < pitch * n; i++) to[i] = i % pitch < w ? BACK : EMPTY;
        letters_draw(to, (size_t)pitch * 4, w, y0, y0 + n, l, x, y, copy, colour, strength);
        for (int i = 0; i < pitch * n; i++) {
            if (i % pitch < w) all[(y0 + i / pitch) * w + i % pitch] = to[i];
            else if (to[i] != EMPTY) check(false, "wrote behind the end of a row");
        }
        free(to);
    }
    free(copy);
    return all;
}

static bool same(uint32_t *a, uint32_t *b, int n)              // and frees them
{
    bool yes = !memcmp(a, b, (size_t)n * 4);
    free(a);
    free(b);
    return yes;
}

static int glyphs(void)
{
    int n = 95;
    while (letters_signs[n - 95]) n++;
    return n;
}

static int utf8(unsigned c, char to[5])                        // writes a character, and returns how many bytes it has
{
    const int more = (c >= 0x80) + (c >= 0x800) + (c >= 0x10000);
    static const int first[] = { 0, 0xc0, 0xe0, 0xf0 };
    to[0] = (char)(first[more] | c >> 6 * more);
    for (int i = 1; i <= more; i++) to[i] = (char)(0x80 | (c >> 6 * (more - i) & 63));
    to[more + 1] = 0;
    return more + 1;
}

static void test_each(const struct letters *l, const char *what)
{
    int n = glyphs(), size = l->w * l->h, wrong = 0, empty = 0, twins = 0;
    for (int i = 0; i < n; i++) {
        const unsigned char *px = l->px + i * size;
        char text[5];
        utf8(i < 95 ? (unsigned)i + ' ' : letters_signs[i - 95], text);
        uint32_t *got = draw(l->w, l->h, 7, l, 0, 0, text, 0xffffff, 255);
        bool any = false;
        for (int k = 0; k < size; k++) {                       // each colour goes its way from the background to white
            for (int j = 0; j < 24; j += 8) {
                int back = BACK >> j & 255, wanted = back + ((255 - back) * px[k] + 127) / 255;
                wrong += abs((int)(got[k] >> j & 255) - wanted) > 1;
            }
            any |= px[k] > 60;
        }
        empty += !any && i != 0;
        if (i < 95 || letters_signs[i - 95] != 0x2212)         // the minus sign looks like "-"
            for (int k = 0; k < i; k++) twins += !memcmp(px, l->px + k * size, (size_t)size);
        free(got);
    }
    char text[120];
    snprintf(text, sizeof text, "%s: %d letters of %dx%d pixels, each a different one, each drawn as it is", what, n, l->w, l->h);
    check(!wrong && !empty && !twins, text);
}

static void test_borders(void)
{
    static const char text[] = "gA#\nW|y\n\n_j";
    int bad = 0;
    for (int large = 0; large < 2; large++) {
        const struct letters *l = large ? &letters_large : &letters_small;
        enum { FAR = 130, BIG = W + 2 * FAR, TALL = H + 2 * FAR };
        for (int i = 0; i < 400; i++) {                        // as if it was cut out of a much larger picture
            int x = rand() % (W + 100) - 80, y = rand() % (H + 120) - 110;
            uint32_t *cut = malloc(W * H * 4), *big = draw(BIG, TALL, TALL, l, x + FAR, y + FAR, text, 0xffe080, 200);
            for (int k = 0; k < W * H; k++) cut[k] = big[(k / W + FAR) * BIG + k % W + FAR];
            free(big);
            bad += !same(cut, draw(W, H, 1 + rand() % 20, l, x, y, text, 0xffe080, 200), W * H);
        }
    }
    check(!bad, "800 places: cut off at all borders, and the same in any number of rows at a time");

    static const int odd[] = { INT_MIN, INT_MIN + 1, -100000, 100000, INT_MAX - 20, INT_MAX };
    const struct letters *l = &letters_small, *m = &letters_large;
    for (unsigned i = 0; i < sizeof odd / sizeof *odd; i++) {
        bad += !same(draw(W, H, 8, l, odd[i], 5, "far\nfar", 0xffffff, 255), draw(W, H, 8, l, 5, 5, "", 0, 255), W * H);
        bad += !same(draw(W, H, 8, l, 5, odd[i], "far\nfar", 0xffffff, 255), draw(W, H, 8, l, 5, 5, "", 0, 255), W * H);
        bad += !same(draw(1, 1, 1, m, 0, 0, "#", 0xffffff, 255 + (int)i), draw(1, 1, 1, m, 0, 0, "#", 0xffffff, 300), 1);
    }
    check(!bad, "places far away: nothing to see, and no mistake");
}

static bool like(const char *a, const char *b)
{
    return same(draw(W, H, 8, &letters_small, 3, 4, a, 0xffffff, 255), draw(W, H, 8, &letters_small, 3, 4, b, 0xffffff, 255), W * H);
}

static void test_text(void)
{
    const struct letters *l = &letters_small;
    const int h = l->h;
    uint32_t *both = draw(W, H, 8, l, 3, 4, "ab\n\ncd", 0xffffff, 255), *first = draw(W, H, 8, l, 3, 4, "ab", 0xffffff, 255);
    uint32_t *second = draw(W, H, 8, l, 3, 4 + 2 * h, "cd", 0xffffff, 255);
    memcpy(first + W * (4 + h), second + W * (4 + h), (size_t)(W * (H - 4 - h)) * 4);
    free(second);
    check(same(both, first, W * H) && !like("a", "b"), "a newline begins a new line");
    check(like("1\xc3", "1?") && like("1\xe2\x86", "1?") && like("1\xf0\x9f\x98", "1?"), "a text that ends in the middle of a character");
    check(like("\x80\xbf" "a", "??a") && like("\xc3" "a", "?a") && like("\xe2\x86\nb", "?\nb") && like("\xff\xfe", "??"),
          "bytes that are no character");
    check(like("\xe0\xb8\x81 \xf0\x9f\x98\x80 \xc3\xa9 \x01\x7f", "? ? ? ??"), "characters that are not there");
    check(!like("\xe2\x97\x8f", "?") && !like("\xc2\xb0", "?") && !like("\xe2\x9c\x93", "?"), "signs that are there");
    int bad = 0;
    for (int i = 0; i < 3000; i++) {
        char any[24];
        int n = rand() % 24;
        for (int k = 0; k < n; k++) any[k] = (char)(rand() % 3 ? 1 + rand() % 255 : 0xc0 + rand() % 60);
        any[n > 23 ? 23 : n] = 0;
        const int x = rand() % 200 - 30, y = rand() % 120 - 20, strength = rand() % 300 - 20;
        uint32_t *px = draw(W, H, 30, i % 2 ? l : &letters_large, x, y, any, (uint32_t)rand() & 0xffffff, strength);
        for (int k = 0; k < W * H; k++) bad += px[k] >> 24 != 0;
        free(px);
    }
    check(!bad, "3000 texts of any bytes");
    check(same(draw(W, H, 8, l, 0, 0, "x", 0xffffff, 0), draw(W, H, 8, l, 0, 0, "", 0, 0), W * H), "no strength, no letters");
}

static void test_shade(void)
{
    int bad = 0;
    static const int from[] = { INT_MIN, -9, 0, 5, H - 1, W - 1, W, INT_MAX }, long_[] = { INT_MIN, -1, 0, 1, 40, 400, INT_MAX };
    for (int i = 0; i < 8 * 8 * 7 * 7; i++) {
        const int x = from[i % 8], y = from[i / 8 % 8], w = long_[i / 64 % 7], h = long_[i / 64 / 7];
        const int keep = i % 6 == 5 ? 64 : i % 5 * 80 - 40, y0 = i % 3 * 20, rows = 30;
        uint32_t *to = malloc((size_t)((W + 2) * rows) * 4);
        for (int k = 0; k < (W + 2) * rows; k++) to[k] = BACK;
        letters_shade(to, (W + 2) * 4, W, y0, y0 + rows, x, y, w, h, keep);
        const uint32_t part = keep < 0 ? 0 : keep > 256 ? 256 : (uint32_t)keep;
        const uint32_t dark = (BACK & 0xff) * part >> 8 | ((BACK >> 8 & 0xff) * part >> 8) << 8 | ((BACK >> 16) * part >> 8) << 16;
        for (int k = 0; k < (W + 2) * rows; k++) {
            int64_t px = k % (W + 2), py = y0 + k / (W + 2);
            bool in = px < W && px >= x && py >= y && px < (int64_t)x + w && py < (int64_t)y + h;
            bad += to[k] != (in ? dark : BACK);
        }
        free(to);
    }
    check(!bad, "3136 shaded boxes, of any size at any place");
}

static void show(const char *file)
{
    enum { WIDE = 620, HIGH = 470 };
    char text[2000] = "";
    int n = 0;
    for (int i = 0; i < glyphs(); i++) {
        n += utf8(i < 95 ? (unsigned)i + ' ' : letters_signs[i - 95], text + n);
        if (i % 40 == 39) text[n++] = '\n';
    }
    strcpy(text + n, "\nThe quick brown fox jumps over the lazy dog.\nLVL 0.42   PEAK 0.61   VOICE 87%");
    uint32_t *px = malloc(WIDE * HIGH * 4);
    for (int i = 0; i < WIDE * HIGH; i++) px[i] = 0x090e17;
    letters_draw(px, WIDE * 4, WIDE, 0, HIGH, &letters_small, 20, 20, text, 0x9ee6ff, 255);
    letters_draw(px, WIDE * 4, WIDE, 0, HIGH, &letters_large, 20, 190, text, 0xffd257, 255);
    letters_shade(px, WIDE * 4, WIDE, 0, HIGH, 300, 0, 320, HIGH, 128);
    FILE *f = fopen(file, "wb");
    fprintf(f, "P6 %d %d 255\n", WIDE, HIGH);
    for (int i = 0; i < WIDE * HIGH; i++) fprintf(f, "%c%c%c", (int)(px[i] >> 16), (int)(px[i] >> 8 & 255), (int)(px[i] & 255));
    fclose(f);
    free(px);
}

static void seeds(const char *directory)                       // 8 bytes: x, y, strength, how, a box; then the text
{
    static const char *const texts[] = { "Flow-lab 2.4 GHz", "1\n2\n\n3", "\xe2\x97\x8f 192.0.2.7 \xc2\xb0", "\xc3\n\xff",
                                         "\xe0\xb8\x81\xf0\x9f\x98\x80" };
    for (int i = 0; i < 5; i++) {
        char name[300];
        snprintf(name, sizeof name, "%s/%d", directory, i);
        FILE *f = fopen(name, "wb");
        if (!f) exit(1);
        const unsigned char how[8] = { (unsigned char)(i * 5), 0, (unsigned char)(i * 3), 0, 255, (unsigned char)(i * 3), 20, 9 };
        fwrite(how, 1, 8, f);
        fwrite(texts[i], 1, strlen(texts[i]), f);
        fclose(f);
    }
}

int main(int argc, char **argv)
{
    test_each(&letters_small, "small");
    test_each(&letters_large, "large");
    test_borders();
    test_text();
    test_shade();
    if (argc > 1) (strstr(argv[1], ".ppm") ? show : seeds)(argv[1]);
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
