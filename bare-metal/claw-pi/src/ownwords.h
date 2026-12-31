// Did it hear itself? What the room gives back comes right after its last word, and is the end of what it has just said. Both have to be true: somebody who is asked
// "at two or at three?" answers with words of the question, too, but hardly with its end, and hardly at once
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// so many letters at the end are looked at; the sentence begins at most so many ms after its voice, with the sound of up to 0.5 s that stays before the first word.
// What begins in the first 0.2 s goes already as half a sentence (half.h).
// Whoever answers "...ไหมครับ" with "ครับ" at once is taken for the room, too: rather asked again than a yes that it has said to itself
enum { ECHO_LETTERS = 160, ECHO_WITHIN = 500 };

// The last letters and digits of it, small ones; no spaces, points or signs
static inline int echo_letters(const char *s, uint32_t *out)
{
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        uint32_t c = *p++;
        const int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (more) c &= 0x3f >> more;
        for (int i = 0; i < more && (*p & 0xc0) == 0x80; i++) c = c << 6 | (*p++ & 0x3f);
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c < 128 ? !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) : c < 0xc0 || (c >= 0x2000 && c < 0x2070)) continue;
        if (n == ECHO_LETTERS) memmove(out, out + 1, (size_t)--n * sizeof *out);
        out[n++] = c;
    }
    return n;
}

// "heard" is the end of "said", with a third of its letters wrong at most: ears that hear a room write some of it differently
static inline bool echo_of(const char *heard, const char *said)
{
    static uint32_t h[ECHO_LETTERS], s[ECHO_LETTERS];
    const int n = echo_letters(heard, h), m = echo_letters(said, s);
    if (n < 3 || m < 3 || n > m + m / 3) return false;
    int row[ECHO_LETTERS + 1], best = n;
    for (int k = 0; k <= m; k++) row[k] = 0;                   // it may begin anywhere in what was said
    for (int i = 1; i <= n; i++) {
        int corner = row[0];
        row[0] = i;
        for (int k = 1; k <= m; k++) {
            const int up = row[k], swap = corner + (h[i - 1] != s[k - 1]);
            corner = up;
            row[k] = swap < up + 1 ? swap : up + 1;
            if (row[k - 1] + 1 < row[k]) row[k] = row[k - 1] + 1;
        }
    }
    for (int k = m; k >= 0 && k >= m - 3; k--) if (row[k] < best) best = row[k];       // the last letters of it may be too faint
    return best * 3 <= n;
}
