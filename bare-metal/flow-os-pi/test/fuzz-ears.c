// A model file from anybody and any sound. The checksum would stop almost every change, so the changes are made to a small model that is
// right, and then the checksum is made right too. Nothing may be read or written outside, no sum may run over, and there must be an end.
#include "../src/core/ears-in.h"
#include "ears-small.h"

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)
enum { MODELS = 5, ROOM = 1 << 20, SAMPLES = 2600 };

static const struct shape shapes[MODELS] = {
    { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1, .tokens = 9, .ways = 1,
      .blocks = 1 },
    { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 1, .left = 2, .right = 0, .tokens = 9, .ways = 2,
      .memory = 16, .join = 16, .most = 3 },
    { .mels = 8, .channels = 16, .width = 64, .layers = 2, .inner = 32, .taps = 9, .left = -1, .right = 1, .tokens = 7, .ways = 3,
      .blocks = 2, .memory = 16, .join = 32, .steps = 5, .most = 1 },
    { .mels = 16, .channels = 32, .width = 128, .layers = 1, .inner = 16, .taps = 5, .left = 0, .right = 0, .tokens = 40, .ways = 3,
      .memory = 32, .join = 16, .steps = 2, .most = 9 },
    { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1, .tokens = 9, .ways = 3,
      .memory = 16, .join = 16, .steps = 5, .most = 10 },
};
static const struct packing packings[MODELS] = {
    { I8, 4, 32, 0, 63 }, { I8, 4, 32, 0, 127 }, { F16, 8, 1, 0, 0 }, { I4, 8, 32, 32, 7 }, { F32, 8, 1, 0, 0 }
};

struct change { uint16_t at; uint8_t how, value; };            // four bytes of the input

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static uint8_t *right[MODELS], *file, *memory;
    static size_t bytes[MODELS];
    static int16_t sound[SAMPLES];
    static char text[300];
    if (!file) {
        file = aligned_alloc(64, ROOM);
        memory = aligned_alloc(64, 16 * ROOM);
        for (int i = 0; i < MODELS; i++) right[i] = make_model(&shapes[i], packings[i], 1 + (uint32_t)i, &bytes[i]);
    }
    if (size < 4) return 0;
    const int which = data[0] % MODELS, samples = (data[1] | data[2] << 8) % SAMPLES;
    const bool quick = data[3] & 1;
    size_t n = bytes[which];
    MUST(n < ROOM);
    memcpy(file, right[which], n);
    uint32_t entries;
    memcpy(&entries, file + 24, 4);
    const struct entry *table = (const struct entry *)(const void *)(right[which] + 256);
    memset(sound, 0, sizeof sound);
    for (data += 4, size -= 4; size >= sizeof(struct change); data += sizeof(struct change), size -= sizeof(struct change)) {
        static const uint32_t odd[] = { 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff, 0x10000, 0xffff, 0x7f800000, 0xff800000, 0x7fc00000,
                                        0x7f7fffff, 0x3f800000, 64, 16, 1 << 20 };
        struct change c;
        memcpy(&c, data, sizeof c);
        const struct entry *e = table + c.at % entries;
        const uint64_t cut = c.at * 64u < n ? c.at * 64u : n;
        switch (c.how % 8) {
        case 0: file[c.at % 256] = c.value; break;             // the head
        case 1: file[256 + c.at % (entries * 64)] = c.value; break;                                     // the table
        case 2: file[(e->at + c.at * 97u % e->size)] = c.value; break;                                  // a byte of a tensor
        case 3: memcpy(file + (c.at * 4u) % (256 + entries * 64), &odd[c.value % 16], 4); break;
        case 4: memcpy(file + e->at + c.at * 388u % e->size, &odd[c.value % 16], 4); break;            // a number of a tensor
        case 5: memset(file + e->at, c.value, e->size); break;
        case 6: if (c.value == 7) n = cut, memcpy(file + 16, &cut, 8); break;
        default: for (int i = 0; i < 50; i++) sound[(c.at + i) % SAMPLES] = (int16_t)(c.value * 257 * (i % 2 ? 1 : -1));
        }
    }
    if (n >= 256) fix_checksum(file, n);
    const size_t need = ears_size(file, n, SAMPLES);
    if (!need) return 0;
    MUST(need <= 16 * ROOM);
    // The end of the memory at the end of a block, so that a step over it is seen
    uint8_t *at = memory + 16 * ROOM - need;
    memset(at, 0xff, need);
    struct ears *e = ears_start(at, file, n, SAMPLES);
    MUST(e);
    ears_quick(e, quick);
    ears_hear(e, sound, samples);
    int steps = 0;
    for (int k; (k = ears_pieces(e)); steps++) {
        MUST(k > 0 && k < 1000 && steps < 40000);
        for (int i = 0; i < k; i++) ears_piece(e, i);
        MUST(ears_done(e) >= 0 && ears_done(e) < 1);
    }
    MUST(ears_done(e) == 1);
    for (int i = 0; i < e->tokens; i++) MUST(e->token[i] < (uint32_t)e->net.tokens);
    const int length = ears_text(e, text, sizeof text);
    MUST(length >= 0 && length < (int)sizeof text && !text[length]);
    return 0;
}
