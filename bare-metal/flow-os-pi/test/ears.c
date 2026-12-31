// The speech engine. Small models that the test makes itself: every step has to give what the same arithmetic gives in ears-small.h, for
// each format of the weights; with one core and with several; broken files are refused.
//   ears [-f] MODEL.ears FILE.gold...    a real model against PyTorch (tools/ears/golden.py)
// -f: each step gets the original values from the step before. Whole numbers need that: an input that is rounded the other way, because it
// differs in the last bit of a float, turns some others around in the next step, and after a few layers all rounding is another one.
#include "../src/core/ears-in.h"
#include "../src/core/ears-words.h"
#include "ears-small.h"
#ifdef __linux__                                               // the first half also runs on a board without a system
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef __linux__
enum { EVERY = 1 };
#else
enum { EVERY = 2 };                                            // an emulator needs 40 times as long
#endif
static int failed;
static void check(bool good, const char *what)
{
    if (!good) failed++;
    printf("%s %s\n", good ? "ok     " : "FAILED ", what);
}

// ---- every step against golden values

static struct { double worst; char at[24]; bool loud; } seen;

// How large is the difference beside the values themselves, as root mean squares
static void compare(const void *gold, const char *name, const float *x, size_t step, double allowed)
{
    const struct entry *e = find_entry(gold, name, 0);
    if (!e) return;
    const float *want = (const float *)(const void *)((const char *)gold + e->at);
    double off = 0, all = 1e-30;
    for (uint32_t r = 0; r < e->rows; r++)
        for (uint32_t c = 0; c < e->cols; c++) {
            const double a = want[(size_t)r * e->cols + c], d = x[r * step + c] - a;
            off += d * d, all += a * a;
        }
    const double part = sqrt(off / all);
    if (!(part <= seen.worst)) seen.worst = part, memcpy(seen.at, e->name, sizeof seen.at);
    const bool good = part <= allowed;
    if (seen.loud || !good) printf("%s %-8s %5u x %-5u off by %.1e\n", good ? "       " : "FAILED ", name, e->rows, e->cols, part);
    failed += !good;
}

static void force(struct ears *e, const void *gold, const char *name, const float *gain, const struct matrix *m, int matrices)
{
    static float room[1024] __attribute__((aligned(64)));
    const struct entry *x = find_entry(gold, name, 0);
    if (!x) return;
    for (int t = 0; t < e->frames; t++) {
        float *to = e->x + (size_t)t * x->cols;
        memcpy(to, (const float *)(const void *)((const char *)gold + x->at) + (size_t)t * x->cols, x->cols * sizeof *to);
        if (gain) norm(room, to, gain, (int)x->cols);
        for (int i = 0; i < matrices; i++) feed(m + i, &e->in, t, gain ? room : to);
    }
}

// true: the same text. as_it_comes: the golden values know nothing of quiet phrases that are made louder
static bool follow(struct ears *e, const void *gold, double allowed, bool quick, bool forced, bool as_it_comes)
{
    const struct entry *pcm = find_entry(gold, "pcm", 0), *best_ = find_entry(gold, "best", 0), *trace = find_entry(gold, "trace", 0);
    const int two = best_ && trace && !quick;                  // which of the texts
    const struct entry *tokens = find_entry(gold, "tokens", two), *text = find_entry(gold, "text", two);
    const uint32_t *way = trace ? (const uint32_t *)(const void *)((const char *)gold + trace->at) : NULL;
    uint32_t k = 0, blank = (uint32_t)e->net.tokens;
    const size_t d = (size_t)e->net.width, picture = (size_t)(e->net.mels / 4 * e->net.channels);
    const int before = failed;
    char name[24];
    seen.worst = 0, seen.at[0] = 0;
    ears_quick(e, quick);
    ears_hear(e, (const int16_t *)(const void *)((const char *)gold + pcm->at), (int)pcm->cols);
    if (as_it_comes) e->guard = e->net.guard;
#define STEP(gain, matrix_, n) do { compare(gold, name, e->x, d, allowed); if (forced) force(e, gold, name, gain, matrix_, n); } while (0)
    for (int n; (n = ears_pieces(e));) {
        const int first = e->at;
        const struct layer *l = e->layer + e->part;
        for (int i = n - 1; i >= 0; i--) ears_piece(e, i);
        snprintf(name, sizeof name, "%02d", e->part);
        switch (e->step) {
        case MEL: compare(gold, "log", e->tenth, (size_t)e->net.mels, allowed); break;
        case LEVEL: compare(gold, "mel", e->tenth, (size_t)e->net.mels, allowed); break;
        case HALVE: compare(gold, "sub.2", e->quarter, picture, allowed); break;
        case HALVE_AGAIN: if (e->net.sub_out.way == FLOATS) compare(gold, "sub.4", e->in.f, e->in.step, allowed); break;
        case SUB: snprintf(name, sizeof name, "sub"); STEP(NULL, NULL, 0); break;
        case FF1:
            if (!e->part) break;
            snprintf(name, sizeof name, "%02d", e->part - 1);
            STEP(l->ff1.norm, &l->ff1.in, 1);
            break;
        case ATT: snprintf(name + 2, sizeof name - 2, ".ff1"); STEP(l->att.norm, &l->att.q, 3); break;
        case CONV: snprintf(name + 2, sizeof name - 2, ".att"); STEP(l->conv.norm, &l->conv.in, 1); break;
        case FF2: snprintf(name + 2, sizeof name - 2, ".conv"); STEP(l->ff2.norm, &l->ff2.in, 1); break;
        case LAST:
            snprintf(name, sizeof name, "%02d", e->net.layers - 1);
            STEP(NULL, !e->ctc ? &e->net.join_enc : e->net.blocks ? &e->net.ctc[0].in : &e->net.score, 1);
            break;
        case CTC_NEXT:
            snprintf(name, sizeof name, "ctc.%d", e->part);
            STEP(NULL, e->part + 1 < e->net.blocks ? &e->net.ctc[e->part + 1].in : &e->net.score, 1);
            break;
        case SCORE: compare(gold, "scores", e->y, e->y_step, allowed); break;
        case AHEAD:                                            // the decisions one after the other
            for (; way && k < trace->rows && way[3 * k] < (uint32_t)(first + 4); k++) {
                const uint32_t t = way[3 * k], token = way[3 * k + 1];
                if (t < (uint32_t)first) break;                // it has taken another way already
                const float *y = e->y + (t - (uint32_t)first) * e->y_step;
                snprintf(name, sizeof name, "join.%u", k);
                compare(gold, name, y, e->y_step, allowed);
                if ((uint32_t)best(y, (int)blank + 1) != token && !forced) printf("FAILED  decision %u: another token\n", k), failed++;
                if (token != blank) { k++; break; }
            }
            break;
        default: break;
        }
    }
    static char said[65536];
    const bool length = ears_text(e, said, sizeof said) == (int)text->cols && e->tokens == (int)tokens->cols;
    return failed == before && ears_done(e) == 1 && length && !memcmp(said, (const char *)gold + text->at, text->cols)
        && !memcmp(e->token, (const char *)gold + tokens->at, 4 * tokens->cols) && (!way || quick || k == trace->rows);
}

// In memory without any sensible number in it: whoever reads before writing will be seen
static struct ears *start(const void *model, size_t n, int samples)
{
    const size_t size = ears_size(model, n, samples);
    if (!size) return NULL;
    void *memory = aligned_alloc(64, size);
    memset(memory, 0xff, size);
    return ears_start(memory, model, n, samples);
}

#ifdef __linux__
static const void *open_file(const char *path, size_t *size)
{
    const int f = open(path, O_RDONLY);
    struct stat s;
    if (f < 0 || fstat(f, &s)) { perror(path); exit(2); }
    const void *p = mmap(NULL, (size_t)s.st_size, PROT_READ, MAP_PRIVATE, f, 0);
    if (p == MAP_FAILED) { perror(path); exit(2); }
    close(f);
    *size = (size_t)s.st_size;
    return p;
}

static int against_files(int count, char **argument)
{
    const bool forced = !strcmp(argument[1], "-f");
    if (forced) count--, argument++;
    if (count < 3) return fprintf(stderr, "ears [-f] MODEL.ears FILE.gold...\n"), 2;
    size_t n;
    const void *model = open_file(argument[1], &n);
    seen.loud = getenv("LOUD") != NULL;
    const double allowed = getenv("ALLOWED") ? atof(getenv("ALLOWED")) : 1e-4;
    struct ears *e = start(model, n, 30 * EARS_RATE);
    if (!e) return fprintf(stderr, "%s is no model\n", argument[1]), 2;
    for (int i = 2; i < count; i++) {
        size_t g;
        const void *gold = open_file(argument[i], &g);
        for (int quick = 0; quick < (e->net.ways == 3 ? 2 : 1); quick++) {
            const bool same = follow(e, gold, allowed, quick, forced, true);
            printf("%s %6.2f s of sound, %3d frames, %3d tokens: %s text; at most %.1e of the values off (%s)\n",
                   same ? "ok     " : "FAILED ", e->samples / 16000.0, e->frames, e->tokens, same ? "the same" : "ANOTHER", seen.worst,
                   seen.at);
            failed += !same;
        }
    }
    free(e);
    printf(failed ? "FAILED: %d\n" : "ok, %d differences\n", failed);
    return failed != 0;
}
#endif

// ---- small models

static const struct { const char *name; struct shape s; } shapes[] = {
    { "CTC, one layer", { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1, .tokens = 9,
                          .ways = 1 } },
    { "CTC with 2 blocks", { .mels = 24, .channels = 32, .width = 128, .layers = 2, .inner = 176, .taps = 9, .left = -1, .right = -1,
                             .tokens = 20, .ways = 1, .blocks = 2 } },
    { "CTC that sees 3 back, 1 ahead", { .mels = 8, .channels = 16, .width = 64, .layers = 3, .inner = 48, .taps = 63, .left = 3,
                                         .right = 1, .tokens = 30, .ways = 1, .blocks = 1 } },
    { "RNN-T", { .mels = 16, .channels = 16, .width = 64, .layers = 1, .inner = 64, .taps = 5, .left = -1, .right = -1, .tokens = 7,
                 .ways = 2, .memory = 32, .join = 48, .most = 3 } },
    { "TDT and CTC", { .mels = 16, .channels = 48, .width = 192, .layers = 2, .inner = 64, .taps = 1, .left = -1, .right = 0, .tokens = 9,
                       .ways = 3, .memory = 48, .join = 32, .steps = 5, .most = 2 } },
    { "TDT with many tokens", { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1,
                                .tokens = 240, .ways = 2, .memory = 16, .join = 16, .steps = 15, .most = 4 } },
};
enum { SHAPES = sizeof shapes / sizeof *shapes };

static const struct { const char *name; struct packing p; } packings[] = {         // the emulator only takes every second one
    { "f32", { F32, 1, 1, 0, 0 } }, { "f32, 8 rows", { F32, 8, 1, 0, 0 } }, { "f16", { F16, 1, 1, 0, 0 } },
    { "f16, 8 rows", { F16, 8, 1, 0, 0 } }, { "bf16", { BF16, 1, 1, 0, 0 } }, { "bf16, 8 rows", { BF16, 8, 1, 0, 0 } },
    { "i4", { I4, 1, 32, 32, 7 } },
    { "i4, 8 rows, scales for 64", { I4, 8, 32, 64, 7 } }, { "i8", { I8, 1, 1, 0, 127 } }, { "i8, 8 x 4", { I8, 8, 4, 0, 127 } },
    { "i4, 4 rows", { I4, 4, 32, 32, 7 } }, { "i8 x i8", { I8, 4, 32, 0, 127 } }, { "i8, 4 x 16, scales for 16", { I8, 4, 16, 16, 127 } },
    { "i7 x i8", { I8, 4, 32, 0, 63 } }, { "f32, 4 rows", { F32, 4, 1, 0, 0 } }, { "f32, 3 x 5", { F32, 3, 5, 0, 0 } },
};
enum { PACKINGS = sizeof packings / sizeof *packings };

static void make_sound(int16_t *to, int samples)               // something like a voice: some tones that change, noise, a pause
{
    uint32_t dice_ = 5;
    for (int i = 0; i < samples; i++) {
        const double t = i / 16000.0, loud = 9000 * sin(3 * t) * sin(3 * t) * (i % 9000 > 1500);
        const double low = sin(1200 * t + 40 * sin(9 * t)), high = sin(14000 * t * (1 + 0.1 * sin(5 * t)));
        dice_ = dice_ * 1664525 + 1013904223;
        to[i] = (int16_t)(loud * (low + 0.5 * sin(5100 * t) + 0.3 * high) + (double)(dice_ >> 24) - 128);
    }
}

static int16_t sound[60000], far[60000];                       // far: the same, much quieter

static void small_models(void)
{
    static const int lengths[] = { 9 * 160 + 7, 1280, 20487, 5000 };                               // a long one after a short one, and back
    for (int k = 0; k < SHAPES; k++) {
        double worst = 0, worst_whole = 0;
        const int before = failed;
        int texts = 0;
        for (int p = EVERY - 1; p < PACKINGS; p += EVERY) {
            size_t n;
            uint8_t *model = make_model(&shapes[k].s, packings[p].p, (uint32_t)(k * 100 + 7), &n);
            struct ears *e = start(model, n, 20487);
            if (!e) { printf("FAILED  %s, %s: refused\n", shapes[k].name, packings[p].name), failed++; continue; }
            const bool whole = e->layer->ff1.in.way != FLOATS;
            const bool quickly = packings[p].p.format == I8 && packings[p].p.deep == 32;
            if (whole != quickly) printf("FAILED  %s: another way\n", packings[p].name), failed++;
            for (int i = 0; i < 4 / EVERY; i++) {
                uint8_t *gold = hear_slowly(model, &shapes[k].s, (i % 2 ? far : sound) + 100 * i, lengths[i]);
                for (int quick = 0; quick < (e->net.ways == 3 ? 2 : 1); quick++) {
                    // Inputs of 8 bits are not exact: then each step begins with the right values, and the text can be another one
                    const bool same = follow(e, gold, whole ? 0.07 : 3e-5, quick, whole, false);
                    if (!same && !whole) printf("FAILED  %s, %s: another text\n", shapes[k].name, packings[p].name), failed++;
                    if (whole) worst_whole = fmax(worst_whole, seen.worst);
                    else worst = fmax(worst, seen.worst);
                    texts += e->tokens > 0;
                }
                free(gold);
            }
            free(e);
            free(model);
        }
        printf("%s %s: %d formats, %d sounds: at most %.1e of the values off, %.1e with 8-bit inputs; %d texts\n",
               failed == before && texts ? "ok     " : "FAILED ", shapes[k].name, PACKINGS / EVERY, 4 / EVERY, worst, worst_whole, texts);
        failed += !texts;
    }
}

// ---- products and curves alone

static void products(void)                                     // whole numbers: to the last bit
{
#define APART __attribute__((aligned(64)))
    static float x[1024] APART, f[16 * 1024] APART, y[16 * 96] APART, row_scale[96] APART, offset[96] APART, room[BAND * PART] APART;
    static float scale[16];
    static int8_t values[96 * 1024] APART, q[16 * 1024] APART;
    static int32_t zero[16], sum[16], sums[2 * 96] APART;
    struct maker random = { .dice = 11 };
    int wrong[3] = { 0 }, tried[3] = { 0 };
    for (int k = 0; k < 400; k++) {
        const int largest_ = k % 3 ? 63 : 127, rows = 1 + (int)(random.dice >> 9) % 70, frames = 1 + k % 11;
        const int cols = 16 * (1 + (int)(random.dice >> 17) % (k % 5 ? 20 : 64)), wide = (int)up((size_t)cols, 32);
#define VALUE(r, c) values[(r) / 4 * 4 * wide + (c) / 32 * 128 + (r) % 4 * 32 + (c) % 32]
        memset(values, 0, sizeof values);
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                const double d = k % 7 ? dice(&random) * 1.4 : dice(&random) > 0 ? 1 : -1;         // every seventh time only the largest
                VALUE(r, c) = (int8_t)lrint(fmax(-1, fmin(1, d)) * largest_);
            }
            row_scale[r] = (float)(0.01 + fabs(dice(&random))), offset[r] = (float)dice(&random);
        }
        if (largest_ == 127 && k % 7 == 0) values[0] = -128;   // does not come from our converter, but it is a byte
        values[0] = values[0] ? values[0] : (int8_t)largest_;
        VALUE(rows - 1, 0) = (int8_t)largest_;
        struct matrix m = { .values = (const uint8_t *)values, .scale = row_scale, .offset = k % 4 ? offset : NULL, .rows = rows,
                            .cols = cols, .wide = wide, .format = I8, .pack = 4, .deep = 32, .group = cols };
        matrix_look(&m, sums);
        const struct input in = { frames, 1024, f, q, scale, zero, sum };
        for (int t = 0; t < frames; t++) {
            for (int c = 0; c < cols; c++) {
                const double d = k % 7 ? dice(&random) : dice(&random) > 0 ? 1 : -1;
                x[c] = t == 2 ? 0 : (float)(t == 1 ? fabs(d) : t == 3 ? 1e6 * (d - 0.5) : t == 4 ? 1e-9 * d : d);
            }
            feed(&m, &in, t, x);
        }
        for (int i = 0; i < 16 * 96; i++) y[i] = NAN;
        for (int row = 0; row < rows; row += 16) multiply(&m, &in, y, 96, row, least(row + 16, rows), room);
        for (int t = 0; t < frames; t++)
            for (int r = 0; r < rows; r++) {
                int64_t all = 0;
                for (int c = 0; c < cols; c++) all += (int64_t)(q[t * 1024 + c] - zero[t]) * VALUE(r, c);
                const float want = (float)all * (row_scale[r] * scale[t]) + (m.offset ? offset[r] : 0);
                tried[m.way]++;
                wrong[m.way] += !(fabsf(y[t * 96 + r] - want) <= 2e-7f * (fabsf(want) + fabsf(offset[r])));
            }
        for (int i = 0; i < 16 * 96; i++) wrong[m.way] += (i / 96 >= frames || i % 96 >= (int)up((size_t)rows, 8)) && !isnan(y[i]);
        if (m.way != (largest_ == 63 ? HALVES : WHOLE)) wrong[m.way]++;
    }
    char what[128];
    snprintf(what, sizeof what, "products of whole numbers: %d of %d and %d of %d wrong", wrong[WHOLE], tried[WHOLE], wrong[HALVES],
             tried[HALVES]);
    check(tried[WHOLE] > 9000 && tried[HALVES] > 9000 && !wrong[WHOLE] && !wrong[HALVES], what);

    // Two values, chosen so that rounding was about to make -65 of the smaller one: the first three on a processor that multiplies and
    // adds in one step, the last one without. The sums of the largest products have to fit then, too
    static const float two[][2] = { { -1.07480502f, 2.66492748f }, { -1.04505479f, 0.563696265f }, { -0.412302196f, 2.14196014f },
                                    { -0.21123755f, 1.93493533f } };
    memset(values, -63, sizeof values);
    for (int i = 0; i < 96; i++) row_scale[i] = 1;
    struct matrix m = { .values = (const uint8_t *)values, .scale = row_scale, .rows = 4, .cols = 512, .wide = 512, .format = I8, .pack = 4,
                        .deep = 32, .group = 512 };
    matrix_look(&m, sums);
    const struct input in = { 4, 1024, f, q, scale, zero, sum };
    bool fits = m.way == HALVES;
    for (int t = 0; t < 4; t++) {
        for (int c = 0; c < 512; c++) x[c] = two[t][c % 32 < 4];
        feed(&m, &in, t, x);
    }
    multiply(&m, &in, y, 96, 0, 4, room);
    for (int t = 0; t < 4; t++) {
        int all = 0;
        for (int c = 0; c < 512; c++) {
            all += (q[t * 1024 + c] - zero[t]) * -63;
            fits &= q[t * 1024 + c] >= -64 && q[t * 1024 + c] <= 64;
        }
        fits &= fabsf(y[t * 96] - (float)all * scale[t]) <= 1e-6f * fabsf(y[t * 96]);
    }
    check(fits, "whole numbers: the smallest is -64, however the zero gets rounded");

    static float w[96 * 1024] APART;                           // floats, in bands of 8 rows
    double worst = 0;
    int outside = 0;
    for (int k = 0; k < 60; k++) {
        const int rows = 1 + (int)(random.dice >> 9) % 70, frames = 1 + k % 11;
        const int cols = 16 * (1 + (int)(random.dice >> 17) % (k % 5 ? 20 : 64));
        const struct matrix m = { .values = (const uint8_t *)w, .offset = offset, .rows = rows, .cols = cols, .wide = cols, .format = F32,
                                  .pack = 8, .deep = 1, .way = FLOATS };
        const struct input in = { .frames = frames, .step = 1024, .f = f };
        for (int i = 0; i < (int)up((size_t)rows, 8) * cols; i++) w[i] = (float)dice(&random);
        for (int i = 0; i < frames * 1024; i++) f[i] = (float)dice(&random);
        for (int i = 0; i < 16 * 96; i++) y[i] = NAN;
        for (int row = 0; row < rows; row += 16) multiply(&m, &in, y, 96, row, least(row + 16, rows), room);
        for (int t = 0; t < 16; t++)
            for (int r = 0; r < 96; r++) {
                double all = offset[r], size = 1;
                for (int c = 0; r < rows && c < cols; c++) {
                    const double p = (double)f[t * 1024 + c] * w[r / 8 * 8 * cols + c * 8 + r % 8];
                    all += p, size += fabs(p);
                }
                if (t < frames && r < rows) worst = fmax(worst, fabs(y[t * 96 + r] - all) / size);
                else outside += (t >= frames || r >= (int)up((size_t)rows, 8)) && !isnan(y[t * 96 + r]);
            }
    }
    snprintf(what, sizeof what, "products of floats: at most %.1e of the sum off, %d written outside", worst, outside);
    check(worst < 1e-6 && !outside, what);
}

static void halves(void)                                       // all numbers of half precision there are
{
    static uint16_t all[65536];
    static float to[65536];
    bool good = true;
    for (int i = 0; i < 65536; i++) all[i] = (uint16_t)i;
    const struct matrix m = { .values = (const uint8_t *)all, .rows = 1, .cols = 65536, .wide = 65536, .format = F16, .pack = 1,
                              .deep = 1 };
    matrix_row(&m, 0, to);
    for (int i = 0; i < 65536; i++) {
        const double want = half_value((uint16_t)i);
        good &= isnan(want) ? isnan(to[i]) : to[i] == want && !signbit(to[i]) == !signbit(want);
    }
    check(good, "numbers of half precision");
}

static void curves(void)
{
    static float x[1024] APART, y[1024] APART, one[1024] APART;
    double off[4] = { 0 };
    for (int i = 0; i < 1024; i++) x[i] = (float)((i - 512) * (i % 3 ? 0.07 : 0.0003)), one[i] = 1;
    double rough = 0;
    silu(y, x, 1024, true);
    for (int i = 0; i < 1024; i++) rough = fmax(rough, fabs(y[i] - x[i] * bow(x[i])) / fmax(1, fabs(x[i])));
    gate(y, one, x, 1024, true);
    for (int i = 0; i < 1024; i++) rough = fmax(rough, fabs(y[i] - bow(x[i])));
    silu(y, x, 1024, false);
    for (int i = 0; i < 1024; i++) off[0] = fmax(off[0], fabs(y[i] - x[i] * bow(x[i])) / fmax(fabs(x[i] * bow(x[i])), 1e-30));
    gate(y, one, x, 1024, false);
    for (int i = 0; i < 1024; i++) off[1] = fmax(off[1], fabs(y[i] / bow(x[i]) - 1));
    memcpy(y, x, sizeof x);
    tangent(y, 1024);
    for (int i = 0; i < 1024; i++) off[2] = fmax(off[2], fabs(y[i] - tanh(x[i])) / fmax(fabs(tanh(x[i])), 1e-30));
    double sum = 0;
    for (int i = 0; i < 1024; i++) sum += exp(x[i]);
    memcpy(y, x, sizeof x);
    soften(y, 1024);
    for (int i = 0; i < 1024; i++) off[3] = fmax(off[3], fabs(y[i] / (exp(x[i]) / sum) - 1));
    char what[128];
    snprintf(what, sizeof what, "curves: at most %.1e, %.1e, %.1e and %.1e of a value off, the rough ones %.1e", off[0], off[1], off[2],
             off[3], rough);
    check(off[0] < 6e-6 && off[1] < 6e-6 && off[2] < 2e-6 && off[3] < 6e-6 && rough < 4e-5, what);
    for (int i = 0; i < 1024; i++) one[i] = x[i] + 1000;       // e^1000 would be too large
    soften(one, 1024);
    double most_ = 0;
    for (int i = 0; i < 1024; i++) most_ = fmax(most_, fabs(one[i] - y[i]));
    check(most_ < 1e-4, "softmax of large numbers");

    // what is no number may give anything, but the others must not notice, and the best one has to be one of them
    static const float odd[] = { NAN, INFINITY, -INFINITY, 1e38f, -1e38f, 0, -0.0f, 1e-40f };
    bool good = true;
    for (int k = 0; k < 8; k++) {
        for (int i = 0; i < 1024; i++) x[i] = i == 77 + k ? odd[k] : (float)(i % 13);
        silu(y, x, 1024, k % 2);
        for (int i = 0; i < 1024; i++) good &= i == 77 + k || fabs(y[i] - i % 13 * bow(i % 13)) < 1e-4;
        const int at = best(x, 1024);
        good &= at >= 0 && at < 1024 && (x[at] >= 12 || isnan(odd[k]));
    }
    check(good, "curves with numbers that are none");
    for (int i = 0; i < 1024; i++) x[i] = NAN;
    check(best(x, 1000) >= 0 && best(x, 1000) < 1000, "the best of nothing");
    good = true;
    for (int n = 1; n < 40; n++)
        for (int k = 0; k < n; k++) {                          // equal ones behind it, and a larger one behind the end
            float *at = x + (n + k) % 4;
            for (int i = 0; i < 48; i++) at[i] = i >= n ? 9 : i >= k ? -1 : -2;
            good &= best(at, n) == k;
        }
    check(good, "the best one, of any number");
}

// ---- with a file that says which tokens follow each other

static void words(void)
{
    const struct shape *s = &shapes[1].s;
    size_t n, bytes, strange;
    uint8_t *model = make_model(s, packings[1].p, 9, &n), *other = make_model(&shapes[2].s, packings[1].p, 9, &strange);
    uint8_t *file = make_words(model, s->tokens, 4, &bytes);
    struct ears *e = start(model, n, 60000);
    const size_t size = ears_words_size(e, file, bytes);
    void *memory = aligned_alloc(64, size), *own = aligned_alloc(64, size);
    memset(memory, 0xff, size);
    bool good = size && ears_words(e, memory, file, bytes) == 1;
    struct words *w = words_start(own, file, bytes, e->longest / 1280 + 1, WORDS_WIDTH);
    int differ = 0;
    static const int lengths[] = { 60000, 40960, 41600, 1280, 20000 };                             // 47, 32, 33, 1 and 16 frames
    for (int i = 0; i < 5 / EVERY; i++) {
        uint8_t *gold = hear_slowly(model, s, sound, lengths[i]);
        const struct entry *scores = find_entry(gold, "scores", 0), *plainly = find_entry(gold, "tokens", 0);
        words_hear(w);
        for (uint32_t t = 0; t < scores->rows; t++) {
            struct guess best_[WORDS_GUESSES];
            float nothing;
            const int k = words_guess((const float *)(const void *)(gold + scores->at) + t * scores->cols, s->tokens, best_, &nothing);
            words_frame(w, best_, k, nothing);
        }
        static uint32_t want[100];
        const int count = words_tokens(w, want, 100);
        ears_hear(e, sound, lengths[i]);
        for (int k; (k = ears_pieces(e));) for (int j = k - 1; j >= 0; j--) ears_piece(e, j);
        good &= e->frames == (int)scores->rows && e->tokens == count && e->known == count && !memcmp(e->token, want, 4 * (size_t)count);
        differ += count != (int)plainly->cols || memcmp(want, gold + plainly->at, 4 * (size_t)count);
        free(gold);
    }
    check(good && differ, "the quick way with words: the same as with the scores of the plain arithmetic");
    good = ears_words(e, NULL, NULL, 0) == 1;                  // and without them again
    uint8_t *gold = hear_slowly(model, s, sound, 20000);
    good &= follow(e, gold, 3e-5, true, false, false);
    struct ears *stranger = start(other, strange, 20000);
    good &= !ears_words(stranger, memory, file, bytes) && !stranger->words;
    file[bytes - 1] ^= 1;
    good &= !ears_words_size(e, file, bytes) && !ears_words_size(e, file, bytes - 64) && !ears_words_size(e, NULL, bytes);
    file[24]++;                                                // another number of tokens
    good &= !ears_words(e, memory, file, bytes) && !e->words;
    check(good, "words for another model, or a broken file: refused, and all stays as it was");
    free(gold), free(stranger), free(own), free(memory), free(e), free(file), free(other), free(model);
}

// ---- several cores, texts, broken files

#ifdef __linux__
struct crew { struct ears *e; int over; };
static void *help(void *p)
{
    struct crew *c = p;
    while (!__atomic_load_n(&c->over, __ATOMIC_ACQUIRE))
        if (!ears_help(c->e)) sched_yield();
    return NULL;
}

static void several_cores(void)                                // the same numbers to the last bit, whoever makes them
{
    int texts = 0;
    bool good = true;
    for (int k = 0; k < SHAPES; k++)
        for (int p = 1; p < PACKINGS; p += 12) {               // floats and i7 x i8
            size_t n;
            uint8_t *model = make_model(&shapes[k].s, packings[p].p, 3, &n);
            struct ears *alone = start(model, n, 40000), *shared = start(model, n, 40000);
            struct crew crew = { shared, 0 };
            pthread_t helper[EARS_HANDS - 1];
            for (int i = 0; i < EARS_HANDS - 1; i++) pthread_create(&helper[i], NULL, help, &crew);
            for (int i = 0; i < 6; i++) {
                const int samples = (int[]){ 20000, 1300, 40000, 100, 39000, 16000 }[i];
                static char a[4096], b[4096];
                ears_hear(alone, sound, samples);
                for (int pieces; (pieces = ears_pieces(alone));)
                    for (int j = 0; j < pieces; j++) ears_piece(alone, pieces - 1 - j);
                ears_hear(shared, sound, samples);
                float before = 0;
                while (ears_done(shared) < 1) {
                    if (!ears_help(shared)) sched_yield();
                    const float now = ears_done(shared);
                    good &= now >= before && now <= 1;
                    before = now;
                    ears_text(shared, b, sizeof b);            // may be asked at any time
                }
                ears_text(alone, a, sizeof a);
                ears_text(shared, b, sizeof b);
                good &= !strcmp(a, b) && alone->tokens == shared->tokens;
                good &= !memcmp(alone->x, shared->x, (size_t)(alone->frames * shapes[k].s.width) * 4);
                texts += *a != 0;
            }
            __atomic_store_n(&crew.over, 1, __ATOMIC_RELEASE);
            for (int i = 0; i < EARS_HANDS - 1; i++) pthread_join(helper[i], NULL);
            free(alone), free(shared), free(model);
        }
    check(good && texts > 20, "four cores write what one writes, phrase after phrase");
}
#endif

static bool whole_characters(const char *s)
{
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
        int more = *p < 0x80 ? 0 : *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc2 ? 1 : 9;
        for (p++; more; more--) if ((*p++ & 0xc0) != 0x80) return false;
    }
    return true;
}

static float *bands(struct ears *e, const int16_t *from, int samples)              // what the network gets to see of a sound
{
    ears_hear(e, from, samples);
    for (int k; (k = ears_pieces(e)) && e->step <= LEVEL;) for (int i = 0; i < k; i++) ears_piece(e, i);
    return e->tenth;
}

static void quiet(void)
{
    enum { MANY = 20000 };
    static int16_t near_[MANY], far_[MANY], beside[MANY], none[MANY];
    size_t n;
    uint8_t *model = make_model(&shapes[0].s, packings[1].p, 5, &n);
    struct ears *e = start(model, n, MANY);
    for (int i = 0; i < MANY; i++) {
        far_[i] = (int16_t)(sound[i] / 8192), near_[i] = (int16_t)(128 * far_[i]);
        beside[i] = (int16_t)(far_[i] + 1000);                 // a microphone whose zero is somewhere else
    }
    const int all = MANY / 160 * e->net.mels;
    float *first = calloc((size_t)all, sizeof *first);
    memcpy(first, bands(e, near_, MANY), (size_t)all * sizeof *first);
    double worst = 0, large = 0;
    const float *y = bands(e, far_, MANY);
    for (int i = 0; i < all; i++) worst = fmax(worst, fabs(y[i] - first[i])), large = fmax(large, fabs(y[i]));
    if (worst < 1e-4 && large > 1) printf("ok      the same phrase 42 dB quieter: the same bands (at most %.1e off)\n", worst);
    else printf("FAILED  the same phrase 42 dB quieter: the bands are up to %.1e off\n", worst), failed++;
    const float guard = e->guard;
    bands(e, beside, MANY);
    check(fabsf(e->guard / guard - 1) < 1e-3f, "how loud a phrase is: without the part that never moves");
    bands(e, sound, MANY);
    check(e->guard == e->net.guard && guard < e->guard, "a loud phrase is left as it is");
    y = bands(e, none, MANY);
    bool good = e->guard > 0;
    for (int i = 0; i < all; i++) good &= y[i] == 0;
    check(good, "nothing at all: bands of zeros");
    free(first), free(e), free(model);
}

static void texts(void)
{
    size_t n;
    uint8_t *model = make_model(&shapes[2].s, packings[1].p, 5, &n);
    struct ears *e = start(model, n, 40000);
    static char all[4096], part[4096];
    bool good = true;
    ears_hear(e, sound, 40000);
    good &= !ears_text(e, all, sizeof all) && !*all && ears_done(e) < 1;
    for (int k; (k = ears_pieces(e));) for (int i = 0; i < k; i++) ears_piece(e, i);
    const int length = ears_text(e, all, sizeof all);
    good &= length > 20 && length == (int)strlen(all) && whole_characters(all) && all[0] != ' ' && all[length - 1] != ' ';
    good &= ears_done(e) == 1 && !ears_pieces(e);
    for (int size = 0; size < length + 3; size++) {            // at most 5 bytes stay free: a character of 4, and the 0
        memset(part, 'x', sizeof part);
        const int got = ears_text(e, part, (size_t)size);
        good &= part[size] == 'x' && got <= most(size - 1, 0) && (got > size - 6 || got == length);
        good &= !size || (part[got] == 0 && !memcmp(part, all, (size_t)got) && whole_characters(part));
    }
    check(good, "texts in memory of any size: whole characters, and nothing behind the end");
    // The first token has 3 bytes, the second 6
    char *letter = (char *)model + find_entry(model, "letters", 0)->at;
    memcpy(letter, "\x1b\xc2\x9b", 3), memcpy(letter + 3, "a\0\x7f" "b\xc2\xa1", 6);
    const int n_ = file_text(&e->net, (const uint32_t[]){ 0, 1, 0, 1, 0 }, 5, all, sizeof all);
    check(!strcmp(all, "a  b\xc2\xa1  a  b\xc2\xa1") && n_ == (int)strlen(all), "orders for a terminal in the tokens of a model: spaces");
    ears_hear(e, sound, 0);
    good = !ears_pieces(e) && ears_done(e) == 1 && !ears_text(e, all, sizeof all);
    ears_hear(e, sound, 1279);
    check(good && !ears_pieces(e) && ears_done(e) == 1, "less than 80 ms is no phrase");
    ears_hear(e, sound, 1 << 30);                              // longer than what it has memory for: the beginning of it
    check(e->samples == 40000, "a phrase that is too long");
    free(e), free(model);
}

#ifdef __linux__
static bool runs(const uint8_t *model, size_t n)               // false: refused
{
    static const int16_t loud[2000] = { [100] = 32767, [101] = -32768, [500] = 1000, [900] = -32768 };
    struct ears *e = start(model, n, 2000);
    if (!e) return false;
    static char text[256];
    ears_hear(e, loud, 2000);
    for (int k, steps = 0; (k = ears_pieces(e)) && steps < 3000; steps++) for (int i = 0; i < k; i++) ears_piece(e, i);
    ears_text(e, text, sizeof text);
    if (ears_done(e) != 1 || !whole_characters(text)) printf("FAILED  a strange file: no end, or half a character\n"), failed++;
    free(e);
    return true;
}

static void broken_files(void)
{
    size_t n;
    const struct shape s = { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1,
                             .tokens = 9, .ways = 3, .memory = 16, .join = 16, .steps = 5, .most = 2 };
    uint8_t *right = make_model(&s, (struct packing){ I8, 4, 32, 0, 63 }, 1, &n), *file = aligned_alloc(64, n + 64);
    memcpy(file, right, n);
    bool good = runs(file, n);
    int refused = 0, tried = 0;
    for (size_t cut = 0; cut < n; cut += cut < 4096 ? 1 : 997, tried++) refused += !runs(file, cut);
    check(good && refused == tried, "a file that was cut anywhere");
    refused = tried = 0;
    for (size_t cut = 0; cut < n; cut += 64, tried++) {        // and that says itself how long it is
        const uint64_t bytes = cut;
        memcpy(file, right, n);
        memcpy(file + 16, &bytes, 8);
        if (cut >= 256) fix_checksum(file, cut);
        refused += !runs(file, cut);
    }
    check(refused == tried, "a shorter file with the right size and checksum");
    memcpy(file, right, n);
    refused = tried = 0;
    for (size_t at = 0; at < n; at += at < 4096 ? 1 : 61, tried++) {
        file[at] ^= 0x10;
        refused += !runs(file, n);
        file[at] ^= 0x10;
    }
    check(refused == tried, "any byte changed: the checksum");
    refused = tried = 0;
    static const uint8_t to[] = { 0, 1, 64, 127, 255 };
    for (size_t at = 0; at < 256 + 64 * 45; at++)              // the head and the table. What is not refused must work
        for (size_t i = getenv("FAST") ? at % sizeof to : 0; i < sizeof to; i += getenv("FAST") ? sizeof to : 1) {
            if (at / 4 == 3 || file[at] == to[i] || (at >= 128 && at < 256)) continue;
            const uint8_t was = file[at];
            file[at] = to[i];
            fix_checksum(file, n);
            const bool ran = runs(file, n);
            refused += !ran, tried++;
            const bool never = at < 32 || (at >= 96 && at < 120) || (at >= 124 && at < 128);
            if (ran && never) printf("FAILED  byte %zu = %d: accepted\n", at, to[i]), failed++;
            file[at] = was;
        }
    printf("ok      any byte of the head and the table changed, checksum right: %d of %d refused, the others worked\n", refused, tried);
    free(right), free(file);
    for (int k = 0; k < 6; k++) {                              // weights that are no numbers, or all the same
        file = make_model(&s, (struct packing){ k % 2 ? F16 : I8, k % 2 ? 8 : 4, k % 2 ? 1 : 32, 0, 63 }, 1, &n);
        const struct entry *first = (const struct entry *)(const void *)(file + 256) + 3;
        memset(file + first->at, (int[]){ 0xff, 0x7c, 0x80 }[k / 2], n - first->at);
        fix_checksum(file, n);
        good &= runs(file, n);
        free(file);
    }
    check(good, "weights that are no numbers");
}

// Files that are right in themselves, but with numbers that the engine cannot work with, and the last ones with which it can
static void odd_shapes(void)
{
    enum { MELS, CHANNELS, WIDTH, LAYERS, INNER, TAPS, LEFT, RIGHT, TOKENS, WAYS, BLOCKS_, MEMORY, JOIN, STEPS, MOST };      // struct shape
    static const struct { int number, value; bool good; } odd[] = {
        { MELS, 4, false }, { MELS, 12, false }, { MELS, 128, true }, { MELS, 136, false }, { CHANNELS, 8, false }, { CHANNELS, 24, false },
        { CHANNELS, 512, true }, { CHANNELS, 528, false }, { WIDTH, 96, false }, { WIDTH, 128, true }, { WIDTH, 1088, false },
        { LAYERS, 0, false }, { LAYERS, 99, true }, { LAYERS, 100, false }, { INNER, 8, false }, { INNER, 24, false },
        { INNER, 8192, true }, { INNER, 8208, false }, { TAPS, 0, false }, { TAPS, 2, false }, { TAPS, 63, true }, { TAPS, 65, false },
        { LEFT, -2, false }, { LEFT, 0, true }, { RIGHT, -2, false }, { RIGHT, 0, true }, { TOKENS, 0, false }, { TOKENS, 1, true },
        { TOKENS, 32768, true }, { TOKENS, 32769, false }, { WAYS, 0, false }, { WAYS, 1, false },
        { WAYS, 2, false }, { WAYS, 4, false }, { BLOCKS_, 0, true },
        { BLOCKS_, 4, true }, { BLOCKS_, 5, false }, { MEMORY, 0, false }, { MEMORY, 24, false }, { MEMORY, 2048, true },
        { MEMORY, 2064, false }, { JOIN, 0, false }, { JOIN, 24, false }, { JOIN, 2048, true }, { JOIN, 2064, false }, { STEPS, 0, true },
        { STEPS, 16, true }, { STEPS, 17, false }, { MOST, 0, false }, { MOST, 100, true }, { MOST, 101, false },
    };
    bool good = true;
    for (size_t i = 0; i < sizeof odd / sizeof *odd; i++) {
        struct shape s = { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1,
                           .tokens = 9, .ways = 3, .blocks = 1, .memory = 16, .join = 16, .steps = 5, .most = 2 };
        ((int *)&s)[odd[i].number] = odd[i].value;             // all of them are int
        size_t n;
        uint8_t *model = make_model(&s, (struct packing){ I8, 4, 32, 0, 63 }, 1, &n);
        const bool ran = runs(model, n);
        if (ran != odd[i].good) printf("FAILED  number %d = %d: %s\n", odd[i].number, odd[i].value, ran ? "accepted" : "refused");
        good &= ran == odd[i].good;
        free(model);
    }
    check(good, "models of any shape: only those that the engine can work with");
}

static void letters(void)                                      // the texts of the tokens must be whole characters
{
    static const struct { const char *text; int next; bool good; } cases[] = {                     // next: where the next token begins
        { "\x7f", 1, true }, { "\xc2\x80", 2, true }, { "\xdf\xbf", 2, true }, { "\xe0\xa0\x80", 3, true }, { "\xed\x9f\xbf", 3, true },
        { "\xef\xbf\xbf", 3, true }, { "\xf0\x90\x80\x80", 4, true }, { "\xf4\x8f\xbf\xbf", 4, true }, { "\x80", 1, false },
        { "\xbf", 1, false }, { "\xc1\xbf", 2, false }, { "\xc2x", 2, false }, { "\xc2\xc0", 2, false }, { "\xe0\x9f\xbf", 3, false },
        { "\xe1\x80x", 3, false }, { "\xed\xa0\x80", 3, false }, { "\xf0\x8f\xbf\xbf", 4, false }, { "\xf1\x80\x80x", 4, false },
        { "\xf4\x90\x80\x80", 4, false }, { "\xf5\x80\x80\x80", 4, false }, { "\xff", 1, false }, { "\xc2\x80", 1, false },
        { "\xe1\x80\x80", 2, false }, { "ab", -1, false }, { "ab", 1000, false },
    };
    bool good = true;
    for (size_t i = 0; i <= sizeof cases / sizeof *cases; i++) {
        const struct shape s = { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1,
                                 .tokens = 9, .ways = 1 };
        size_t n;
        uint8_t *model = make_model(&s, (struct packing){ I8, 4, 32, 0, 63 }, 1, &n);
        uint32_t *word = (uint32_t *)(void *)(model + find_entry(model, "words", 0)->at);
        char *letter = (char *)model + find_entry(model, "letters", 0)->at;
        const uint32_t length = find_entry(model, "letters", 0)->cols;
        const bool last = i == sizeof cases / sizeof *cases;   // then: half a character at the very end
        memset(letter, 'x', length);
        if (last) letter[length - 1] = '\xe1';
        else memcpy(letter, cases[i].text, strlen(cases[i].text));
        for (int k = 1; k <= 9; k++) word[k] = last ? length : (uint32_t)cases[i].next;
        fix_checksum(model, n);
        const bool ran = runs(model, n);
        if (ran != (!last && cases[i].good)) printf("FAILED  text %zu: %s\n", i, ran ? "accepted" : "refused"), good = false;
        free(model);
    }
    check(good, "texts of tokens: only whole characters");
}
#endif

int main(int count, char **argument)
{
#ifdef __linux__
    if (count > 1) return against_files(count, argument);
#else
    (void)count, (void)argument;
#endif
    make_sound(sound, 60000);
    for (int i = 0; i < 60000; i++) far[i] = (int16_t)(sound[i] / 100);
    products();
    halves();
    curves();
    texts();
    quiet();
    words();
#ifdef __linux__
    broken_files();
    odd_shapes();
    letters();
    several_cores();
#endif
    small_models();
    printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
