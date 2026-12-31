// Any sizes, any parts: what is drawn in parts is the same as drawn at once, and nothing outside the picture is touched.
#include "../src/core/core.h"
#include <stdlib.h>
#include <string.h>

static const uint8_t *data;
static size_t left;

static int byte(void) { return left ? left--, *data++ : 0; }
static int number(void) { int a = byte(), b = byte(), c = byte(), d = byte(); return (int)((unsigned)a << 24 | b << 16 | c << 8 | d); }
static int length(void) { int kind = byte(), n = byte(); return kind & 1 ? 1 + n : 1 + n % 24; }

static struct rect part(int w, int h)
{
    if (byte() & 1) return (struct rect){ number(), number(), number(), number() };
    return (struct rect){ byte() % w, byte() % h, 1 + byte() % 16, 1 + byte() % 16 };
}

int LLVMFuzzerTestOneInput(const uint8_t *in, size_t size)
{
    data = in, left = size;
    const int sw = length(), sh = length(), mw = length(), mh = length();
    const size_t n = (size_t)sw * sh, all = (size_t)mw * mh;
    uint32_t *src = malloc(n * 4), *px = malloc(all * 4), *seen = malloc(all * 4), *once = malloc(all * 4), x = 1 + byte();
    struct scale s = { 0 };
    if (!src || !px || !seen || !once || !scale_init(&s, sw, sh, mw, mh)) abort();
    if (s.dw < 1 || s.dh < 1 || s.dw > mw || s.dh > mh || (s.dw != mw && s.dh != mh)) abort();
    if (s.left != (mw - s.dw) / 2 || s.top != (mh - s.dh) / 2) abort();
    for (size_t i = 0; i < n; i++) x ^= x << 13, x ^= x >> 17, x ^= x << 5, src[i] = x & 0xffffff;
    for (size_t i = 0; i < all; i++) px[i] = 0x55aa55aa;
    struct rect r = scale_draw(&s, src, px, mw, (struct rect){ 0, 0, sw, sh });
    if (r.x != s.left || r.y != s.top || r.w != s.dw || r.h != s.dh) abort();
    memcpy(seen, px, all * 4);
    for (int i = 0; i < 6; i++) {
        struct rect c = part(sw, sh);
        long changed = 0;
        for (int y = 0; y < sh; y++)
            for (int at = 0; at < sw; at++)
                if (y >= c.y && (int64_t)y < (int64_t)c.y + c.h && at >= c.x && (int64_t)at < (int64_t)c.x + c.w)
                    x ^= x << 13, x ^= x >> 17, x ^= x << 5, src[(size_t)y * sw + at] = x & 0xffffff, changed++;
        r = scale_draw(&s, src, px, mw, c);
        if ((r.w > 0 && r.h > 0) != (changed > 0) || r.w < 0 || r.h < 0) abort();
        if (changed && (r.x < s.left || r.y < s.top || r.x + r.w > s.left + s.dw || r.y + r.h > s.top + s.dh)) abort();
        for (int y = r.y; y < r.y + r.h; y++)
            memcpy(seen + (size_t)y * mw + r.x, px + (size_t)y * mw + r.x, (size_t)r.w * 4);
    }
    for (size_t i = 0; i < all; i++) once[i] = 0x55aa55aa;
    scale_draw(&s, src, once, mw, (struct rect){ 0, 0, sw, sh });
    if (memcmp(once, seen, all * 4) || memcmp(once, px, all * 4)) abort();
    for (int y = 0; y < mh; y++)
        for (int at = 0; at < mw; at++) {
            bool in = at >= s.left && at < s.left + s.dw && y >= s.top && y < s.top + s.dh;
            if (in == (once[(size_t)y * mw + at] == 0x55aa55aa)) abort();
        }
    int bx, by;
    scale_back(&s, number(), number(), &bx, &by);
    if (bx < 0 || bx >= sw || by < 0 || by >= sh) abort();
    scale_free(&s), free(src), free(px), free(seen), free(once);
    return 0;
}
