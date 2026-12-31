// The search with a model of the language (src/core/ears-words.c) against the plainest way that there is: write down every text that is
// possible, add up all ways to it, ask a list of n-grams, take the best one. With few tokens and short phrases that can be done.
// Then broken files, and scores that are no numbers.
#include "../src/core/ears-words.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
static uint32_t seed = 1;
static uint32_t any(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
static float between(float a, float b) { return a + (b - a) * (float)any(1000001) / 1000000; }

static void say(bool good, const char *what)
{
    printf("%s %s\n", good ? "ok" : "FAILED", what);
    failed += !good;
}

// ---- a small model: a list of n-grams, sorted, and the file made from it

struct gram { uint32_t token[4]; uint8_t p, back; };           // the last token of the n-gram stands at [n - 1]
struct model { int tokens, orders, count[4]; struct gram gram[4][400]; float value[2][256], weight, bonus; };

static int position(const struct model *m, int n, const uint32_t *token)       // among those of n tokens; -1: not there
{
    for (int i = 0; i < m->count[n - 1]; i++)
        if (!memcmp(m->gram[n - 1][i].token, token, (size_t)n * 4)) return i;
    return -1;
}

static void model_make(struct model *m, int tokens, int orders)
{
    m->tokens = tokens, m->orders = orders;
    m->weight = between(0.1f, 1), m->bonus = between(-1, 3);
    for (int i = 0; i < 256; i++) m->value[0][i] = between(-9, 0), m->value[1][i] = between(-3, 0);
    memset(m->count, 0, sizeof m->count);
    for (int t = 0; t <= tokens; t++) m->gram[0][m->count[0]++] = (struct gram){ { (uint32_t)t }, (uint8_t)any(256), (uint8_t)any(256) };
    for (int n = 1; n < orders; n++)
        for (int h = 0; h < m->count[n - 1]; h++)
            for (int t = 0; t < tokens; t++) {
                if (any(3) == 0 || m->count[n] == 400) continue;
                struct gram g = m->gram[n - 1][h];
                g.token[n] = (uint32_t)t, g.p = (uint8_t)any(256), g.back = (uint8_t)any(256);
                m->gram[n][m->count[n]++] = g;
            }
}

static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    c = ~c;
    for (; n; n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
    }
    return ~c;
}

static size_t to_line(size_t n) { return (n + 63) & ~(size_t)63; }

static size_t file_make(const struct model *m, uint8_t *f, uint32_t made_for)
{
    memset(f, 0, 64);
    memcpy(f, "word\r\n\x1a\n\1", 9);
    const uint32_t head[] = { (uint32_t)m->tokens, (uint32_t)m->orders, made_for };
    memcpy(f + 24, head, 12);
    memcpy(f + 36, &m->weight, 4);
    memcpy(f + 40, &m->bonus, 4);
    memcpy(f + 48, m->count, 16);
    memcpy(f + 64, m->value, sizeof m->value);
    size_t at = 64 + sizeof m->value;
    for (int n = 0; n < m->orders; n++) {
        const int count = m->count[n];
        const size_t end = at + to_line((size_t)count * 2) + to_line((size_t)count * 4 + 4) + 2 * to_line((size_t)count);
        memset(f + at, 0, end - at);
        if (n) {
            for (int i = 0; i < count; i++) { const uint16_t t = (uint16_t)m->gram[n][i].token[n]; memcpy(f + at + 2 * i, &t, 2); }
            at += to_line((size_t)count * 2);
        }
        if (n + 1 < m->orders) {
            uint32_t begin = 0;
            for (int i = 0; i <= count; i++) {
                memcpy(f + at + 4 * i, &begin, 4);
                for (int k = 0; i < count && k < m->count[n + 1]; k++)
                    begin += !memcmp(m->gram[n + 1][k].token, m->gram[n][i].token, (size_t)(n + 1) * 4);
            }
            at += to_line((size_t)count * 4 + 4);
        }
        for (int i = 0; i < count; i++) f[at + (size_t)i] = m->gram[n][i].p;
        at += to_line((size_t)count);
        if (n + 1 < m->orders) {
            for (int i = 0; i < count; i++) f[at + (size_t)i] = m->gram[n][i].back;
            at += to_line((size_t)count);
        }
    }
    const uint64_t size = at;
    memcpy(f + 16, &size, 8);
    const uint32_t sum = crc(0, f + 16, at - 16);
    memcpy(f + 12, &sum, 4);
    return at;
}

// ---- the plain way

static double language(const struct model *m, const uint32_t *text, int n)     // of its last token; text[-1] is the beginning
{
    uint32_t all[8] = { (uint32_t)m->tokens };
    memcpy(all + 1, text, (size_t)n * 4);
    double back = 0;
    for (int order = m->orders; order; order--) {
        if (order > n + 1) continue;
        const int i = position(m, order, all + 1 + n - order);
        if (i >= 0) return back + (double)m->value[0][m->gram[order - 1][i].p];
        const int h = position(m, order - 1, all + 1 + n - order);
        if (h >= 0) back += (double)m->value[1][m->gram[order - 2][h].back];
    }
    return NAN;
}

static double ways(double p[][8], int frames, int nothing, const uint32_t *text, int n)            // the sum of all ways to say this text
{
    double at[16] = { 1 };                                     // nothing, first token, nothing, second token, ... nothing
    for (int t = 0; t < frames; t++) {
        double new[16] = { 0 };
        for (int s = 0; s <= 2 * n; s++) {
            const int token = s & 1 ? (int)text[s / 2] : nothing;
            double from = t || !s ? at[s] : 0;
            if (t || s == 1) from += s ? at[s - 1] : 0;
            if (t && (s & 1) && s > 1 && text[s / 2] != text[s / 2 - 1]) from += at[s - 2];
            new[s] = from * p[t][token];
        }
        memcpy(at, new, sizeof at);
        if (!t) for (int s = 2; s < 16; s++) at[s] = 0;
    }
    return at[2 * n] + (n ? at[2 * n - 1] : 0);
}

static void against_the_plain_way(void)
{
    static struct model m;
    static _Alignas(64) uint8_t file[1 << 16], memory[1 << 20];
    int same = 0, all = 0;
    for (int turn = 0; turn < 3000; turn++) {
        const int tokens = 1 + (int)any(3), frames = 1 + (int)any(tokens == 3 ? 3 : 5);           // at most 63 texts: all fit into the beam
        model_make(&m, tokens, 2 + (int)any(3));
        const size_t n = file_make(&m, file, 0), size = words_size(file, n, frames, 64);
        if (!size || size > sizeof memory) { say(false, "a good file is taken"); return; }
        struct words *w = words_start(memory, file, n, frames, 64);
        double p[8][8];
        words_hear(w);
        for (int t = 0; t < frames; t++) {
            float score[8], nothing;
            double sum = 0;
            for (int i = 0; i <= tokens; i++) score[i] = between(-3, 3), sum += exp((double)score[i]);
            for (int i = 0; i <= tokens; i++) p[t][i] = exp((double)score[i]) / sum;
            struct guess best[WORDS_GUESSES];
            const int guesses = words_guess(score, tokens, best, &nothing);
            words_frame(w, best, guesses, nothing);
        }
        uint32_t text[8] = { 0 }, best[8] = { 0 }, got[8];
        double top = -INFINITY;
        int best_n = 0;
        for (int length = 0; length <= frames; length++) {     // count through all texts of this length
            memset(text, 0, sizeof text);
            for (;;) {
                double score = log(ways(p, frames, tokens, text, length));
                for (int i = 1; i <= length; i++) score += (double)m.bonus + (double)m.weight * language(&m, text, i);
                if (score > top + 1e-4) top = score, best_n = length, memcpy(best, text, sizeof best);
                int i = 0;
                while (i < length && ++text[i] == (uint32_t)tokens) text[i++] = 0;
                if (i == length) break;
            }
        }
        const int got_n = words_tokens(w, got, 8);
        same += got_n == best_n && !memcmp(got, best, (size_t)got_n * 4);
        all++;
    }
    char what[100];
    snprintf(what, sizeof what, "the best text is the best of all texts: %d of %d small phrases", same, all);
    say(same == all, what);
}

// ---- the best tokens of a frame

static void guesses(void)
{
    static float score[2049];
    bool good = true;
    for (int turn = 0; turn < 200; turn++) {
        double sum = 0;
        for (int i = 0; i < 2049; i++) score[i] = between(-20, 0) + (any(100) ? 0 : between(0, 25)), sum += exp((double)score[i]);
        struct guess best[WORDS_GUESSES];
        float nothing;
        const int n = words_guess(score, 2048, best, &nothing);
        good &= fabs((double)nothing - ((double)score[2048] - log(sum))) < 1e-4;
        int better = 0;
        for (int i = 0; i < 2048; i++) better += (double)score[i] - log(sum) > -8;
        good &= n == (better < WORDS_GUESSES ? better : WORDS_GUESSES);
        for (int k = 0; k < n; k++) {
            int above = 0;
            for (int i = 0; i < 2048; i++) above += score[i] > score[best[k].token];
            good &= above == k && fabs((double)best[k].p - ((double)score[best[k].token] - log(sum))) < 1e-4;
        }
    }
    say(good, "the best tokens of a frame, and their probabilities");
}

// ---- whatever comes

static void listen(struct words *w, int tokens, int frames)    // nonsense
{
    uint32_t to[300];
    words_hear(w);
    for (int t = 0; t < frames; t++) {
        struct guess best[WORDS_GUESSES];
        const int n = (int)any(WORDS_GUESSES + 1);
        static const float odd[] = { NAN, INFINITY, -INFINITY, 0, -1e30f, 1e30f };
        for (int k = 0; k < n; k++) {
            best[k].token = any(4) ? any((uint32_t)tokens) : any(0xffffffff);
            best[k].p = any(8) ? between(-8, 0) : odd[any(6)];
        }
        words_frame(w, best, n, any(8) ? between(-8, 0) : odd[any(6)]);
    }
    const int n = words_tokens(w, to, 300);
    for (int i = 0; i < n; i++)
        if (to[i] >= (uint32_t)tokens) say(false, "only tokens that there are"), exit(1);
}

static void broken(void)
{
    static struct model m;
    static uint8_t file[1 << 16];
    model_make(&m, 5, 4);
    const size_t n = file_make(&m, file, 0);
    uint8_t *copy = aligned_alloc(64, n);                      // exactly as long as the file: the sanitizer sees every step beyond it
    int taken = 0, tried = 0;
    for (size_t cut = 0; cut < n; cut += 64) {
        uint8_t *part = aligned_alloc(64, cut ? cut : 64);
        memcpy(part, file, cut);
        taken += words_size(part, cut, 50, 8) != 0;
        if (cut >= 64) {                                       // and with a head that says it is right
            const uint64_t size = cut;
            memcpy(part + 16, &size, 8);
            const uint32_t sum = crc(0, part + 16, cut - 16);
            memcpy(part + 12, &sum, 4);
            taken += words_size(part, cut, 50, 8) != 0;
        }
        free(part);
    }
    say(!taken, "a file that is cut is refused");
    for (size_t i = 0; i < n; i++, tried++) {
        memcpy(copy, file, n);
        copy[i] ^= (uint8_t)(1 << any(8));
        taken += words_size(copy, n, 50, 8) != 0;
    }
    say(!taken, "one wrong bit anywhere, and the file is refused");
    int used = 0;
    for (int turn = 0; turn < 60000; turn++) {                 // with the right checksum: either refused, or it can be used
        memcpy(copy, file, n);
        const size_t head = any(3) ? 64 : n;
        for (int k = 1 + (int)any(3); k; k--) copy[12 + any((uint32_t)head - 12)] = (uint8_t)(any(3) ? any(256) : any(2) ? 0 : 255);
        const uint32_t sum = crc(0, copy + 16, n - 16);
        memcpy(copy + 12, &sum, 4);
        const size_t size = words_size(copy, n, 50, 8);
        if (!size) continue;
        void *memory = aligned_alloc(64, size);
        struct words *w = words_start(memory, copy, n, 50, 8);
        if (!w) say(false, "what words_size takes, words_start takes too"), exit(1);
        listen(w, 5, 60);                                      // more frames than there is room for
        free(memory);
        used++;
    }
    char what[100];
    snprintf(what, sizeof what, "wrong files with a right checksum do no harm (%d refused, %d used)", 60000 - used, used);
    say(used > 1000 && used < 59000, what);
    free(copy);
}

static size_t again(const struct model *m, uint8_t *file) { return words_size(file, file_make(m, file, 0), 50, 8); }

static void numbers(void)                                      // values that would make every text equally good
{
    static struct model m;
    static _Alignas(64) uint8_t file[1 << 16];
    model_make(&m, 5, 4);
    bool good = again(&m, file) != 0;
    const float bonus = m.bonus, weight = m.weight, value = m.value[1][7];
    m.bonus = NAN, good &= !again(&m, file), m.bonus = bonus;
    m.weight = -1, good &= !again(&m, file), m.weight = weight;
    m.value[1][7] = INFINITY, good &= !again(&m, file), m.value[1][7] = value;
    m.value[0][255] = NAN, good &= !again(&m, file);
    say(good, "values that are no numbers are refused");
}

static void for_hours(void)                                    // a phrase that never ends
{
    static struct model m;
    static _Alignas(64) uint8_t file[1 << 16];
    model_make(&m, 5, 4);
    m.bonus = 3;                                               // so that the texts become long
    const size_t n = file_make(&m, file, 0), size = words_size(file, n, 20, 8);
    void *memory = aligned_alloc(64, size);
    struct words *w = words_start(memory, file, n, 20, 8);
    uint32_t text[2][100];
    int length[2] = { 0 };
    for (int t = 0; t < 5000; t++) {
        const struct guess best[] = { { (uint32_t)t % 5, -0.5f }, { (uint32_t)(t + 2) % 5, -1 } };
        words_frame(w, best, 2, -5);
        if (t == 19 || t == 4999) length[t > 19] = words_tokens(w, text[t > 19], 100);
    }
    const int few = words_tokens(w, text[1], 7);
    say(length[0] == 20 && length[1] == 20 && !memcmp(text[0], text[1], 80), "a phrase that never ends keeps the text of its beginning");
    say(few == 7 && !memcmp(text[0], text[1], 28), "a text that is longer than the room for it is cut");
    free(memory);
}

static void fits(void)
{
    static struct model m;
    static _Alignas(64) uint8_t file[1 << 16], memory[1 << 16];
    const uint32_t starts[] = { 0, 1, 3, 6 };
    const uint8_t letters[] = "abbccc";
    model_make(&m, 3, 3);
    size_t n = file_make(&m, file, crc(crc(0, (const uint8_t *)starts, 16), letters, 6));
    if (words_size(file, n, 10, 8) > sizeof memory) { say(false, "room"); return; }
    const struct words *w = words_start(memory, file, n, 10, 8);
    const uint8_t others[] = "abbccd";
    const bool own = words_fit(w, 3, starts, letters), other = words_fit(w, 3, starts, others) || words_fit(w, 2, starts, letters);
    say(own && !other, "it knows the tokens that it was made for");
}

static int seeds(const char *folder)                           // for test/fuzz-ears-words.c: a few numbers for the search, then a small file
{
    static struct model m;
    static uint8_t all[4 + 60 + (1 << 16)];
    for (int i = 0; i < 24; i++) {
        model_make(&m, 1 + i % 4, 2 + i % 3);
        for (int k = 0; k < 64; k++) all[k] = (uint8_t)any(256);
        const size_t n = 64 + file_make(&m, all + 64, 0);
        char path[300];
        snprintf(path, sizeof path, "%s/%d", folder, i);
        FILE *f = fopen(path, "wb");
        if (!f || fwrite(all, 1, n, f) != n || fclose(f)) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) return seeds(argv[1]);
    against_the_plain_way();
    guesses();
    broken();
    numbers();
    for_hours();
    fits();
    return failed != 0;
}
