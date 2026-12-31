// Any bytes as text, as places and as a picture: nothing is written outside of the canvas (the sanitizers watch that), and no number
// becomes too large.
#include "../src/core/core.h"
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *in, size_t size)
{
    if (size < 12 || size > 3000) return 0;
    struct canvas c = { .w = 1 + in[1], .h = 1 + in[2] };
    c.px = calloc((size_t)c.w * c.h, 4);
    char *t = calloc(size - 10, 1);
    if (!c.px || !t) abort();
    memcpy(t, in + 11, size - 11);
    const int x = (int8_t)in[3] * 4, y = (int8_t)in[4] * 4, big = 1 + in[5];
    const struct rect r = { x, y, in[6] * 3, in[7] * 3 };
    switch (in[0] % 5) {
    case 0: {
        const int end = paint_text(&c, x, y, big, in[8] & 1, 0xffffff, t);
        if (end < x || paint_width(t, strlen(t), big, in[8] & 1) < 0) abort();
        break;
    }
    case 1: paint_glass(&c, r, in[8], in[9] % 40, 0x123456, in[10]); break;
    case 2: paint_shadow(&c, r, in[8], in[9], in[10]); break;
    case 3: paint_box(&c, r, in[8], 0, 0xffffff, in[10]); paint_icon(&c, in[9] % (ICON_CROSS + 1), x, y, big, 0xff, 256);
        if (in[9] & 128) paint_cat(&c, x, y, big);
        else if (in[9] & 64) paint_badge(&c, x, y, big);
        break;
    default: paint_picture(&c, in + 1, size - 1);
    }
    for (int i = 0; i < c.w * c.h; i++) if (c.px[i] >> 24) abort();
    free(c.px), free(t);
    return 0;
}
