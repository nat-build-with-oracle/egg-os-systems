// A language file from anybody, and scores that mean nothing: src/core/ears-words.c may refuse the file, or it has to work with it. The
// checksum would stop almost every change, so it is made right here, and the size too. Seeds: "ears-words DIRECTORY", of test/ears-words.c.
#include "../src/core/ears-words.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static uint32_t crc(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    for (; n; n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
    }
    return ~c;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 64) return 0;
    const int width = 1 + data[0] % 64, frames = 1 + data[1] % 40, room = 1 + data[2] % 50;
    const uint8_t *guesses = data + 4;                         // twelve of them: a token, and a number of any kind
    const size_t n = size - 64;
    uint8_t *file = aligned_alloc(64, n ? (n + 63) & ~(size_t)63 : 64);
    memcpy(file, data + 64, n);
    if (n >= 64) {
        const uint64_t all = n;
        memcpy(file + 16, &all, 8);
        const uint32_t sum = crc(file + 16, n - 16);
        memcpy(file + 12, &sum, 4);
    }
    const size_t need = words_size(file, n, frames, width);
    if (need && need < 1 << 26) {
        void *memory = aligned_alloc(64, need);
        struct words *w = words_start(memory, file, n, frames, width);
        MUST(w);
        uint32_t tokens, text[50];
        memcpy(&tokens, file + 24, 4);
        for (int phrase = 0; phrase < 2; phrase++) {
            words_hear(w);
            for (int t = 0; t < frames + 3; t++) {
                struct guess best[WORDS_GUESSES];
                const int k = guesses[t % 60] % (WORDS_GUESSES + 1);
                for (int i = 0; i < k; i++) {
                    const uint8_t *g = guesses + (t * 5 + i * 7 + phrase) % 55;
                    memcpy(&best[i].p, g, 4);
                    best[i].token = g[4] & 128 ? g[4] * 0x1010101u : g[4] % tokens;
                    if (g[4] & 1) best[i].p = -(float)g[0] / 32;
                }
                words_frame(w, best, k, -(float)guesses[(t * 3) % 60] / 32);
            }
            const int m = words_tokens(w, text, room);
            MUST(m >= 0 && m <= room && m <= frames);
            for (int i = 0; i < m; i++) MUST(text[i] < tokens);
        }
        free(memory);
    }
    free(file);
    return 0;
}
