// The model file: tools/ears/FORMAT.md says how it is built. It may come from a broken card or from a stranger, so every number is checked
// before anything uses it. What the weights are does not matter: any of them can only give a wrong text.
#include "ears-in.h"
#include <string.h>
#ifdef __ARM_FEATURE_CRC32
#include <arm_acle.h>
#endif

enum { HEAD_BYTES = 256, ENTRY = 64, OFFSET = 1 };

struct entry {
    char name[24];
    uint32_t format, flags, rows, cols;
    uint16_t pack, deep;
    uint32_t group;
    uint64_t at, size;
};

struct reader {
    const uint8_t *file, *next;                                // next: entry of the table
    uint64_t size, at;                                         // at: where the next block has to begin
    uint32_t left;                                             // entries
    bool good;
};

static uint32_t u32(const uint8_t *p) { uint32_t x; __builtin_memcpy(&x, p, 4); return x; }
static uint64_t u64(const uint8_t *p) { uint64_t x; __builtin_memcpy(&x, p, 8); return x; }
static float f32(const uint8_t *p) { float x; __builtin_memcpy(&x, p, 4); return x; }
static uint64_t line(uint64_t n) { return (n + LINE - 1) & ~(uint64_t)(LINE - 1); }

bool file_whole(const void *file, size_t n)                    // the CRC-32 of zlib over everything from byte 16 on
{
    const uint8_t *p = file, *end = p + n;
    if (n < HEAD_BYTES) return false;
    const uint32_t wanted = u32(p + 12);
    uint32_t c = ~0u;
    p += 16;
#ifdef __ARM_FEATURE_CRC32
    for (; end - p >= 8; p += 8) c = __crc32d(c, u64(p));
    for (; p < end; p++) c = __crc32b(c, *p);
#else
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t x = i;
        for (int bit = 0; bit < 8; bit++) x = x >> 1 ^ (x & 1 ? 0xedb88320 : 0);
        table[i] = x;
    }
    for (; p < end; p++) c = c >> 8 ^ table[(c ^ *p) & 255];
#endif
    return ~c == wanted;
}

static bool named(const char *name, int layer, const char *is) // "is", or for a layer "07." and "is"; and nothing after it
{
    char want[24] = { 0 };
    int n = 0;
    if (layer >= 0) want[n++] = (char)('0' + layer / 10), want[n++] = (char)('0' + layer % 10), want[n++] = '.';
    while (*is && n < 23) want[n++] = *is++;
    return !memcmp(name, want, sizeof want);
}

// The next tensor of the file, which must be this one. cols 0: any number of them. Returns its values
static const uint8_t *take(struct reader *r, int layer, const char *name, int rows, int cols, int format, bool offset, struct matrix *m)
{
    struct entry e;
    static const uint8_t nothing[1];
    if (!r->good || !r->left) return r->good = false, nothing;
    memcpy(&e, r->next, sizeof e);
    r->next += ENTRY;
    r->left--;
    r->good = false;
    if (!named(e.name, layer, name) || e.rows != (uint32_t)rows || (cols ? e.cols != (uint32_t)cols : e.cols < 1)) return nothing;
    if (e.flags != (offset ? OFFSET : 0) || e.pack < 1 || e.deep < 1 || e.pack > 64 || e.deep > 64) return nothing;
    if (m ? e.format > I4 : e.format != (uint32_t)format || e.pack != 1 || e.deep != 1) return nothing;
    if ((e.format == I8 || e.format == I4) ? e.group < 1 || (e.group < e.cols && e.group % e.deep) : e.group != 0) return nothing;
    if (e.format == I4 && e.deep != 32) return nothing;

    // rows and columns fit into 17 bits, but those of the texts may have 32: no product runs over 64 bits
    static const uint8_t bits[] = { [F32] = 32, [F16] = 16, [BF16] = 16, [I8] = 8, [I4] = 4, [BYTES] = 8, [U32] = 32 };
    const uint64_t high = up(e.rows, e.pack), wide = up(e.cols, e.deep), groups = e.group ? (e.cols + (uint64_t)e.group - 1) / e.group : 0;
    const uint64_t offsets = offset ? line(4 * high) : 0, scales = line(4 * high * groups);
    const uint64_t size = offsets + scales + line(high * wide * bits[e.format] / 8);
    if (e.at != r->at || e.size != size || size > r->size - r->at) return nothing;
    r->at += size;
    r->good = true;
    const uint8_t *block = r->file + e.at, *values = block + offsets + scales;
    if (m)
        *m = (struct matrix){ .values = values, .rows = rows, .cols = cols, .wide = (int)wide, .format = (int)e.format, .pack = e.pack,
                              .deep = e.deep, .group = (int)(e.group < e.cols ? e.group : e.cols),
                              .scale = groups ? (const float *)(const void *)(block + offsets) : NULL,
                              .offset = offset ? (const float *)(const void *)block : NULL };
    return values;
}

static const float *numbers(struct reader *r, int layer, const char *name, int rows, int cols)
{
    return (const float *)(const void *)take(r, layer, name, rows, cols, F32, false, NULL);
}

static void take_ff(struct reader *r, int layer, const char *const name[3], const struct network *n, struct ff *f)
{
    f->norm = numbers(r, layer, name[0], 2, n->width);
    take(r, layer, name[1], n->inner, n->width, 0, true, &f->in);
    take(r, layer, name[2], n->width, n->inner, 0, true, &f->out);
}

static void take_conv(struct reader *r, int layer, const char *const name[3], const struct network *n, struct conv *c)
{
    take(r, layer, name[0], 2 * n->width, n->width, 0, true, &c->in);
    c->deep = numbers(r, layer, name[1], n->taps + 1, n->width);
    take(r, layer, name[2], n->width, n->width, 0, true, &c->out);
}

static bool utf8(const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n;) {
        uint32_t c = p[i], more = c < 0x80 ? 0 : c < 0xc2 ? 9 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c < 0xf5 ? 3 : 9;
        if (more == 9 || more >= n - i) return false;
        for (uint32_t k = 1; k <= more; k++)
            if ((p[i + k] & 0xc0) != 0x80) return false;
        // too long a form, half a pair, too large
        if ((c == 0xe0 && p[i + 1] < 0xa0) || (c == 0xed && p[i + 1] > 0x9f)) return false;
        if ((c == 0xf0 && p[i + 1] < 0x90) || (c == 0xf4 && p[i + 1] > 0x8f)) return false;
        i += more + 1;
    }
    return true;
}

bool file_read(const void *file, size_t size, struct network *n, struct layer *layer)
{
    static const uint8_t magic[8] = { 'e', 'a', 'r', 's', '\r', '\n', 0x1a, '\n' };
    const uint8_t *h = file;
    if ((uintptr_t)file % LINE || size < HEAD_BYTES || size % LINE || memcmp(h, magic, 8)) return false;
    if (u32(h + 8) != 1 || u64(h + 16) != size || u32(h + 28) != HEAD_BYTES) return false;

    // Numbers above 2^31 become negative ones, which are out of every range. -1 for "left" and "right" is right: all
    int number[24];
    for (int i = 0; i < 24; i++) number[i] = (int32_t)u32(h + 32 + 4 * i);
    memset(n, 0, sizeof *n);
    n->hop = number[2], n->fft = number[3], n->mels = number[4];
    n->emphasis = f32(h + 52), n->guard = f32(h + 56), n->spread = f32(h + 60);
    n->channels = number[8], n->width = number[9], n->heads = number[10], n->layers = number[11], n->inner = number[12];
    n->taps = number[13], n->tokens = number[16], n->ways = number[17], n->blocks = number[18];
    n->left = least(number[14], 1 << 20), n->right = least(number[15], 1 << 20);                    // further than any phrase is long
    n->memory = number[19], n->join = number[20], n->steps = number[21], n->most = number[22];
    const int second = n->ways & TRANSDUCER ? 1 : 0;
    const struct { int is, low, high, step; } range[] = {
        { number[0], EARS_RATE, EARS_RATE, 1 }, { n->hop, 80, 512, 1 }, { n->fft, 512, 512, 1 }, { n->mels, 8, 128, 8 },
        { n->channels, 16, 512, 16 }, { n->width, HEAD, 1024, HEAD }, { n->heads, n->width / HEAD, n->width / HEAD, 1 },
        { n->layers, 1, 99, 1 }, { n->inner, 16, 8192, 16 }, { n->taps, 1, 63, 1 }, { n->taps & 1, 1, 1, 1 },
        { n->left, -1, 1 << 20, 1 }, { n->right, -1, 1 << 20, 1 }, { n->tokens, 1, 32768, 1 }, { n->ways, 1, 3, 1 },
        { n->blocks, 0, n->ways & CTC ? BLOCKS : 0, 1 }, { n->memory, 16 * second, 2048 * second, 16 },
        { n->join, 16 * second, 2048 * second, 16 }, { n->steps, 0, 16 * second, 1 }, { n->most, second, 100 * second, 1 },
        { number[23], 0, 0, 1 },
    };
    for (size_t i = 0; i < sizeof range / sizeof *range; i++)
        if (range[i].is < range[i].low || range[i].is > range[i].high || range[i].is % range[i].step) return false;

    const uint32_t entries = u32(h + 24);
    if (entries > (size - HEAD_BYTES) / ENTRY) return false;
    struct reader r = { .file = h, .next = h + HEAD_BYTES, .size = size, .left = entries, .good = true };
    r.at = line(HEAD_BYTES + (uint64_t)entries * ENTRY);
    if (r.at > size) return false;
    const int d = n->width, c = n->channels;
    take(&r, -1, "about", 1, 0, BYTES, false, NULL);
    n->words = (const uint32_t *)(const void *)take(&r, -1, "words", 1, n->tokens + 1, U32, false, NULL);
    const uint32_t letters = r.good && r.left ? u32(r.next + 36) : 0;
    n->letters = take(&r, -1, "letters", 1, 0, BYTES, false, NULL);
    n->window = numbers(&r, -1, "window", 1, n->fft);
    n->bands = numbers(&r, -1, "bands", n->mels, n->fft / 2 + 1);
    n->sub0 = numbers(&r, -1, "sub.0", 10, c);
    n->sub1 = numbers(&r, -1, "sub.1", 10, c);
    take(&r, -1, "sub.2", c, c, 0, true, &n->sub2);
    n->sub3 = numbers(&r, -1, "sub.3", 10, c);
    take(&r, -1, "sub.4", c, c, 0, true, &n->sub4);
    take(&r, -1, "sub.out", d, n->mels / 8 * c, 0, true, &n->sub_out);
    for (int i = 0; i < n->layers && r.good; i++) {
        struct layer one, *l = layer ? layer + i : &one;
        memset(l, 0, sizeof *l);
        take_ff(&r, i, (const char *const[]){ "ff1.norm", "ff1.in", "ff1.out" }, n, &l->ff1);
        l->att.norm = numbers(&r, i, "att.norm", 2, d);
        take(&r, i, "att.q", d, d, 0, true, &l->att.q);
        take(&r, i, "att.k", d, d, 0, true, &l->att.k);
        take(&r, i, "att.v", d, d, 0, true, &l->att.v);
        take(&r, i, "att.pos", d, d, 0, false, &l->att.pos);
        l->att.uv = numbers(&r, i, "att.uv", 2, d);
        take(&r, i, "att.out", d, d, 0, true, &l->att.out);
        l->conv.norm = numbers(&r, i, "conv.norm", 2, d);
        take_conv(&r, i, (const char *const[]){ "conv.in", "conv.deep", "conv.out" }, n, &l->conv);
        take_ff(&r, i, (const char *const[]){ "ff2.norm", "ff2.in", "ff2.out" }, n, &l->ff2);
        l->norm = numbers(&r, i, "norm", 2, d);
    }
    if (n->ways & CTC) {
        static const char *const name[BLOCKS][3] = { { "ctc.0.in", "ctc.0.deep", "ctc.0.out" }, { "ctc.1.in", "ctc.1.deep", "ctc.1.out" },
                                                     { "ctc.2.in", "ctc.2.deep", "ctc.2.out" }, { "ctc.3.in", "ctc.3.deep", "ctc.3.out" } };
        for (int i = 0; i < n->blocks; i++) take_conv(&r, -1, name[i], n, &n->ctc[i]);
        take(&r, -1, "ctc.score", n->tokens + 1, d, 0, true, &n->score);
    }
    if (second) {
        take(&r, -1, "pred.embed", n->tokens + 1, n->memory, 0, false, &n->embed);
        take(&r, -1, "pred.x", 4 * n->memory, n->memory, 0, true, &n->pred_x);
        take(&r, -1, "pred.h", 4 * n->memory, n->memory, 0, false, &n->pred_h);
        take(&r, -1, "join.enc", n->join, d, 0, true, &n->join_enc);
        take(&r, -1, "join.pred", n->join, n->memory, 0, false, &n->join_pred);
        take(&r, -1, "join.score", n->tokens + 1 + n->steps, n->join, 0, true, &n->join_score);
    }
    if (!r.good || r.left || r.at != size) return false;

    // The text of the tokens: one after the other in "letters", and none begins in the middle of a character
    if (n->words[0] || n->words[n->tokens] > letters || !utf8(n->letters, letters)) return false;
    for (int i = 0; i <= n->tokens; i++) {
        const uint32_t at = n->words[i];
        if ((i && at < n->words[i - 1]) || at > letters || (at < letters && (n->letters[at] & 0xc0) == 0x80)) return false;
    }
    return true;
}

// The words of the tokens without spaces at both ends, as far as they fit. The model may come from a stranger, and somebody may read this
// in a terminal: a character that is an order for it (below 32, 127 to 159) becomes a space
int file_text(const struct network *net, const uint32_t *token, int n, char *to, size_t size)
{
    size_t have = 0;
    bool full = !size;
    for (int i = 0; i < n && !full; i++) {
        const uint32_t end = net->words[token[i] + 1];
        for (uint32_t at = net->words[token[i]]; at < end && !full;) {
            const uint8_t *c = net->letters + at;
            const uint32_t bytes = *c < 0x80 ? 1 : *c < 0xe0 ? 2 : *c < 0xf0 ? 3 : 4;
            const bool space = *c <= ' ' || *c == 0x7f || (*c == 0xc2 && c[1] < 0xa0);
            at += bytes;
            if (have + (space ? 1 : bytes) >= size) {
                full = true;
            } else if (space) {
                if (have) to[have++] = ' ';
            } else {
                memcpy(to + have, c, bytes);
                have += bytes;
            }
        }
    }
    while (have && to[have - 1] == ' ') have--;
    if (size) to[have] = 0;
    return (int)have;
}
