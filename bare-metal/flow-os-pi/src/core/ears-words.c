// The search for the best text with a model of the language: see ears-words.h. The model is a tree of n-grams: under each token those that
// were seen after it, under these the next ones, up to four tokens. Every number of the file is checked before it is used.
#include "ears-words.h"
#include <math.h>
#include <string.h>
#ifdef __ARM_FEATURE_CRC32
#include <arm_acle.h>
#endif

enum { LINE = 64, HEAD = 64, TABLES = 2 * 256 * 4, ORDERS = 4 };
#define NEVER (-1e30f)

struct order {                                                 // the n-grams of one length, sorted; those of the same history lie together
    const uint16_t *token;                                     // the last token of each; NULL for single tokens
    const uint32_t *begin;                                     // where the longer ones begin that go on from it; one more at the end
    const uint8_t *p, *back;                                   // numbers of the values: of the n-gram; for what was not seen after it
    uint32_t count;
};

struct text {                                                  // a text that is followed or was: its end, and where the rest is
    int32_t parent, length;
    int32_t at[ORDERS - 1];                                    // its last 1, 2 and 3 tokens as n-grams of the model; -1: not in there
    uint32_t token;
    float said;                                                // what the language says to it, with the bonus for each token
};

struct beam {
    int32_t text;                                              // below 0: a new one, not yet in the list; -1 - text is what it goes on from
    uint32_t token;                                            // its last one
    float gap, end;                                            // log p of all ways to it that end with nothing, or with its last token
    float said, all;
};

struct words {
    struct order order[ORDERS];
    const float *value, *back;                                 // 256 of them each
    int orders, tokens, frames, width, texts, beams, heard;
    uint32_t made_for;                                         // checksum of the tokens
    float weight, bonus;
    struct text *text;
    struct beam *beam, *next;
};

static uint32_t u32(const uint8_t *p) { uint32_t x; memcpy(&x, p, 4); return x; }
static uint64_t line(uint64_t n) { return (n + LINE - 1) & ~(uint64_t)(LINE - 1); }

static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)    // the one of zlib, four bits at a time, or 64 if the processor can do that
{
    static const uint32_t table[16] = { 0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c };
    c = ~c;
#ifdef __ARM_FEATURE_CRC32
    for (uint64_t x; n >= 8; p += 8, n -= 8) memcpy(&x, p, 8), c = __crc32d(c, x);                    // whoever loads the file waits meanwhile
#endif
    for (; n; n--) {
        c ^= *p++;
        c = c >> 4 ^ table[c & 15];
        c = c >> 4 ^ table[c & 15];
    }
    return ~c;
}

static bool read(struct words *w, const uint8_t *f, size_t n, bool whole)      // whole: the checksum as well
{
    static const uint8_t magic[8] = { 'w', 'o', 'r', 'd', '\r', '\n', 0x1a, '\n' };
    if ((uintptr_t)f % LINE || n < HEAD + TABLES || n % LINE || memcmp(f, magic, 8) || u32(f + 8) != 1) return false;
    if (u32(f + 16) != (uint32_t)n || u32(f + 20) != (uint32_t)((uint64_t)n >> 32)) return false;
    if (whole && u32(f + 12) != crc(0, f + 16, n - 16)) return false;
    const uint32_t tokens = u32(f + 24), orders = u32(f + 28);
    if (tokens < 1 || tokens > 65534 || orders < 2 || orders > ORDERS) return false;
    memcpy(&w->weight, f + 36, 4);
    memcpy(&w->bonus, f + 40, 4);
    if (!(w->weight >= 0 && w->weight <= 10 && w->bonus >= -100 && w->bonus <= 100)) return false;
    w->tokens = (int)tokens, w->orders = (int)orders, w->made_for = u32(f + 32);
    w->value = (const float *)(const void *)(f + HEAD);
    w->back = w->value + 256;
    for (int i = 0; i < 512; i++)
        if (!(w->value[i] >= -100 && w->value[i] <= 100)) return false;

    uint64_t at = HEAD + TABLES;                               // no sum below comes near to 2^64: counts have 32 bits
    for (uint32_t k = 0; k < ORDERS; k++) {
        struct order *o = w->order + k;
        const bool last = k + 1 == orders;
        *o = (struct order){ .count = u32(f + 48 + 4 * k) };
        if (k >= orders) {
            if (o->count) return false;
            continue;
        }
        if (k ? o->count > 0x7ffffff0 : o->count != tokens + 1) return false;
        const uint64_t token = k ? line(2 * (uint64_t)o->count) : 0, one = line(o->count);
        const uint64_t begin = last ? 0 : line(4 * ((uint64_t)o->count + 1));
        if (token + begin + one + (last ? 0 : one) > n - at) return false;
        if (k) o->token = (const uint16_t *)(const void *)(f + at);
        if (!last) o->begin = (const uint32_t *)(const void *)(f + at + token);
        o->p = f + at + token + begin;
        if (!last) o->back = o->p + one;
        at += token + begin + one + (last ? 0 : one);
    }
    if (at != n) return false;
    for (uint32_t k = 0; k + 1 < orders; k++) {                // a branch never leads out of the next order
        const struct order *o = w->order + k;
        uint32_t before = 0;
        if (o->begin[0]) return false;
        for (uint32_t i = 1; i <= o->count; i++) {
            if (o->begin[i] < before) return false;
            before = o->begin[i];
        }
        if (before != o[1].count) return false;
    }
    return true;
}

static size_t beams(int width) { return (size_t)width * (WORDS_GUESSES + 1); }                     // that can come out of one frame

size_t words_size(const void *file, size_t n, int frames, int width)
{
    struct words w;
    if (frames < 1 || frames > 1000000 || width < 1 || width > 64 || !read(&w, file, n, true)) return 0;
    const size_t texts = (size_t)frames * (size_t)width + 1;
    return (size_t)(line(sizeof w) + line(texts * sizeof(struct text)) + 2 * line(beams(width) * sizeof(struct beam)));
}

struct words *words_start(void *memory, const void *file, size_t n, int frames, int width)
{
    struct words *w = memory;
    if (!read(w, file, n, false)) return NULL;
    uint8_t *at = (uint8_t *)memory + line(sizeof *w);
    w->frames = frames, w->width = width;
    w->text = (struct text *)(void *)at, at += line(((size_t)frames * (size_t)width + 1) * sizeof(struct text));
    w->beam = (struct beam *)(void *)at, at += line(beams(width) * sizeof(struct beam));
    w->next = (struct beam *)(void *)at;
    words_hear(w);
    return w;
}

bool words_fit(const struct words *w, int tokens, const uint32_t *starts, const uint8_t *letters)
{
    if (tokens != w->tokens) return false;
    const uint32_t c = crc(0, (const uint8_t *)(const void *)starts, ((size_t)tokens + 1) * 4);
    return crc(c, letters, starts[tokens]) == w->made_for;
}

void words_hear(struct words *w)
{
    w->text[0] = (struct text){ .parent = -1, .at = { w->tokens, -1, -1 } };   // the number after the last token: the beginning of a text
    w->beam[0] = (struct beam){ .text = 0, .token = UINT32_MAX, .gap = 0, .end = NEVER };
    w->texts = w->beams = 1;
    w->heard = 0;
}

static float add(float a, float b)                             // ln(e^a + e^b)
{
    const float high = a > b ? a : b, low = a > b ? b : a;
    return low < high - 16 ? high : high + log1pf(expf(low - high));
}

// The n-gram of "order" tokens that goes on from a history with this token; -1: there is none
static int32_t find(const struct words *w, int order, int32_t history, uint32_t token)
{
    if (history < 0) return -1;
    if (order == 1) return (int32_t)token;
    const struct order *o = w->order + order - 1;
    uint32_t low = o[-1].begin[history], high = o[-1].begin[history + 1];
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        if (o->token[middle] == token) return (int32_t)middle;
        if (o->token[middle] < token) low = middle + 1; else high = middle;
    }
    return -1;
}

static float says(const struct words *w, const struct text *t, uint32_t token)         // the longest n-gram that is known decides
{
    float back = 0;
    for (int order = w->orders; order > 1; order--) {
        const int32_t history = t->at[order - 2], i = find(w, order, history, token);
        if (i >= 0) return back + w->value[w->order[order - 1].p[i]];
        if (history >= 0) back += w->back[w->order[order - 2].back[history]];
    }
    return back + w->value[w->order[0].p[token]];
}

int words_guess(const float *score, int tokens, struct guess to[WORDS_GUESSES], float *nothing)
{
    float top = score[0], sum = 0;
    for (int i = 1; i <= tokens; i++) top = score[i] > top ? score[i] : top;
    for (int i = 0; i <= tokens; i++)
        if (score[i] > top - 20) sum += expf(score[i] - top);
    const float all = top + logf(sum);
    int n = 0;
    for (int i = 0; i < tokens; i++) {                         // a token below 1 in 3000 has never changed a text
        if (!(score[i] > all - 8) || (n == WORDS_GUESSES && !(score[i] > to[n - 1].p))) continue;
        int k = n < WORDS_GUESSES ? n++ : n - 1;
        for (; k && to[k - 1].p < score[i]; k--) to[k] = to[k - 1];
        to[k] = (struct guess){ (uint32_t)i, score[i] };
    }
    for (int k = 0; k < n; k++) to[k].p -= all;
    *nothing = score[tokens] - all;
    return n;
}

void words_frame(struct words *w, const struct guess *best, int n, float nothing)
{
    struct beam *const now = w->beam, *const next = w->next;
    int count = w->beams;
    if (w->heard == w->frames) return;
    w->heard++;
    n = n > WORDS_GUESSES ? WORDS_GUESSES : n;

    // the same text: nothing new was said, or its last token goes on
    for (int i = 0; i < w->beams; i++) {
        next[i] = now[i];
        next[i].gap = add(now[i].gap, now[i].end) + nothing;
        next[i].end = NEVER;
        for (int k = 0; k < n; k++)
            if (best[k].token == now[i].token) next[i].end = now[i].end + best[k].p;
    }
    // one token more. The same token again needs a gap before it
    for (int i = 0; i < w->beams; i++)
        for (int k = 0; k < n; k++) {
            const uint32_t token = best[k].token;
            if (token >= (uint32_t)w->tokens) continue;
            const float p = best[k].p + (token == now[i].token ? now[i].gap : add(now[i].gap, now[i].end));
            if (!(p > NEVER / 2)) continue;
            int same = 0;                                      // this text may be there already, from an earlier frame
            while (same < w->beams && (w->text[now[same].text].parent != now[i].text || now[same].token != token)) same++;
            if (same < w->beams) next[same].end = add(next[same].end, p);
            else next[count++] = (struct beam){ .text = -1 - now[i].text, .token = token, .gap = NEVER, .end = p, .said = now[i].said };
        }

    // the language, then the best ones
    for (int i = 0; i < count; i++) {
        if (next[i].text < 0) next[i].said += w->bonus + w->weight * says(w, w->text + (-1 - next[i].text), next[i].token);
        next[i].all = add(next[i].gap, next[i].end) + next[i].said;
    }
    int kept = 0;
    for (; kept < w->width && kept < count; kept++) {
        int top = kept;
        for (int i = kept + 1; i < count; i++) top = next[i].all > next[top].all ? i : top;
        const struct beam b = next[top];
        next[top] = next[kept];
        next[kept] = b;
        if (b.text >= 0) continue;
        const struct text *from = w->text + (-1 - b.text);
        struct text *t = w->text + w->texts;
        *t = (struct text){ .parent = -1 - b.text, .length = from->length + 1, .token = b.token, .said = b.said };
        for (int k = 0; k < ORDERS - 1; k++) t->at[k] = k + 1 < w->orders ? find(w, k + 1, k ? from->at[k - 1] : 0, b.token) : -1;
        next[kept].text = w->texts++;
    }
    w->beams = kept;
    w->beam = next, w->next = now;
}

int words_tokens(const struct words *w, uint32_t *to, int most)
{
    int top = 0;
    for (int i = 1; i < w->beams; i++) top = w->beam[i].all > w->beam[top].all ? i : top;
    const struct text *t = w->text + w->beam[top].text;
    const int n = t->length < most ? t->length : most;
    for (; t->parent >= 0; t = w->text + t->parent)
        if (t->length <= most) to[t->length - 1] = t->token;
    return n;
}
