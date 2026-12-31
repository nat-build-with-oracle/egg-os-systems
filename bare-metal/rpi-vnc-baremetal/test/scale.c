// Shows pictures on many monitors. Drawn in parts they must give the same as drawn at once, the vector code (on ARM only) the
// same as the plain code, and both of them what the filter means: by its definition, and as another program scales a picture.
#include "../src/core/core.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// scale.c once more, under other names: without the vector code, and with a calloc that works only "memory" times
static int memory = INT_MAX;
static void *scarce(size_t n, size_t size) { return memory-- > 0 ? calloc(n, size) : NULL; }
void plain_free(struct scale *s);
#undef __ARM_NEON
#define calloc scarce
#define scale_init plain_init
#define scale_free plain_free
#define scale_draw plain_draw
#define scale_back plain_back
#include "../src/core/scale.c"
#undef calloc
#undef scale_init
#undef scale_free
#undef scale_draw
#undef scale_back

#define OUTSIDE 0x55aa55aa                                     // no pixel of a picture is like this

static char name[80];                                          // of the case that is being tested
static int failed;

static void check(bool ok, const char *what, const char *got, ...)
{
    va_list a;
    printf("%s %s: %s", ok ? "ok" : "FAILED", name, what);
    if (!ok) {
        printf(": got ");
        va_start(a, got);
        vprintf(got, a);
        va_end(a);
        failed = 1;
    }
    putchar('\n');
}

static uint32_t noise(void)
{
    static uint32_t x = 1;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x;
}

static void fill(uint32_t *px, size_t n, uint32_t with)
{
    for (size_t i = 0; i < n; i++) px[i] = with;
}

static long differences(const uint32_t *a, const uint32_t *b, size_t n)
{
    long count = 0;
    for (size_t i = 0; i < n; i++) count += a[i] != b[i];
    return count;
}

// The definition: a pixel of the monitor is the mean of the remote pixels around its center. How much one of them counts falls
// in a straight line, down to nothing at the distance of one pixel of the larger kind.
static double weight(int remote, int at, int src, int dst)
{
    double reach = src > dst ? (double)src / dst : 1, far = remote - ((at + 0.5) * src / dst - 0.5);
    if (far < 0) far = -far;
    return far < reach ? 1 - far / reach : 0;
}

static double farthest(const struct scale *s, const uint32_t *src, const uint32_t *px, int mw)       // ... colour from that
{
    double (*row)[3] = malloc(s->sw * sizeof *row), most = 0;
    for (int y = 0; y < s->dh; y++) {
        double all = 0;
        memset(row, 0, s->sw * sizeof *row);
        for (int j = 0; j < s->sh; j++) {
            double w = weight(j, y, s->sh, s->dh);
            all += w;
            for (int i = 0; w > 0 && i < s->sw; i++)
                for (int c = 0; c < 3; c++) row[i][c] += w * (src[(size_t)j * s->sw + i] >> 8 * c & 255);
        }
        for (int x = 0; x < s->dw; x++) {
            double sum[3] = { 0 }, wide = 0;
            int near = (int)((double)x * s->sw / s->dw), reach = s->sw / s->dw + 2;
            for (int i = near > reach ? near - reach : 0; i < s->sw && i <= near + 2 * reach; i++) {
                double w = weight(i, x, s->sw, s->dw);
                wide += w;
                for (int c = 0; c < 3; c++) sum[c] += w * row[i][c];
            }
            for (int c = 0; c < 3; c++) {
                double off = sum[c] / wide / all - (px[(size_t)(s->top + y) * mw + s->left + x] >> 8 * c & 255);
                if (off < 0) off = -off;
                if (off > most) most = off;
            }
        }
    }
    free(row);
    return most;
}

// w x h at left, top: this is how the version for Linux shows such a picture
static void monitor(int sw, int sh, int mw, int mh, int w, int h, int left, int top)
{
    const size_t size = (size_t)sw * sh, all = (size_t)mw * mh;
    const struct rect whole = { 0, 0, sw, sh };
    uint32_t *src = malloc(size * 4), *px = malloc(all * 4), *seen = malloc(all * 4), *once = malloc(all * 4);
    struct scale s = { 0 }, plain = { 0 };
    long bad = 0;
    int empty = 0;
    snprintf(name, sizeof name, "%dx%d on %dx%d", sw, sh, mw, mh);
    bool ok = scale_init(&s, sw, sh, mw, mh) && plain_init(&plain, sw, sh, mw, mh);
    check(ok && s.dw == w && s.dh == h && s.left == left && s.top == top, "its place",
          "%dx%d at %d,%d, wanted %dx%d at %d,%d", s.dw, s.dh, s.left, s.top, w, h, left, top);

    fill(src, size, 0x7f3aff);
    fill(px, all, OUTSIDE);
    struct rect r = scale_draw(&s, src, px, mw, whole);
    check(r.x == left && r.y == top && r.w == w && r.h == h, "it says where it has drawn",
          "%dx%d at %d,%d, wanted %dx%d at %d,%d", r.w, r.h, r.x, r.y, w, h, left, top);
    for (int y = 0; y < mh; y++)
        for (int x = 0; x < mw; x++)
            bad += px[(size_t)y * mw + x] != (x >= left && x < left + w && y >= top && y < top + h ? 0x7f3aff : OUTSIDE);
    check(!bad, "a flat colour stays the same, and nothing around it is touched", "%ld wrong pixels, wanted 0", bad);

    for (size_t i = 0; i < size; i++) src[i] = noise() & 0xffffff;
    scale_draw(&s, src, px, mw, whole);
    memcpy(seen, px, all * 4);
    for (int n = 0; n < 90; n++) {
        int most = n % 3 ? 200 : 1;
        r = (struct rect){ noise() % sw, noise() % sh, 1 + noise() % most, 1 + noise() % most };     // may reach over the edge
        for (int y = r.y; y < r.y + r.h && y < sh; y++)
            for (int x = r.x; x < r.x + r.w && x < sw; x++) src[(size_t)y * sw + x] = noise() & 0xffffff;
        r = scale_draw(&s, src, px, mw, r);
        empty += r.w < 1 || r.h < 1;
        for (int y = r.y; y < r.y + r.h; y++)                  // only this part would now be brought to the real monitor
            memcpy(seen + (size_t)y * mw + r.x, px + (size_t)y * mw + r.x, r.w * sizeof *px);
    }
    fill(once, all, OUTSIDE);
    scale_draw(&s, src, once, mw, whole);
    bad = differences(seen, once, all);
    check(!bad && !empty, "drawn in parts it is the same as drawn at once",
          "%ld wrong pixels and %d parts that change nothing, wanted 0 and 0", bad, empty);
    fill(px, all, OUTSIDE);
    plain_draw(&plain, src, px, mw, whole);
    bad = differences(px, once, all);
    check(!bad, "the plain code draws the same", "%ld other pixels, wanted 0", bad);
    double far = farthest(&s, src, once, mw);
    check(far < 2, "it is what the definition says",           // there are two passes, and each rounds its weights and its result
          "a colour that is %.2f of 255 away from it, wanted less than 2", far);
    scale_free(&s), plain_free(&plain);
    free(src), free(px), free(seen), free(once);
}

// Made with Pillow 10.2 for Python: Image.resize((w, h), Image.BILINEAR), of pictures with the pixels that pillow() begins with
static const uint32_t pillow_8x6[] = {
    0x9c4772, 0x566f62, 0x655b8b, 0x918685, 0xa092ae, 0x5687a7, 0x6fbe7b, 0xc6b62b, 0x929882, 0x819f6b, 0x997753, 0x909899,
    0xb99cb4, 0x547b9c, 0x4b9f5d, 0x7e8e65, 0xc6b559, 0x867573, 0xa16352, 0x698689, 0xa479a8, 0x85759c, 0x64b072, 0x75cf69,
    0x546098, 0x4a79b2, 0x3f7da8, 0x307cb6, 0x2c5d57, 0x569845, 0x4b964b, 0x41a145, 0x33486e, 0x718d55, 0x79769b, 0xa76476,
    0x40825d, 0x6d7f88, 0x749e60, 0xb39a8f, 0x669377, 0x886e4e, 0x70498b, 0x868c5e, 0x5c9c5b, 0x747498, 0x5b85a1, 0x7ecb70 };
static const uint32_t pillow_5x3[] = {
    0x81816d, 0x80746e, 0xa0979f, 0x658aa0, 0x81ad51, 0x808680, 0x717581, 0x617190, 0x6b8874, 0x62ad59, 0x5c6c6b, 0x746c86,
    0x6c8466, 0x62847d, 0x7bab73 };
static const uint32_t pillow_9x6[] = {
    0x9e3779, 0xb93ea6, 0xb246b7, 0x2c504a, 0x25595b, 0x496197, 0x6d6ad3, 0x91738f, 0xac7a3c, 0xa9234f, 0x8e586b, 0x6a887b,
    0x46794c, 0x636a5d, 0x7f5a82, 0x5b4ba7, 0x777c8d, 0x9cb169, 0xb63241, 0x697947, 0x2dbb4e, 0x70a956, 0x9f815e, 0xa95866,
    0x5f456c, 0x6a888a, 0x87cea5, 0xc4c0b3, 0x849ba3, 0x5a848c, 0xafc276, 0x9b9760, 0x806b48, 0xb8aa33, 0x9c9387, 0x726de0,
    0xd2d0a6, 0xa0bd7f, 0x73a25f, 0x858880, 0x986e61, 0xab6942, 0xbca463, 0x8f9f84, 0x5d8b9c, 0xdcbb7b, 0xb4d643, 0x7fce23,
    0x4a4682, 0x953f62, 0xe06242, 0xaa84a1, 0x75a881, 0x4dc249 };

static void pillow(int sw, int sh, int w, int h, const uint32_t *wanted)
{
    uint32_t src[12 * 9], px[9 * 7];
    struct scale s = { 0 };
    int most = 0;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) src[y * sw + x] = (x * 7919u + y * 104729u + x * y * 31u + 1) * 2654435761u >> 8;
    snprintf(name, sizeof name, "%dx%d to %dx%d", sw, sh, w, h);
    scale_init(&s, sw, sh, w, h + 1);                          // a monitor on which it is as wide as possible, and begins at 0,0
    scale_draw(&s, src, px, w, (struct rect){ 0, 0, sw, sh });
    for (int i = 0; i < w * h; i++)
        for (int shift = 0; shift < 24; shift += 8) {
            int off = abs((int)(px[i] >> shift & 255) - (int)(wanted[i] >> shift & 255));
            if (off > most) most = off;
        }
    check(s.dw == w && s.dh == h && most <= 1, "Pillow makes the same of it",
          "%dx%d and a colour that is %d of 255 away, wanted no more than 1", s.dw, s.dh, most);
    scale_free(&s);
}

static void pointer(int sw, int sh, int mw, int mh, int x, int y, int remote_x, int remote_y)
{
    struct scale s = { 0 };
    int sx = -1, sy = -1;
    scale_init(&s, sw, sh, mw, mh);
    scale_back(&s, x, y, &sx, &sy);
    snprintf(name, sizeof name, "%dx%d on %dx%d", sw, sh, mw, mh);
    char what[80];
    snprintf(what, sizeof what, "with the mouse at %d,%d it points at %d,%d there", x, y, remote_x, remote_y);
    check(sx == remote_x && sy == remote_y, what, "%d,%d", sx, sy);
    scale_free(&s);
}

static void strange_parts(int sw, int sh)
{
    static const struct rect none[] = { { 0, 0, 0, 5 }, { 0, 0, 5, -1 }, { 100, 0, 5, 5 }, { 0, 100, 5, 5 }, { -5, 0, 5, 5 },
        { 0, INT_MIN, 5, INT_MAX }, { INT_MIN, 0, INT_MIN, 5 }, { INT_MAX, INT_MAX, INT_MAX, INT_MAX } };
    uint32_t *src = calloc((size_t)sw * sh, 4), *px = malloc(60 * 60 * 4);
    struct scale s = { 0 };
    int drawn = 0, left = 0;
    snprintf(name, sizeof name, "%dx%d on 60x60", sw, sh);
    scale_init(&s, sw, sh, 60, 60);
    fill(px, 60 * 60, OUTSIDE);
    for (size_t i = 0; i < sizeof none / sizeof *none; i++) {
        struct rect r = scale_draw(&s, src, px, 60, none[i]);
        drawn += r.x || r.y || r.w || r.h;
    }
    for (int i = 0; i < 60 * 60; i++) drawn += px[i] != OUTSIDE;
    check(!drawn, "nothing is drawn for a part that is not there", "%d times something, wanted 0", drawn);
    struct rect r = scale_draw(&s, src, px, 60, (struct rect){ -7, -9, INT_MAX, INT_MAX });
    for (int i = 0; i < 60 * 60; i++) left += px[i] != 0;
    check(!left && r.w == 60 && r.h == 60, "a part that is too large means all of it", "%dx%d, wanted 60x60", r.w, r.h);
    r = scale_draw(&s, src, px, 60, (struct rect){ sw - 1, 0, INT_MAX, 1 });
    check(r.w > 0 && r.x + r.w == 60, "... or all from there", "%d to %d, wanted up to 60", r.x, r.x + r.w);
    scale_free(&s);
    free(src), free(px);
}

static void no_memory(void)
{
    const struct scale empty = { 0 };
    struct scale s = { 0 };
    uint32_t src[4] = { 1, 2, 3, 4 }, px[9] = { 0 };
    int calls = 0, bad = 0, x, y;
    snprintf(name, sizeof name, "memory");
    plain_init(&s, 2, 2, 3, 3);                                // so that there is something to give back
    for (;; calls++) {
        memory = calls;
        if (plain_init(&s, 2, 2, 3, 3)) break;
        struct rect r = plain_draw(&s, src, px, 3, (struct rect){ 0, 0, 2, 2 });
        plain_back(&s, 1, 1, &x, &y);
        bad += memcmp(&s, &empty, sizeof s) || r.w || r.h || px[0] || x || y;
    }
    memory = INT_MAX;
    check(calls == 5 && !bad, "when it ends, nothing is left and nothing is drawn",
          "%d ends, %d of them bad, wanted 5 and 0", calls, bad);
    plain_draw(&s, src, px, 3, (struct rect){ 0, 0, 2, 2 });
    check(px[0] == 1 && px[8] == 4, "the next time it works again", "%x and %x, wanted 1 and 4", px[0], px[8]);
    plain_free(&s);
    bad = scale_init(&s, 0, 2, 3, 3) + scale_init(&s, 2, -1, 3, 3) + scale_init(&s, 2, 2, 0, 3) + scale_init(&s, 2, 2, 3, -9);
    check(!bad, "none is taken for a picture or a monitor without a size", "%d tables, wanted 0", bad);
}

static void largest(void)
{
    const int most = 16384, vnc = 65535;                       // VNC cannot say more than that
    uint32_t *src = calloc((size_t)most * most, 4), *px = calloc((size_t)1920 * 1080, 4);
    struct scale s = { 0 };
    int x, y;
    snprintf(name, sizeof name, "16384x16384 on 1920x1080");
    scale_init(&s, most, most, 1920, 1080);
    for (int i = 1; i <= 100; i++) fill(src + (size_t)(most - i + 1) * most - 100, 100, 0xffffff);
    struct rect r = scale_draw(&s, src, px, 1920, (struct rect){ most - 100, most - 100, 100, 100 });
    const uint32_t *end = px + 1920 * 1080 - 420;
    check(r.x + r.w == 1500 && r.y + r.h == 1080 && end[-1] == 0xffffff && !end[0], "its last corner is in the right place",
          "%d,%d with %x and %x after it, wanted 1500,1080 with ffffff and 0", r.x + r.w, r.y + r.h, end[-1], end[0]);
    snprintf(name, sizeof name, "all sizes");
    bool ok = scale_init(&s, 1, 1, most, most) && scale_init(&s, most, most, most, most) && scale_init(&s, most, most, 1, 1) &&
              scale_init(&s, 1, vnc, most, most) && scale_init(&s, vnc, 1, vnc, vnc) && scale_init(&s, vnc, vnc, 1, 1) &&
              scale_init(&s, vnc, vnc, 3, vnc);
    check(ok, "there are tables for them", "none, wanted some");
    scale_back(&s, INT_MAX, INT_MIN, &x, &y);
    check(x == vnc - 1 && y == 0, "the mouse may be anywhere", "%d,%d, wanted 65534,0", x, y);
    scale_free(&s);
    free(src), free(px);
}

int main(void)
{
    static const int size[][8] = {
        { 1280, 720, 1280, 720, 1280, 720, 0, 0 }, { 1280, 720, 1280, 1024, 1280, 720, 0, 152 },
        { 1920, 1080, 1280, 720, 1280, 720, 0, 0 }, { 2560, 1440, 1280, 720, 1280, 720, 0, 0 },
        { 800, 600, 1280, 720, 960, 720, 160, 0 }, { 640, 480, 1366, 768, 1024, 768, 171, 0 },
        { 3840, 2160, 1920, 1080, 1920, 1080, 0, 0 }, { 1366, 768, 1920, 1080, 1920, 1079, 0, 0 },
        { 3456, 2234, 1920, 1080, 1670, 1080, 125, 0 }, { 1279, 719, 1280, 720, 1280, 719, 0, 0 },
        { 5000, 10, 640, 480, 640, 1, 0, 239 }, { 3, 2000, 640, 480, 1, 480, 319, 0 },
        { 16384, 9, 1920, 1080, 1920, 1, 0, 539 }, { 7, 16384, 1920, 1080, 1, 1080, 959, 0 },
        { 1, 1, 100, 50, 50, 50, 25, 0 }, { 5, 3, 1, 1, 1, 1, 0, 0 }, { 2, 3, 7, 5, 3, 5, 2, 0 } };
    for (size_t i = 0; i < sizeof size / sizeof *size; i++) {
        const int *n = size[i];
        monitor(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
    }
    pillow(12, 9, 8, 6, pillow_8x6);
    pillow(12, 9, 5, 3, pillow_5x3);
    pillow(6, 4, 9, 6, pillow_9x6);
    pointer(1920, 1080, 1280, 720, 0, 0, 0, 0);                // worked out by hand: (x - left) * remote / shown, rounded down
    pointer(1920, 1080, 1280, 720, 1279, 719, 1918, 1078);
    pointer(1920, 1080, 1280, 720, 640, 361, 960, 541);
    pointer(1920, 1080, 1280, 720, -5, 800, 0, 1079);
    pointer(800, 600, 1280, 720, 160, 0, 0, 0);
    pointer(800, 600, 1280, 720, 159, 719, 0, 599);
    pointer(800, 600, 1280, 720, 1119, 360, 799, 300);
    pointer(800, 600, 1280, 720, 1279, -1, 799, 0);
    pointer(1280, 720, 1280, 1024, 77, 160, 77, 8);
    strange_parts(60, 60);
    strange_parts(90, 90);
    strange_parts(20, 20);
    no_memory();
    largest();
    return failed;
}
