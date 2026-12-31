// Any bytes as a text on the screen, at any place: names of Wi-Fi networks and USB devices come from outside. The first 8 bytes say
// where and how. Seeds: "letters DIRECTORY", of test/letters.c.
#include "../src/core/letters.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)
enum { W = 60, H = 48, BACK = 0x203040, COLOUR = 0xf0a0ff };

static uint32_t *picture(const uint8_t *how, const char *text, int rows)       // drawn that many rows at a time, as the cores do it
{
    const struct letters *l = how[5] & 1 ? &letters_large : &letters_small;
    const int x = (int16_t)(how[0] | how[1] << 8) >> (how[5] >> 4), y = (int16_t)(how[2] | how[3] << 8) >> (how[5] >> 4);
    uint32_t *all = malloc(W * H * 4);
    for (int y0 = 0; y0 < H; y0 += rows) {
        const int n = y0 + rows < H ? rows : H - y0;
        uint32_t *to = malloc((size_t)(W * n) * 4);            // the sanitizer sees one pixel more
        for (int i = 0; i < W * n; i++) to[i] = BACK;
        letters_draw(to, W * 4, W, y0, y0 + n, l, x, y, text, COLOUR, how[4]);
        letters_shade(to, W * 4, W, y0, y0 + n, x, y, how[6], how[7], how[4]);
        memcpy(all + y0 * W, to, (size_t)(W * n) * 4);
        free(to);
    }
    return all;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 8) return 0;
    char *text = malloc(size - 7);
    memcpy(text, data + 8, size - 8);
    text[size - 8] = 0;
    uint32_t *one = picture(data, text, H), *other = picture(data, text, 1 + (data[5] >> 1 & 7));
    MUST(!memcmp(one, other, W * H * 4));
    for (int i = 0; i < W * H; i++) MUST(one[i] >> 24 == 0 && (one[i] >> 16) <= (COLOUR >> 16) && (one[i] & 255) <= (COLOUR & 255));
    free(one);
    free(other);
    free(text);
    return 0;
}
