// Any bytes as the answer of a server, in any pieces: an error or a clean text comes out, and the same one as byte by byte. The first
// two bytes say how much room there is and how the rest is cut. Seeds: "speech DIRECTORY", of test/speech.c.
#include "../src/core/speech.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static void check_text(const char *s, size_t n)                // UTF-8, as RFC 3629 has it, and nothing that a line of text should not have
{
    static const uint32_t least[] = { 0, 0x80, 0x800, 0x10000 };
    const unsigned char *at = (const unsigned char *)s, *end = at + n;
    MUST(strlen(s) == n && (!n || (*at != ' ' && end[-1] != ' ')));
    while (at < end) {
        uint32_t c = *at++;
        int more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : -1;
        MUST(more >= 0 && end - at >= more);
        if (more) c &= 0x3f >> more;
        for (int i = 0; i < more; i++) {
            MUST((*at & 0xc0) == 0x80);
            c = c << 6 | (*at++ & 63);
        }
        MUST(c >= least[more] && c <= 0x10ffff && (c < 0xd800 || c >= 0xe000));
        MUST(c >= ' ' && !(c >= 0x7f && c <= 0xa0) && c != 0x2028 && c != 0x2029 && !(c >= 0x202a && c <= 0x202e)
            && !(c >= 0x2060 && c <= 0x206f));
        MUST(c != ' ' || *at != ' ');
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2) return 0;
    const size_t room = data[0], step = data[1];
    data += 2, size -= 2;
    struct speech_answer one, other;
    char *a = malloc(room), *b = malloc(room);
    memset(&one, 0xa5, sizeof one), memset(&other, 0x5a, sizeof other);
    speech_listen(&one, a, room);
    speech_listen(&other, b, room);
    size_t used = 0;
    for (size_t at = 0, k; at < size; at += k) {
        k = step ? 1 + (at * step) % 37 : size;
        if (k > size - at) k = size - at;
        uint8_t *piece = memcpy(malloc(k), data + at, k);      // one byte too far is noticed
        if (speech_read(&one, piece, k) != SPEECH_WAITS) at = size - k;
        free(piece);
    }
    while (used < size && speech_read(&other, data + used, 1) == SPEECH_WAITS) used++;
    bool open = one.state == SPEECH_WAITS;
    enum speech_state state = speech_end(&one);
    MUST(state != SPEECH_WAITS && speech_end(&other) == state && one.status == other.status && one.n == other.n
        && one.wrong == other.wrong);
    MUST(speech_read(&one, "{\"text\":\"later\"}", 16) == state && speech_end(&one) == state);         // nothing changes it any more
    if (room) {
        MUST(one.n < room && !strcmp(a, b));
        check_text(a, one.n);
    }
    if (state == SPEECH_TEXT) MUST(one.status >= 200 && one.status < 300 && !one.wrong && !open);
    else MUST(one.wrong && *one.wrong && (one.status == 0 || (one.status >= 100 && one.status <= 999)));
    free(a);
    free(b);
    return 0;
}
