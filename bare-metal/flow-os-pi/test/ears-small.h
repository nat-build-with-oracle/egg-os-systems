// For the tests of the speech engine: small models made from random numbers in the format of tools/ears/FORMAT.md, and what they have to
// say. That is computed after FORMAT.md once more, slowly and in double precision, without any of the engine's code.
#ifndef EARS_SMALL_H
#define EARS_SMALL_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct entry { char name[24]; uint32_t format, flags, rows, cols; uint16_t pack, deep; uint32_t group; uint64_t at, size; };
struct shape { int mels, channels, width, layers, inner, taps, left, right, tokens, ways, blocks, memory, join, steps, most; };
struct packing { int format, pack, deep, group, most; };       // of all matrices. group 0: whole rows. most: the largest whole number

struct maker { uint8_t *to; size_t at; uint32_t entries, dice; struct packing how; };                  // to: NULL to count only

static size_t lines(size_t n) { return (n + 63) / 64 * 64; }

static double dice(struct maker *m)                            // -1..1, small ones more often
{
    double sum = 0;
    for (int i = 0; i < 3; i++) m->dice = m->dice * 1664525 + 1013904223, sum += (m->dice >> 8) / 8388608.0 - 1;
    return sum / 3;
}

// A new tensor. Returns where its block begins, or NULL if nothing is written
static uint8_t *add_entry(struct maker *m, const char *name, struct entry e, size_t size)
{
    uint8_t *block = m->to ? m->to + m->at : NULL;
    e.at = m->at, e.size = lines(size);
    snprintf(e.name, sizeof e.name, "%s", name);
    if (m->to) memcpy(m->to + 256 + 64 * m->entries, &e, sizeof e);
    m->entries++;
    m->at += e.size;
    return block;
}

static void *add_plain(struct maker *m, const char *name, int format, int rows, int cols, size_t each)                      // row after row
{
    const struct entry e = { .format = (uint32_t)format, .rows = (uint32_t)rows, .cols = (uint32_t)cols, .pack = 1, .deep = 1 };
    return add_entry(m, name, e, (size_t)rows * (size_t)cols * each);
}

static float *add_floats(struct maker *m, const char *name, int rows, int cols) { return add_plain(m, name, 0, rows, cols, 4); }

static void random_floats(struct maker *m, const char *name, int rows, int cols, double middle, double size)
{
    float *to = add_floats(m, name, rows, cols);
    for (int i = 0; to && i < rows * cols; i++) to[i] = (float)(middle + size * dice(m));
}

static void random_norm(struct maker *m, const char *name, int cols)
{                                                              // gains around 1, offsets around 0
    float *to = add_floats(m, name, 2, cols);
    for (int i = 0; to && i < 2 * cols; i++) to[i] = (float)((i < cols) + 0.3 * dice(m));
}

static uint16_t half_bits(float x)                             // the nearest smaller half precision number; tiny ones become 0
{
    uint32_t b;
    memcpy(&b, &x, 4);
    const int e = (int)(b >> 23 & 255) - 112;
    return (uint16_t)((b >> 16 & 0x8000) | (e < 1 ? 0 : (uint32_t)e << 10 | (b >> 13 & 1023)));
}

static void random_matrix(struct maker *m, const char *name, int rows, int cols, bool offsets, double size)
{
    const struct packing p = m->how;
    const bool whole = p.format == 3 || p.format == 4;
    const int group = !whole ? 0 : p.group && p.group < cols ? p.group : cols, groups = group ? (cols + group - 1) / group : 0;
    const size_t pack = (size_t)p.pack, high = ((size_t)rows + pack - 1) / pack * pack;
    const size_t deep = (size_t)p.deep, wide = ((size_t)cols + deep - 1) / deep * deep;
    const size_t before = offsets ? lines(4 * high) : 0, scales = lines(4 * high * (size_t)groups);
    const size_t values = high * wide * (size_t)(p.format == 0 ? 32 : p.format < 3 ? 16 : p.format == 3 ? 8 : 4) / 8;
    const struct entry e = { .format = (uint32_t)p.format, .flags = offsets, .rows = (uint32_t)rows, .cols = (uint32_t)cols,
                             .pack = (uint16_t)p.pack, .deep = (uint16_t)p.deep, .group = (uint32_t)group };
    uint8_t *block = add_entry(m, name, e, before + scales + values);
    if (!block) return;
    uint8_t *v = block + before + scales;
    float *offset = (float *)(void *)block, *scale = (float *)(void *)(block + before), *w = malloc((size_t)cols * sizeof *w);
    size /= sqrt(cols);
    for (size_t r = 0; r < (size_t)rows; r++) {
        float s = 0;
        if (offsets) offset[r] = (float)(0.2 * dice(m));
        for (int c = 0; c < cols; c++) w[c] = (float)(size * 3 * dice(m));
        for (size_t c = 0; c < (size_t)cols; c++) {
            const size_t at = r / pack * pack * wide + c / deep * pack * deep + r % pack * deep + c % deep;
            const uint16_t half = half_bits(w[c]);
            if (p.format == 0) memcpy(v + 4 * at, &w[c], 4);
            else if (p.format == 1) memcpy(v + 2 * at, &half, 2);
            else if (p.format == 2) memcpy(v + 2 * at, (const uint8_t *)&w[c] + 2, 2);
            else {
                if (c % (size_t)group == 0) {
                    float top = 0;
                    for (size_t i = c; i < c + (size_t)group && i < (size_t)cols; i++) top = fmaxf(top, fabsf(w[i]));
                    s = scale[r / pack * pack * (size_t)groups + c / (size_t)group * pack + r % pack] = top / (float)p.most;
                }
                const int q = (int)lrintf(w[c] / s);
                if (p.format == 3) v[at] = (uint8_t)(int8_t)q;
                else v[at / 32 * 16 + at % 16] |= (uint8_t)((q & 15) << (at % 32 / 16 * 4));
            }
        }
    }
    free(w);
}

static uint32_t checksum(uint32_t c, const uint8_t *p, size_t n)                   // CRC-32; c: of what comes before, or 0
{
    static uint32_t table[256];
    for (uint32_t i = 0; !table[255] && i < 256; i++) {
        table[i] = i;
        for (int bit = 0; bit < 8; bit++) table[i] = table[i] >> 1 ^ (table[i] & 1 ? 0xedb88320 : 0);
    }
    for (c = ~c; n; n--) c = c >> 8 ^ table[(c ^ *p++) & 255];
    return ~c;
}

static void fix_checksum(uint8_t *file, size_t n)              // after a change
{
    const uint32_t c = checksum(0, file + 16, n - 16);
    memcpy(file + 12, &c, 4);
}

static void make_tensors(struct maker *m, const struct shape *s)
{
    static const char *const words[] = { "\u0e01", "\u0e32\u0e23", " ", "", " ab", "\u0e44\u0e1b ", "\U0001f642", "x", " \u0e04\u0e23" };
    enum { WORDS = sizeof words / sizeof *words };
    const int d = s->width, c = s->channels;
    char name[24];
    m->entries = 0;
    uint8_t *about = add_plain(m, "about", 5, 1, 4, 1);
    if (about) memcpy(about, "test", 4);
    uint32_t *word = add_plain(m, "words", 6, 1, s->tokens + 1, 4), length = 0;
    for (int i = 0; i < s->tokens; i++) length += (uint32_t)strlen(words[i % WORDS]);
    uint8_t *letter = add_plain(m, "letters", 5, 1, (int)length + 1, 1);
    length = 0;
    for (int i = 0; m->to && i <= s->tokens; i++) {
        word[i] = length;
        const size_t n = i < s->tokens ? strlen(words[i % WORDS]) : 0;
        memcpy(letter + length, words[i % WORDS], n);
        length += (uint32_t)n;
    }
    float *window = add_floats(m, "window", 1, 512), *bands = add_floats(m, "bands", s->mels, 257);
    for (int i = 0; m->to && i < 400; i++) window[56 + i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / 399));
    for (int b = 0; m->to && b < s->mels; b++)
        for (int k = 0; k < 257; k++) bands[b * 257 + k] = (float)fmax(0, 0.03 * (1 - fabs(k * (s->mels + 0.5) / 256.0 - b - 0.75)));
    random_floats(m, "sub.0", 10, c, 0, 1);
    random_floats(m, "sub.1", 10, c, 0, 1);
    random_matrix(m, "sub.2", c, c, true, 1.5);
    random_floats(m, "sub.3", 10, c, 0, 1);
    random_matrix(m, "sub.4", c, c, true, 1.5);
    random_matrix(m, "sub.out", d, s->mels / 8 * c, true, 2);
    for (int i = 0; i < s->layers; i++) {
#define NAME(x) (snprintf(name, sizeof name, "%02d." x, i), name)
        random_norm(m, NAME("ff1.norm"), d);
        random_matrix(m, NAME("ff1.in"), s->inner, d, true, 1);
        random_matrix(m, NAME("ff1.out"), d, s->inner, true, 1);
        random_norm(m, NAME("att.norm"), d);
        random_matrix(m, NAME("att.q"), d, d, true, 0.5);
        random_matrix(m, NAME("att.k"), d, d, true, 0.5);
        random_matrix(m, NAME("att.v"), d, d, true, 1);
        random_matrix(m, NAME("att.pos"), d, d, false, 0.5);
        random_floats(m, NAME("att.uv"), 2, d, 0, 0.3);
        random_matrix(m, NAME("att.out"), d, d, true, 1);
        random_norm(m, NAME("conv.norm"), d);
        random_matrix(m, NAME("conv.in"), 2 * d, d, true, 1);
        random_floats(m, NAME("conv.deep"), s->taps + 1, d, 0, 1);
        random_matrix(m, NAME("conv.out"), d, d, true, 1);
        random_norm(m, NAME("ff2.norm"), d);
        random_matrix(m, NAME("ff2.in"), s->inner, d, true, 1);
        random_matrix(m, NAME("ff2.out"), d, s->inner, true, 1);
        random_norm(m, NAME("norm"), d);
    }
    for (int i = 0; s->ways & 1 && i < s->blocks; i++) {
#undef NAME
#define NAME(x) (snprintf(name, sizeof name, "ctc.%d." x, i), name)
        random_matrix(m, NAME("in"), 2 * d, d, true, 1);
        random_floats(m, NAME("deep"), s->taps + 1, d, 0, 1);
        random_matrix(m, NAME("out"), d, d, true, 1);
#undef NAME
    }
    if (s->ways & 1) random_matrix(m, "ctc.score", s->tokens + 1, d, true, 3);
    if (s->ways & 2) {
        random_matrix(m, "pred.embed", s->tokens + 1, s->memory, false, 3);
        random_matrix(m, "pred.x", 4 * s->memory, s->memory, true, 2);
        random_matrix(m, "pred.h", 4 * s->memory, s->memory, false, 2);
        random_matrix(m, "join.enc", s->join, d, true, 2);
        random_matrix(m, "join.pred", s->join, s->memory, false, 4);
        random_matrix(m, "join.score", s->tokens + 1 + s->steps, s->join, true, 2);
    }
}

// A model file; NULL if there is no memory. To be freed
static uint8_t *make_model(const struct shape *s, struct packing how, uint32_t dice_, size_t *size)
{
    struct maker m = { .how = how, .dice = dice_ };
    make_tensors(&m, s);
    const size_t begin = lines(256 + 64 * (size_t)m.entries), n = begin + m.at;
    uint8_t *file = aligned_alloc(64, n);
    *size = n;
    if (!file) return NULL;
    memset(file, 0, n);
    m.to = file, m.at = begin, m.dice = dice_;
    make_tensors(&m, s);
    const uint64_t bytes = n;
    const int head[] = { (int)m.entries, 256, 16000, 400, 160, 512, s->mels, 0, 0, 0, s->channels, s->width, s->width / 64, s->layers,
                         s->inner, s->taps, s->left, s->right, s->tokens, s->ways, s->blocks, s->memory, s->join, s->steps, s->most };
    const float number[3] = { 0.97f, 0x1p-24f, 1e-5f };
    memcpy(file, "ears\r\n\x1a\n\1\0\0\0", 12);
    memcpy(file + 16, &bytes, 8);
    memcpy(file + 24, head, sizeof head);
    memcpy(file + 52, number, sizeof number);
    memcpy(file + 128, "small", 5);
    fix_checksum(file, n);
    return file;
}

// ---- the same arithmetic again

static const struct entry *find_entry(const void *file, const char *name, int which)
{                                                              // the first, the second ... of this name
    uint32_t n;
    memcpy(&n, (const char *)file + 24, 4);
    const struct entry *e = (const struct entry *)(const void *)((const char *)file + 256);
    for (uint32_t i = 0; i < n; i++)
        if (!strcmp(e[i].name, name) && !which--) return e + i;
    return NULL;
}

// A file for ears_words that fits to this model: how likely each token is, and after each one every second token once more
static uint8_t *make_words(const uint8_t *model, int tokens, uint32_t dice_, size_t *size)
{
    struct maker m = { .dice = dice_ };
    const uint8_t *words = model + find_entry(model, "words", 0)->at, *letters = model + find_entry(model, "letters", 0)->at;
    uint32_t length;                                           // of all letters together: where a token after the last one would begin
    memcpy(&length, words + 4 * tokens, 4);
    const size_t singles = (size_t)tokens + 1, begin = 64 + 2048, p = begin + lines(4 * (singles + 1)), pair = p + 2 * lines(singles);
    uint32_t pairs = 0;
    for (int a = 0; a <= tokens; a++) for (int b = a % 2; b < tokens; b += 2) pairs++;
    const uint64_t n = pair + lines(2 * (size_t)pairs) + lines(pairs);
    const uint32_t made_for = checksum(checksum(0, words, 4 * singles), letters, length);
    uint8_t *file = aligned_alloc(64, n);
    memset(file, 0, n);
    memcpy(file, "word\r\n\x1a\n\1", 9);
    memcpy(file + 16, &n, 8);
    memcpy(file + 24, (const uint32_t[]){ (uint32_t)tokens, 2, made_for }, 12);
    memcpy(file + 36, (const float[]){ 0.8f, 1.5f }, 8);
    memcpy(file + 48, (const uint32_t[]){ (uint32_t)singles, pairs }, 8);
    for (int i = 0; i < 512; i++) memcpy(file + 64 + 4 * i, &(const float){ (float)(i % 256) * (i < 256 ? -0.03f : -0.01f) }, 4);
    for (size_t i = 0; i < 2 * lines(singles); i++) file[p + i] = (uint8_t)(127 * dice(&m) + 128);
    for (uint32_t i = 0; i < pairs; i++) file[pair + lines(2 * (size_t)pairs) + i] = (uint8_t)(127 * dice(&m) + 128);
    pairs = 0;
    for (int a = 0; a <= tokens; a++) {
        for (int b = a % 2; b < tokens; b += 2) memcpy(file + pair + 2 * (size_t)pairs++, &(const uint16_t){ (uint16_t)b }, 2);
        memcpy(file + begin + 4 * (a + 1), &pairs, 4);
    }
    fix_checksum(file, n);
    *size = n;
    return file;
}

struct plain { int rows, cols; double *w, *offset; };          // a tensor as numbers, row after row
static void *kept[4096];
static int keeps;
static void *keep(size_t n, size_t each) { return kept[keeps++] = calloc(n + 1, each); }               // until forget()
static void forget(void) { while (keeps) free(kept[--keeps]); }

static double half_value(uint16_t h)
{
    const int e = h >> 10 & 31, f = h & 1023;
    const double x = e == 31 ? (f ? NAN : INFINITY) : e ? ldexp(1024 + f, e - 25) : ldexp(f, -24);
    return h >> 15 ? -x : x;
}

static struct plain plain(const uint8_t *file, const char *a, const char *b, const char *c)
{                                                              // its name is a, b and c together
    char name[24];
    snprintf(name, sizeof name, "%s%s%s", a, b, c);
    const struct entry *e = find_entry(file, name, 0);
    if (!e) { printf("FAILED: the test has no tensor %s\n", name); exit(1); }
    const size_t pack = e->pack, deep = e->deep, R = (e->rows + pack - 1) / pack * pack, C = (e->cols + deep - 1) / deep * deep;
    const size_t G = e->group ? (e->cols + (size_t)e->group - 1) / e->group : 0;
    const uint8_t *offset = file + e->at, *scale = offset + (e->flags & 1 ? lines(4 * R) : 0), *value = scale + lines(4 * R * G);
    struct plain p = { (int)e->rows, (int)e->cols, keep((size_t)e->rows * e->cols, 8), keep(e->rows, 8) };
    for (size_t r = 0; r < e->rows; r++) {
        float f = 0;
        if (e->flags & 1) memcpy(&f, offset + 4 * r, 4), p.offset[r] = f;
        for (size_t c = 0; c < e->cols; c++) {
            const size_t at = r / pack * pack * C + c / deep * pack * deep + r % pack * deep + c % deep;
            double x = 0;
            uint16_t h;
            if (e->format == 0) memcpy(&f, value + 4 * at, 4), x = f;
            if (e->format == 1) memcpy(&h, value + 2 * at, 2), x = half_value(h);
            if (e->format == 2) f = 0, memcpy((uint8_t *)&f + 2, value + 2 * at, 2), x = f;
            if (e->format == 3) x = (int8_t)value[at];
            if (e->format == 4) x = ((value[at / 32 * 16 + at % 16] >> (at % 32 / 16 * 4) & 15) ^ 8) - 8;
            if (G) memcpy(&f, scale + 4 * (r / pack * pack * G + c / e->group * pack + r % pack), 4), x *= f;
            p.w[r * e->cols + c] = x;
        }
    }
    return p;
}

static void times(double *y, const struct plain *m, const double *x)
{                                                              // y = m * x + offset
    for (int r = 0; r < m->rows; r++) {
        double sum = m->offset[r];
        for (int c = 0; c < m->cols; c++) sum += m->w[(size_t)r * (size_t)m->cols + (size_t)c] * x[c];
        y[r] = sum;
    }
}

static void normal(double *y, const struct plain *gain, const double *x)
{
    const int d = gain->cols;
    double mean = 0, spread = 0;
    for (int i = 0; i < d; i++) mean += x[i] / d;
    for (int i = 0; i < d; i++) spread += (x[i] - mean) * (x[i] - mean) / d;
    for (int i = 0; i < d; i++) y[i] = (x[i] - mean) / sqrt(spread + (double)1e-5f) * gain->w[i] + gain->w[d + i];
}

static double bow(double x) { return 1 / (1 + exp(-x)); }      // sigmoid

static void write_down(struct maker *gold, const char *a, const char *b, const double *x, int rows, int cols)
{
    char name[24];
    snprintf(name, sizeof name, "%s%s", a, b);
    float *to = add_floats(gold, name, rows, cols);
    for (int i = 0; i < rows * cols; i++) to[i] = (float)x[i];
}

static double *numbers(int n) { return keep((size_t)n, sizeof(double)); }

static void convolve(const uint8_t *file, const char *a, const char *b, const struct plain *gain, double *x, int T, int d)
{                                                              // x += conv(norm(x))
    const struct plain in = plain(file, a, b, "in"), taps = plain(file, a, b, "deep"), out = plain(file, a, b, "out");
    double *ab = numbers(2 * d), *y = numbers(T * d), *z = numbers(d), *n = numbers(d);
    for (int t = 0; t < T; t++) {
        if (gain) normal(n, gain, x + t * d);
        else memcpy(n, x + t * d, (size_t)d * sizeof *n);
        times(ab, &in, n);
        for (int i = 0; i < d; i++) y[t * d + i] = ab[i] * bow(ab[d + i]);
    }
    for (int t = 0; t < T; t++) {
        for (int i = 0; i < d; i++) {
            double sum = taps.w[(taps.rows - 1) * d + i];
            for (int k = 0; k < taps.rows - 1; k++) {
                const int from = t + k - (taps.rows - 1) / 2;
                if (from >= 0 && from < T) sum += taps.w[k * d + i] * y[from * d + i];
            }
            z[i] = sum * bow(sum);
        }
        times(n, &out, z);
        for (int i = 0; i < d; i++) x[t * d + i] += n[i];
    }
}

static void feed_forward(const uint8_t *file, const char *a, const char *b, double *x, int T, int d)
{
    const struct plain gain = plain(file, a, b, "norm"), in = plain(file, a, b, "in"), out = plain(file, a, b, "out");
    double *n = numbers(d), *y = numbers(in.rows);
    for (int t = 0; t < T; t++) {
        normal(n, &gain, x + t * d);
        times(y, &in, n);
        for (int i = 0; i < in.rows; i++) y[i] *= bow(y[i]);
        times(n, &out, y);
        for (int i = 0; i < d; i++) x[t * d + i] += n[i];
    }
}

static void attention(const uint8_t *file, const char *a, double *x, int T, int d, int left, int right)
{
    const struct plain gain = plain(file, a, "att.", "norm"), mq = plain(file, a, "att.", "q"), mk = plain(file, a, "att.", "k"),
                       mv = plain(file, a, "att.", "v"), pos = plain(file, a, "att.", "pos"), uv = plain(file, a, "att.", "uv"),
                       out = plain(file, a, "att.", "out");
    double *n = numbers(d), *q = numbers(T * d), *k = numbers(T * d), *v = numbers(T * d), *p = numbers(2 * T * d), *score = numbers(T),
           *z = numbers(T * d);
    for (int t = 0; t < T; t++) {
        normal(n, &gain, x + t * d);
        times(q + t * d, &mq, n), times(k + t * d, &mk, n), times(v + t * d, &mv, n);
    }
    for (int r = -(T - 1); r < T; r++) {
        for (int i = 0; i < d / 2; i++) {
            const double angle = r * pow(10000, -2.0 * i / d);
            n[2 * i] = sin(angle), n[2 * i + 1] = cos(angle);
        }
        times(p + (r + T - 1) * d, &pos, n);
    }
    for (int h = 0; h < d; h += 64)
        for (int i = 0; i < T; i++) {
            double top = -INFINITY, sum = 0;
            for (int j = 0; j < T; j++) {
                score[j] = -INFINITY;
                if ((left >= 0 && j < i - left) || (right >= 0 && j > i + right)) continue;
                score[j] = 0;
                for (int c = h; c < h + 64; c++) {
                    const double ask = q[i * d + c];
                    score[j] += (ask + uv.w[c]) * k[j * d + c] + (ask + uv.w[d + c]) * p[(i - j + T - 1) * d + c];
                }
                top = fmax(top, score[j]);
            }
            for (int j = 0; j < T; j++) sum += exp(score[j] - top);
            for (int j = 0; j < T; j++)
                for (int c = h; c < h + 64; c++) z[i * d + c] += exp(score[j] - top) / sum * v[j * d + c];
        }
    for (int t = 0; t < T; t++) {
        times(n, &out, z + t * d);
        for (int i = 0; i < d; i++) x[t * d + i] += n[i];
    }
}

// A picture [time][band][channel] becomes half as high and wide. first: it has one channel, and becomes one with all of them
static double *shrink(const uint8_t *file, const char *deep_, const char *point_, const double *in, int times_, int bands, int channels,
                      bool first)
{
    const struct plain taps = plain(file, "", "", deep_), point = plain(file, "", "", point_ ? point_ : deep_);
    const int T = (times_ + 1) / 2, B = (bands + 1) / 2, c = channels;
    double *out = numbers(T * B * c), *sum = numbers(c);
    for (int t = 0; t < T; t++)
        for (int b = 0; b < B; b++) {
            for (int ch = 0; ch < c; ch++) {
                sum[ch] = taps.w[9 * c + ch];
                for (int i = 0; i < 3; i++)
                    for (int j = 0; j < 3; j++) {
                        const int at = 2 * t + i - 1, band_ = 2 * b + j - 1;
                        if (at < 0 || at >= times_ || band_ < 0 || band_ >= bands) continue;
                        const int place = at * bands + band_;
                        sum[ch] += taps.w[(3 * i + j) * c + ch] * in[first ? place : place * c + ch];
                    }
            }
            double *to = out + (t * B + b) * c;
            if (point_) times(to, &point, sum);
            else memcpy(to, sum, (size_t)c * sizeof *to);
            for (int ch = 0; ch < c; ch++) to[ch] = fmax(to[ch], 0);
        }
    return out;
}

static int largest(const double *x, int n)
{
    int at = 0;
    for (int i = 1; i < n; i++) at = x[i] > x[at] ? i : at;
    return at;
}

static void write_text(struct maker *gold, const uint8_t *file, const uint32_t *token, int n)
{
    const uint32_t *word = (const uint32_t *)(const void *)(file + find_entry(file, "words", 0)->at);
    const char *letter = (const char *)file + find_entry(file, "letters", 0)->at;
    char *text = keep((size_t)n * 40 + 1, 1);
    size_t length = 0, from = 0;
    for (int i = 0; i < n; i++) {
        const uint32_t begin = word[token[i]], end = word[token[i] + 1];
        memcpy(text + length, letter + begin, end - begin);
        length += end - begin;
    }
    while (length && text[length - 1] == ' ') length--;
    while (from < length && text[from] == ' ') from++;
    memcpy(add_plain(gold, "tokens", 6, 1, n, 4), token, 4 * (size_t)n);
    memcpy(add_plain(gold, "text", 5, 1, (int)(length - from), 1), text + from, length - from);
}

// What a model has to say to a sound, as a file of golden values. To be freed
__attribute__((unused)) static uint8_t *hear_slowly(const uint8_t *file, const struct shape *s, const int16_t *sound, int samples)
{
    const int d = s->width, c = s->channels;
    const int tens = samples / 160, halves = (tens + 1) / 2, quarters = (halves + 1) / 2, T = (quarters + 1) / 2;
    const size_t room = 64 * 200 + 2 * (size_t)samples + 4096 * 40
                      + 4 * (size_t)(tens * s->mels * (2 + c) + T * d * (8 + 5 * s->layers) + T * 4 * (s->tokens + 50 + s->most * 4));
    struct maker gold = { .to = calloc(room, 1), .at = 64 * 200 };
    memcpy(add_plain(&gold, "pcm", 7, 1, samples, 2), sound, 2 * (size_t)samples);

    float number[3];
    memcpy(number, file + 52, sizeof number);
    const struct plain window = plain(file, "", "", "window"), bands = plain(file, "", "", "bands");
    double *mel = numbers(tens * s->mels), circle[512][2], middle = 0, loud = 0;
    for (int i = 0; i < samples; i++) middle += sound[i] / 32768.0 / samples;
    for (int i = 0; i < samples; i++) loud += pow(sound[i] / 32768.0 - middle, 2) / samples;
    const double louder = fmin(1e9, fmax(1, pow(10, -4.6) / fmax(loud, 1e-30)));         // a phrase below -46 dB is made so loud: its power
    for (int i = 0; i < 512; i++) circle[i][0] = cos(2 * M_PI * i / 512), circle[i][1] = sin(2 * M_PI * i / 512);
    for (int t = 0; t < tens; t++) {
        double y[512] = { 0 }, power[257];
        for (int i = 0; i < 512; i++) {
            const int at = 160 * t - 256 + i;
            if (at >= 0 && at < samples) y[i] = (sound[at] - (at ? (double)number[0] * sound[at - 1] : 0)) / 32768 * window.w[i];
        }
        for (int k = 0; k <= 256; k++) {
            double re = 0, im = 0;
            for (int i = 0; i < 512; i++) re += y[i] * circle[k * i % 512][0], im += y[i] * circle[k * i % 512][1];
            power[k] = re * re + im * im;
        }
        for (int b = 0; b < s->mels; b++) {
            double sum = (double)number[1];
            for (int k = 0; k <= 256; k++) sum += bands.w[b * 257 + k] * power[k] * louder;
            mel[t * s->mels + b] = log(sum / louder);          // the engine leaves the sound as it is; the mean of a band goes away anyway
        }
    }
    write_down(&gold, "", "log", mel, tens, s->mels);
    for (int b = 0; b < s->mels; b++) {
        double mean = 0, spread = 0;
        for (int i = b; i < tens * s->mels; i += s->mels) mean += mel[i] / tens;
        for (int i = b; i < tens * s->mels; i += s->mels) spread += (mel[i] - mean) * (mel[i] - mean) / (tens - 1);
        for (int i = b; i < tens * s->mels; i += s->mels) mel[i] = (mel[i] - mean) / (sqrt(spread) + (double)number[2]);
    }
    write_down(&gold, "", "mel", mel, tens, s->mels);
    double *one = shrink(file, "sub.0", NULL, mel, tens, s->mels, c, true), *x = numbers(T * d);
    double *two = shrink(file, "sub.1", "sub.2", one, halves, s->mels / 2, c, false);
    double *three = shrink(file, "sub.3", "sub.4", two, quarters, s->mels / 4, c, false);
    write_down(&gold, "", "sub.2", two, quarters, s->mels / 4 * c);
    write_down(&gold, "", "sub.4", three, T, s->mels / 8 * c);
    const struct plain sub_out = plain(file, "", "", "sub.out");
    for (int t = 0; t < T; t++) times(x + t * d, &sub_out, three + t * s->mels / 8 * c);
    write_down(&gold, "", "sub", x, T, d);
    for (int i = 0; i < s->layers; i++) {
        const char number_[] = { (char)('0' + i / 10), (char)('0' + i % 10), 0 }, at[] = { number_[0], number_[1], '.', 0 };
        const struct plain gain = plain(file, at, "", "norm"), conv = plain(file, at, "conv.", "norm");
        feed_forward(file, at, "ff1.", x, T, d);
        write_down(&gold, at, "ff1", x, T, d);
        attention(file, at, x, T, d, s->left, s->right);
        write_down(&gold, at, "att", x, T, d);
        convolve(file, at, "conv.", &conv, x, T, d);
        write_down(&gold, at, "conv", x, T, d);
        feed_forward(file, at, "ff2.", x, T, d);
        write_down(&gold, at, "ff2", x, T, d);
        for (int t = 0; t < T; t++) normal(x + t * d, &gain, x + t * d);
        write_down(&gold, number_, "", x, T, d);
    }
    const int blank = s->tokens;
    uint32_t *token = keep((size_t)(T * (s->most + 2)), 4);
    if (s->ways & 1) {
        double *y = numbers(T * d), *score = numbers(T * (blank + 1));
        memcpy(y, x, (size_t)(T * d) * sizeof *y);
        for (int i = 0; i < s->blocks; i++) {
            const char number_[] = { (char)('0' + i), 0 }, at[] = { number_[0], '.', 0 };
            convolve(file, "ctc.", at, NULL, y, T, d);
            write_down(&gold, "ctc.", number_, y, T, d);
        }
        const struct plain m = plain(file, "", "", "ctc.score");
        for (int t = 0; t < T; t++) times(score + t * (blank + 1), &m, y + t * d);
        write_down(&gold, "", "scores", score, T, blank + 1);
        uint32_t *best_ = add_plain(&gold, "best", 6, 1, T, 4);
        int n = 0;
        for (int t = 0; t < T; t++) {
            best_[t] = (uint32_t)largest(score + t * (blank + 1), blank + 1);
            if (best_[t] != (uint32_t)blank && (!t || best_[t] != best_[t - 1])) token[n++] = best_[t];
        }
        write_text(&gold, file, token, n);
    }
    if (s->ways & 2) {
        const struct plain embed = plain(file, "pred.", "", "embed"), pred_x = plain(file, "pred.", "", "x"),
                           pred_h = plain(file, "pred.", "", "h"), enc = plain(file, "join.", "", "enc"),
                           pred = plain(file, "join.", "", "pred"), join = plain(file, "join.", "", "score");
        const int m = s->memory;
        double *e = numbers(s->join), *a = numbers(s->join), *score = numbers(join.rows);
        double *g = numbers(8 * m), *h = numbers(2 * m), *new = numbers(2 * m);
        uint32_t *trace = keep((size_t)(T * (s->most + 1)) * 3, 4);
        int last = blank, n = 0, k = 0, here = 0;
        bool fresh = true;
        for (int t = 0; t < T; k++) {
            if (fresh) {
                times(g, &pred_x, embed.w + (size_t)last * (size_t)m);
                times(g + 4 * m, &pred_h, h);
                for (int i = 0; i < 4 * m; i++) g[i] += g[4 * m + i];
                for (int i = 0; i < m; i++) {
                    new[m + i] = bow(g[m + i]) * h[m + i] + bow(g[i]) * tanh(g[2 * m + i]);
                    new[i] = bow(g[3 * m + i]) * tanh(new[m + i]);
                }
                times(a, &pred, new);
            }
            times(e, &enc, x + t * d);
            for (int i = 0; i < s->join; i++) e[i] = fmax(e[i] + a[i], 0);
            times(score, &join, e);
            if (k < 4) write_down(&gold, "join.", (const char[]){ (char)('0' + k), 0 }, score, 1, join.rows);
            const int best_ = largest(score, blank + 1);
            int step = s->steps ? largest(score + blank + 1, s->steps) : best_ == blank;
            trace[3 * k] = (uint32_t)t, trace[3 * k + 1] = (uint32_t)best_, trace[3 * k + 2] = (uint32_t)step;
            fresh = best_ != blank;
            if (!fresh) { t += step > 1 ? step : 1, here = 0; continue; }
            token[n++] = (uint32_t)(last = best_);
            memcpy(h, new, 2 * (size_t)m * sizeof *h);
            if (++here >= s->most && !step) step = 1;
            if (step) t += step, here = 0;
        }
        memcpy(add_plain(&gold, "trace", 6, k, 3, 4), trace, 12 * (size_t)k);
        write_text(&gold, file, token, n);
    }
    if (gold.at > room || gold.entries > 190) { printf("FAILED: the test itself has too little room\n"); exit(1); }
    memcpy(gold.to + 24, &gold.entries, 4);
    forget();
    return gold.to;
}

#endif
