// The picture. flow-exact.h must be what the original shaders draw (flow-original.h has pixels of them), and flow.c what flow-exact.h says.
//   flow                       the test
//   flow speed [WIDTH HEIGHT]  milliseconds for a picture on this computer, on one core
//   flow shot FILE.ppm [box]   does a shot of the running system show the picture of the original?
//   flow DIRECTORY             the looks, for fuzz-flow.c to begin with
#include "flow-exact.h"
#include "flow-original.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { LOOKS = sizeof originals / sizeof *originals, MORE = 14 };
static const int cells[] = { 1, 2, 4, 8, 16 };                 // 16 has to be as good as 8
static unsigned char spectra[LOOKS + MORE][256];
static struct flow_look looks[LOOKS + MORE];
static int failed;

static bool check(bool ok, const char *what, const char *of)
{
    printf("%s %s%s\n", ok ? "ok" : "FAILED", what, of);
    failed |= !ok;
    return ok;
}

static int hex(const char *s)
{
    char two[3] = { s[0], s[1], 0 };
    return (int)strtol(two, NULL, 16);
}

static float any(void) { return (float)(rand() % 10001) / 10000; }

static float *number(struct flow_look *l, int k) { return k < 8 ? &l->time + k : &l->rest + k - 8; }      // 10 of them, the time is 0

static void make_looks(void)                                   // those of the originals, and some that lie between the two styles
{
    for (int i = 0; i < LOOKS + MORE; i++) {
        looks[i].spectrum = spectra[i];
        if (i < LOOKS) {
            for (int k = 0; k < 10; k++) *number(&looks[i], k) = originals[i].look[k];
            for (int k = 0; k < 256; k++) spectra[i][k] = (unsigned char)hex(originals[i].spectrum + 2 * k);
            continue;
        }
        const int j = i - LOOKS;
        for (int k = 0; k < 8; k++) *number(&looks[i], k) = k ? any() : any() * 3600;
        if (j % 3 == 2) looks[i].power = 0;
        if (j % 4 == 2) looks[i].box = 0;
        if (j % 4 == 0) looks[i].box = 1;
        looks[i].rest = (float)(j * 5 % MORE) / (MORE - 1);
        looks[i].breath = (float)(j * 3 % MORE) / (MORE - 1);
        int from = rand() % 256, to;
        for (int k = 0; k < 256; k++) {
            if (k % 16 == 0) to = rand() % 256;
            from += (to - from) / 4;
            spectra[i][k] = (unsigned char)(i == LOOKS ? 255 : from);
        }
        if (i == LOOKS) looks[i].level = looks[i].peak = looks[i].bass = looks[i].voice = 1;
    }
}

static const char *name_of(int look) { return look < LOOKS ? originals[look].name : "between"; }

// ---- the originals

static void test_originals(void)
{
    int far = 0, off = 0, total = 0;
    for (int i = 0; i < LOOKS; i++)
        for (int k = 0; k < ORIGINAL_PIXELS; k++) {
            double x = fmod(0.5 + k * 0.7548776662466927, 1), y = fmod(0.5 + k * 0.5698402909980532, 1), side = ORIGINAL_HEIGHT;
            int px = (int)(k < ORIGINAL_PIXELS / 2 ? x * ORIGINAL_WIDTH : (ORIGINAL_WIDTH - side) / 2 + x * side), py = (int)(y * side);
            uint32_t c = flow_exact_colour(&looks[i], ORIGINAL_WIDTH, ORIGINAL_HEIGHT, px, py);
            for (int j = 0; j < 3; j++) {
                int d = abs((int)(c >> (16 - 8 * j) & 255) - hex(originals[i].pixels + 6 * k + 2 * j));
                total++;
                off += d > 0;
                far += d > 1;
                if (d > 1) printf("%s: colour %d of pixel %d,%d is off by %d\n", originals[i].name, j, px, py, d);
            }
        }
    char what[100];
    snprintf(what, sizeof what, "%d colours of the originals: %d of them off by 1, %d by more", total, off, far);
    check(!far && off < total / 100, what, "");
}

// ---- the fast picture against the exact one

struct picture { int w, h; uint32_t *px; };

static struct picture picture(int w, int h) { return (struct picture){ w, h, malloc((size_t)w * (size_t)h * 4) }; }

static struct flow *start(int w, int h, void **memory)         // exactly as much memory as it asks for: the sanitizer sees one byte more
{
    static unsigned char rubbish = 0xa5;                       // never the same twice in a row
    size_t size = flow_size(w, h);
    *memory = malloc(size);
    memset(*memory, rubbish ^= 0xff, size);
    return flow_start(*memory, w, h);
}

struct part { const struct flow_look *look; struct picture p; int first; };
enum { CORES = 4 };

static void *exact_rows(void *context)
{
    const struct part *a = context;
    for (int y = a->first; y < a->p.h; y += CORES)
        for (int x = 0; x < a->p.w; x++) a->p.px[y * a->p.w + x] = flow_exact_colour(a->look, a->p.w, a->p.h, x, y);
    return NULL;
}

static void exact_picture(const struct flow_look *look, struct picture p)
{
    pthread_t thread[CORES];
    struct part part[CORES];
    for (int i = 0; i < CORES; i++) {
        part[i] = (struct part){ look, p, i };
        pthread_create(&thread[i], NULL, exact_rows, &part[i]);
    }
    for (int i = 0; i < CORES; i++) pthread_join(thread[i], NULL);
}

static void test_exact(int w, int h, int first, int step)
{
    void *memory;
    struct flow *f = start(w, h, &memory);
    struct picture p = picture(w, h), exact = picture(w, h);
    flow_dither(f, 0);
    double worst_mean[5] = { 0 };
    long worst_two[5] = { 0 }, worst_many[5] = { 0 };
    int bad = 0, n = w * h;
    for (int i = first; i < LOOKS + MORE; i += step) {
        exact_picture(&looks[i], exact);
        for (int c = 0; c < 5; c++) {
            flow_quality(f, cells[c]);
            flow_one(f, &looks[i], p.px, (size_t)w * 4);
            long sum = 0, two = 0, many = 0;                   // pixels that are off by more than 2, by more than 8
            for (int k = 0; k < n; k++) {
                int most = 0;
                for (int j = 0; j < 24; j += 8) {
                    int d = abs((int)(p.px[k] >> j & 255) - (int)(exact.px[k] >> j & 255));
                    sum += d;
                    if (d > most) most = d;
                }
                two += most > 2;
                many += most > 8;
            }
            // A cell is as coarse as it is large in the picture. And the originals have hard edges, where the bars end: there a pixel may
            // fall on the other side
            static const double limits[2][3] = { { 0.18, 0.004, 0.002 }, { 0.28, 0.02, 0.002 } };
            const int coarse = (cells[c] < 8 ? cells[c] : 8) * 720 / (w < h ? w : h);
            const double mean = (double)sum / 3 / n, *limit = limits[coarse > 8];
            bool ok = mean < limit[0] && (double)two < limit[1] * n && (double)many < limit[2] * n;
            if (!ok)
                printf("%s, cell %d: off by %.3f, %ld pixels by more than 2, %ld by more than 8\n", name_of(i), cells[c], mean, two, many);
            bad += !ok;
            if (mean > worst_mean[c]) worst_mean[c] = mean;
            if (two > worst_two[c]) worst_two[c] = two;
            if (many > worst_many[c]) worst_many[c] = many;
        }
    }
    for (int c = 0; c < 5; c++)
        printf("%dx%d, cell %d: the worst picture is off by %.3f of 255; %.3f%% of the pixels by more than 2, %ld pixels by more than 8\n",
               w, h, cells[c], worst_mean[c], 100.0 * (double)worst_two[c] / n, worst_many[c]);
    char what[60];
    snprintf(what, sizeof what, "like flow-exact.h at %dx%d", w, h);
    check(!bad, what, "");
    free(p.px);
    free(exact.px);
    free(memory);
}

// Where the swirl turns fast, a straight line from one point to the next can go the wrong way round. That is only a small part of a
// picture, but there whole blocks jump
static void test_swirl(void)
{
    enum { W = 640, H = 360, BLOCK = 8 };
    void *memory;
    struct flow *f = start(W, H, &memory);
    struct picture fine = picture(W, H), coarse = picture(W, H);
    int worst = 0;
    flow_dither(f, 0);
    for (int i = 0; i < 40; i++) {
        struct flow_look l = looks[0];                         // silence, and the swirl of the loudest voice
        l.level = l.bass = l.voice = 1;
        l.box = l.flip = (float)(i % 2);
        l.time = 8 + 0.4f * (float)(i / 2);
        flow_quality(f, 1);
        flow_one(f, &l, fine.px, W * 4);
        for (int c = 2; c < 5; c += 2) {
            flow_quality(f, cells[c]);
            flow_one(f, &l, coarse.px, W * 4);
            for (int block = 0; block < W * H / (BLOCK * BLOCK); block++)
                for (int j = 0; j < 24; j += 8) {
                    int sum = 0;
                    for (int k = 0; k < BLOCK * BLOCK; k++) {
                        int at = (block / (W / BLOCK) * BLOCK + k / BLOCK) * W + block % (W / BLOCK) * BLOCK + k % BLOCK;
                        sum += (int)(coarse.px[at] >> j & 255) - (int)(fine.px[at] >> j & 255);
                    }
                    if (abs(sum) > worst) worst = abs(sum);
                }
        }
    }
    char what[100];
    snprintf(what, sizeof what, "the swirl of a loud voice: no 8x8 pixels are off by more than %.1f", (double)worst / (BLOCK * BLOCK));
    check(worst < 8 * BLOCK * BLOCK, what, "");
    free(fine.px);
    free(coarse.px);
    free(memory);
}

static void test_dots(void)                                    // they hide steps, and must not change what the eye sees as a whole
{
    enum { W = 640, H = 360, BLOCK = 20 };
    void *memory;
    struct flow *f = start(W, H, &memory);
    struct picture dots = picture(W, H), plain = picture(W, H);
    float (*exact)[3] = malloc(sizeof *exact * W * H);
    double worst = 0;
    int far = 0;
    flow_quality(f, 4);
    for (int i = 0; i < LOOKS; i += 4) {                       // quiet, talk later, noise out, box later, box held
        flow_dither(f, 0);
        flow_one(f, &looks[i], plain.px, W * 4);
        flow_dither(f, 1);
        flow_one(f, &looks[i], dots.px, W * 4);
        for (int k = 0; k < W * H; k++) {
            flow_exact(&looks[i], W, H, k % W, k / W, exact[k]);
            for (int j = 0; j < 24; j += 8) far += abs((int)(dots.px[k] >> j & 255) - (int)(plain.px[k] >> j & 255)) > 1;
        }
        for (int y = 0; y < H; y += BLOCK)
            for (int x = 0; x < W; x += BLOCK)
                for (int j = 0; j < 3; j++) {
                    double sum = 0;
                    for (int k = 0; k < BLOCK * BLOCK; k++) {
                        int at = (y + k / BLOCK) * W + x + k % BLOCK;
                        sum += (int)(dots.px[at] >> (16 - 8 * j) & 255) - (double)fe_clamp(exact[at][j], 0, 1) * 255;
                    }
                    sum = fabs(sum) / (BLOCK * BLOCK);
                    if (hypot(x + BLOCK / 2 - W / 2, y + BLOCK / 2 - H / 2) > 0.52 * H && looks[i].box <= 0 && sum > worst) worst = sum;
                }
    }
    char what[100];
    snprintf(what, sizeof what, "dots: no pixel changes by more than 1, no dark part of 20x20 pixels by more than %.2f", worst);
    check(!far && worst < 0.5, what, "");
    free(exact);
    free(dots.px);
    free(plain.px);
    free(memory);
}

// ---- pieces, borders, text

struct work { struct flow *f; int step, pieces, next; const int *order; };

static void *worker(void *context)
{
    struct work *w = context;
    for (int i; (i = __atomic_fetch_add(&w->next, 1, __ATOMIC_RELAXED)) < w->pieces;) flow_piece(w->f, w->step, w->order[i]);
    return NULL;
}

static void test_pieces(void)
{
    enum { W = 500, H = 283 };
    void *memory;
    struct flow *f = start(W, H, &memory);
    struct picture one = picture(W, H), many = picture(W, H);
    int order[600], bad = 0;
    for (int round = 0; round < 60; round++) {
        const struct flow_look *look = &looks[round % (LOOKS + MORE)];
        flow_quality(f, cells[round % 5]);
        flow_one(f, look, one.px, W * 4);
        flow_frame(f, look, many.px, W * 4);
        for (int step = 0; step < FLOW_STEPS; step++) {
            struct work w = { f, step, flow_pieces(f, step), 0, order };
            for (int i = 0; i < w.pieces; i++) {
                int other = rand() % (i + 1);
                order[i] = order[other];
                order[other] = i;
            }
            pthread_t thread[FLOW_HANDS];
            for (int i = 0; i < FLOW_HANDS; i++) pthread_create(&thread[i], NULL, worker, &w);
            for (int i = 0; i < FLOW_HANDS; i++) pthread_join(thread[i], NULL);
        }
        bad += memcmp(one.px, many.px, W * H * 4) != 0;
    }
    check(!bad, "pieces in any order, on 8 cores: the same picture", "");
    free(one.px);
    free(many.px);
    free(memory);
}

static struct { int rows, bad, w, h; bool seen[2000]; } text;

static void over(void *context, uint32_t *rows, size_t pitch, int width, int y0, int y1)
{
    text.bad += context != &text || width != text.w || y0 < 0 || y0 >= y1 || y1 > text.h;
    for (int y = y0; y < y1; y++) {
        uint32_t *row = (uint32_t *)((char *)rows + (size_t)(y - y0) * pitch);
        text.bad += text.seen[y];
        text.seen[y] = true;
        text.rows++;
        row[0] = 0x123456;
        row[width - 1] = 0x654321;
    }
}

// Each piece writes its own rows and nothing else, whatever was there before, for all kinds of sizes
static void test_borders(void)
{
    static const int sizes[][2] = { { 1, 1 }, { 2, 1 }, { 1, 9 }, { 3, 2 }, { 7, 7 }, { 8, 8 }, { 9, 17 }, { 16, 5 }, { 31, 33 },
                                    { 100, 3 }, { 5, 120 }, { 640, 16 }, { 64, 48 }, { 129, 65 }, { 65, 129 }, { 320, 240 }, { 333, 77 },
                                    { 90, 160 } };
    int bad = 0;
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        const int w = sizes[i][0], h = sizes[i][1], line = w + 1 + rand() % 9;
        void *memory;
        struct flow *f = start(w, h, &memory);
        uint32_t *px[2];
        for (int k = 0; k < 2; k++) px[k] = malloc((size_t)(line * h) * 4);
        flow_over(f, over, &text);
        for (int look = 0; look < LOOKS + MORE; look++) {
            flow_quality(f, cells[(unsigned)look % 5]);
            for (int k = 0; k < 2; k++) {
                memset(px[k], k ? 0xff : 0xee, (size_t)(line * h) * 4);
                memset(&text, 0, sizeof text);
                text.w = w, text.h = h;
                flow_frame(f, &looks[look], px[k], (size_t)line * 4);
                for (int step = 0; step < FLOW_STEPS; step++)
                    for (int piece = 0; piece < flow_pieces(f, step); piece++) {
                        int before = text.rows;
                        flow_piece(f, step, piece);
                        for (int y = 0; y < h && step == FLOW_STEPS - 1; y += h > 1 ? h - 1 : 1)       // the first row and the last one
                            bad += (px[k][y * line] >> 24 == 0) != text.seen[y];
                        bad += step < FLOW_STEPS - 1 && text.rows != before;
                    }
                bad += text.bad + (text.rows != h);
            }
            for (int at = 0; at < line * h; at++)
                bad += at % line < w ? px[0][at] != px[1][at] || px[0][at] >> 24 : px[0][at] != 0xeeeeeeee || px[1][at] != 0xffffffff;
            for (int y = 0; y < h; y++) bad += px[0][y * line + w - 1] != 0x654321 || (w > 1 && px[0][y * line] != 0x123456);
        }
        free(px[0]);
        free(px[1]);
        free(memory);
    }
    check(!bad, "18 sizes: writes its own pixels and no other, does not read them, and lets others draw on each row once", "");
}

// A picture comes from its look alone: not from what was in the memory, nor from the picture before it or the quality of that one
static void test_memory(void)
{
    static const int sizes[][2] = { { 1, 1 }, { 8, 8 }, { 24, 24 }, { 129, 65 }, { 328, 200 }, { 333, 240 } };
    int bad = 0;
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        const int w = sizes[i][0], h = sizes[i][1];
        void *memory[2];
        struct flow *f[2] = { start(w, h, &memory[0]), start(w, h, &memory[1]) };
        struct picture a = picture(w, h), b = picture(w, h);
        for (int k = 0; k < 2 * (LOOKS + MORE); k++) {
            const struct flow_look *look = &looks[k % (LOOKS + MORE)];
            flow_quality(f[0], cells[k % 5]);
            flow_one(f[0], look, a.px, (size_t)w * 4);
            flow_quality(f[1], cells[rand() % 5]);
            flow_one(f[1], &looks[rand() % (LOOKS + MORE)], b.px, (size_t)w * 4);
            flow_quality(f[1], cells[k % 5]);
            flow_one(f[1], look, b.px, (size_t)w * 4);
            bad += memcmp(a.px, b.px, (size_t)(w * h) * 4) != 0;
        }
        free(a.px);
        free(b.px);
        free(memory[0]);
        free(memory[1]);
    }
    check(!bad, "the same picture, whatever was in the memory and whatever was drawn before", "");
}

static void test_strange(void)                                 // numbers out of their range count as the nearest one in it
{
    enum { W = 160, H = 90 };
    static const float strange[][2] = { { NAN, 0 }, { -NAN, 0 }, { INFINITY, 1 }, { -INFINITY, 0 }, { 7, 1 }, { -7, 0 }, { 1e38f, 1 },
                                        { 1e-40f, 1e-40f } };
    void *memory;
    struct flow *f = start(W, H, &memory);
    struct picture a = picture(W, H), b = picture(W, H);
    int bad = 0;
    for (unsigned i = 0; i < sizeof strange / sizeof *strange; i++)
        for (int k = 0; k < 10; k++) {
            struct flow_look l = looks[LOOKS + i], m = l;
            *number(&l, k) = strange[i][0];
            *number(&m, k) = k ? strange[i][1] : fabsf(strange[i][0]) < 1e6f ? strange[i][0] : 0;
            flow_one(f, &l, a.px, W * 4);
            flow_one(f, &m, b.px, W * 4);
            bad += memcmp(a.px, b.px, W * H * 4) != 0;
        }
    static const int cell[][2] = { { -8, 1 }, { 0, 1 }, { 3, 2 }, { 7, 4 }, { 16, 8 }, { 1000, 8 } };
    for (unsigned i = 0; i < sizeof cell / sizeof *cell; i++) {
        flow_quality(f, cell[i][0]);
        flow_one(f, &looks[LOOKS], a.px, W * 4);
        flow_quality(f, cell[i][1]);
        flow_one(f, &looks[LOOKS], b.px, W * 4);
        bad += memcmp(a.px, b.px, W * H * 4) != 0;
    }
    check(!bad, "strange numbers", "");
    free(a.px);
    free(b.px);
    free(memory);
}

static void test_again(void)                                   // from FLOW_AGAIN back to 0 less changes than from one picture to the next
{
    enum { W = 640, H = 360 };
    static const float moments[2][2] = { { (float)(FLOW_AGAIN - 0.0005), 0 }, { 1, 1.02f } };
    void *memory;
    struct flow *f = start(W, H, &memory);
    struct picture a = picture(W, H), b = picture(W, H);
    long moved[2] = { 0 };
    flow_quality(f, 2);
    flow_dither(f, 0);
    for (int i = 0; i < LOOKS + MORE; i++)
        for (int k = 0; k < 2; k++) {
            struct flow_look l = looks[i];
            l.time = moments[k][0];
            flow_one(f, &l, a.px, W * 4);
            l.time = moments[k][1];
            flow_one(f, &l, b.px, W * 4);
            for (int j = 0; j < W * H * 3; j++)
                moved[k] += abs((int)(a.px[j / 3] >> j % 3 * 8 & 255) - (int)(b.px[j / 3] >> j % 3 * 8 & 255)) > 2;
        }
    char what[120];
    snprintf(what, sizeof what, "the time begins again: %ld colours change by more than 2, in other 20 ms %ld do", moved[0], moved[1]);
    check(moved[0] * 4 < moved[1], what, "");
    free(a.px);
    free(b.px);
    free(memory);
}

static int seeds(const char *directory)                        // in the form of fuzz-flow.c: size, cell, dots, gap, the look, the spectrum
{
    for (int i = 0; i < LOOKS + MORE; i++) {
        char name[300];
        snprintf(name, sizeof name, "%s/%d", directory, i);
        FILE *to = fopen(name, "wb");
        if (!to) return 1;
        const unsigned char how[4] = { (unsigned char)i, (unsigned char)i, (unsigned char)(i / 5), (unsigned char)i };
        fwrite(how, 1, 4, to);
        for (int k = 0; k < 10; k++) fwrite(number(&looks[i], k), 4, 1, to);
        fwrite(spectra[i], 1, 256, to);
        fclose(to);
    }
    return 0;
}

static int speed(int w, int h)
{
    void *memory;
    struct flow *f = start(w, h, &memory);
    struct picture p = picture(w, h);
    printf("%dx%d, one core, ms (the longest piece)\n%-12s", w, h, "");
    for (int c = 0; c < 5; c++) printf("  cell %-2d       ", cells[c]);
    for (int i = 0; i < LOOKS; i++) {
        printf("\n%-12s", name_of(i));
        for (int c = 0; c < 5; c++) {
            double best = 1e9, longest = 1e9;
            flow_quality(f, cells[c]);
            for (int round = 0; round < 7; round++) {
                struct timespec a, b, d;
                double piece = 0;
                clock_gettime(CLOCK_MONOTONIC, &a);
                b = a;
                flow_frame(f, &looks[i], p.px, (size_t)w * 4);
                for (int step = 0; step < FLOW_STEPS; step++)
                    for (int k = 0; k < flow_pieces(f, step); k++, b = d) {
                        flow_piece(f, step, k);
                        clock_gettime(CLOCK_MONOTONIC, &d);
                        double took = (double)(d.tv_sec - b.tv_sec) * 1e3 + (double)(d.tv_nsec - b.tv_nsec) * 1e-6;
                        if (took > piece) piece = took;
                    }
                double all = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) * 1e-6;
                if (all < best) best = all;
                if (piece < longest) longest = piece;
            }
            printf("  %5.2f (%.2f)  ", best, longest);
        }
    }
    printf("\n");
    free(p.px);
    free(memory);
    return 0;
}

// ---- a shot of the running system, taken in silence. Then all numbers of the look are 0, but its time is not known, and in the voice box
// not how far the glow has breathed in. Some points of the shot are enough to find both. After that every pixel has to be right

static double off_by(struct picture shot, const struct flow_look *l, int points, bool glow)    // at points in the orb, or around it
{
    const int side = shot.w < shot.h ? shot.w : shot.h;
    double sum = 0;
    for (int i = 0; i < points; i++) {
        double at = (i + 0.5) / points, r = side * (glow ? 0.32 + 0.08 * at : 0.26 * sqrt(at)), angle = i * 2.4;
        int x = (int)(shot.w / 2 + r * cos(angle)), y = (int)(shot.h / 2 + r * sin(angle));
        uint32_t is = shot.px[y * shot.w + x], c = flow_exact_colour(l, shot.w, shot.h, x, y);
        for (int j = 0; j < 24; j += 8) sum += abs((int)(is >> j & 255) - (int)(c >> j & 255));
    }
    return sum / points / 3;
}

static void find(struct picture shot, struct flow_look *l, float *what, double from, double to, double step, int points)
{
    double least = 1e9, best = from;
    for (double v = from; v <= to; v += step) {
        *what = (float)v;
        double off = off_by(shot, l, points, what == &l->breath);
        if (off < least) least = off, best = v;
    }
    *what = (float)best;
}

static int shot(const char *file, bool box)
{
    int w = 0, h = 0, most = 0;
    FILE *from = fopen(file, "rb");
    if (!from || fscanf(from, "P6 %d %d 255", &w, &h) != 2 || w < 64 || h < 64 || w > 8192 || h > 8192 || fgetc(from) == EOF) {
        printf("%s is no PPM file\n", file);
        return 1;
    }
    struct picture is = picture(w, h), exact = picture(w, h);
    for (int i = 0; i < w * h; i++)
        for (int j = 0; j < 3; j++) is.px[i] = is.px[i] << 8 | (unsigned)(fgetc(from) & 255);
    fclose(from);
    static const unsigned char silence[256];
    struct flow_look l = { .spectrum = silence, .box = box, .rest = box };
    find(is, &l, &l.time, 0, FLOW_AGAIN / 4, 0.05, 40);        // then it comes again, all but the ripple, which is not there now
    for (double step = 0.005; step > 0.0002; step /= 10) find(is, &l, &l.time, l.time - 12 * step, l.time + 12 * step, step, 300);
    if (box) find(is, &l, &l.breath, 0, 1, 0.004, 300);
    exact_picture(&l, exact);
    double sum = 0;
    long two = 0, eight = 0;
    const int text = h / 10;                                   // rows at the top and bottom that may have text on them
    for (int i = text * w; i < (h - text) * w; i++) {
        int pixel = 0;
        for (int j = 0; j < 24; j += 8) {
            int off = abs((int)(is.px[i] >> j & 255) - (int)(exact.px[i] >> j & 255));
            sum += off;
            if (off > pixel) pixel = off;
        }
        two += pixel > 2;
        eight += pixel > 8;
        if (pixel > most) most = pixel;
    }
    sum /= (h - 2 * text) * w * 3.0;
    char what[200];
    snprintf(what, sizeof what, "the shot is the picture of the original at %.3f s: off by %.2f of 255, dots included; %ld of %d pixels "
             "by more than 2, %ld by more than 8, %d at most", l.time, sum, two, (h - 2 * text) * w, eight, most);
    check(sum < 0.45 && eight < 100, what, "");
    free(is.px);
    free(exact.px);
    return failed;
}

int main(int argc, char **argv)
{
    make_looks();
    if (argc > 2 && !strcmp(argv[1], "shot")) return shot(argv[2], argc > 3);
    if (argc > 1 && strcmp(argv[1], "speed")) return seeds(argv[1]);
    if (argc > 1) return speed(argc > 3 ? atoi(argv[2]) : 1280, argc > 3 ? atoi(argv[3]) : 720);
    test_originals();
    test_exact(640, 360, 0, 1);
    test_exact(1280, 720, 0, 5);                               // the second of them has bars of full length that hang inward
    test_exact(1920, 1080, 6, 11);
    test_exact(360, 641, 1, 4);
    test_exact(1216, 1201, 4, 12);                             // above 1200 distances are counted in larger steps
    test_swirl();
    test_dots();
    test_pieces();
    test_borders();
    test_memory();
    test_strange();
    test_again();
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
