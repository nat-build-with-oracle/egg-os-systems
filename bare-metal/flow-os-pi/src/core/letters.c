// Draws text and shaded boxes into a few rows of the picture
#include "letters.h"

enum { ASCII = 127 - ' ' };
extern const uint16_t letters_signs[];                         // letters-px.c: the characters after those of ASCII

static uint32_t mix(uint32_t under, uint32_t colour, unsigned part)     // part: 0..256
{
    uint32_t rb = (under & 0xff00ff) * (256 - part) + (colour & 0xff00ff) * part;
    uint32_t g = (under & 0x00ff00) * (256 - part) + (colour & 0x00ff00) * part;
    return (rb >> 8 & 0xff00ff) | (g >> 8 & 0x00ff00);
}

// The next character of a text in UTF-8; a byte that belongs to none counts as an unknown one
static unsigned next(const unsigned char **text)
{
    const unsigned char *t = *text;
    unsigned c = *t++;
    int more = c < 0xc0 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c < 0xf8 ? 3 : 0;
    if (more) c &= 0x3f >> more;
    else if (c >= 0x80) c = 0xfffd;
    for (; more; more--, t++) {
        if ((*t & 0xc0) != 0x80) {
            c = 0xfffd;
            break;
        }
        c = c << 6 | (*t & 0x3f);
    }
    *text = t;
    return c;
}

static int glyph(unsigned c)
{
    if (c >= ' ' && c < 127) return (int)c - ' ';
    for (int i = 0; letters_signs[i]; i++)
        if (letters_signs[i] == c) return ASCII + i;
    return '?' - ' ';
}

static int end(int from, int size, int limit)                  // of something that begins at "from": at most the limit
{
    int64_t end = (int64_t)from + (size > 0 ? size : 0);
    return end < limit ? (int)end : limit;
}

void letters_draw(uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, const struct letters *l, int x, int y, const char *text,
                  uint32_t colour, int strength)
{
    const unsigned char *t = (const unsigned char *)text;
    if (strength <= 0) return;
    if (strength > 255) strength = 255;
    for (int at = x; *t && y < y1;) {
        unsigned c = next(&t);
        if (c == '\n') {
            at = x;
            y += l->h;
            continue;
        }
        if (at >= width) continue;                             // there may be another line
        int left = at < 0 ? 0 : at, right = end(at, l->w, width);
        int top = y < y0 ? y0 : y, bottom = end(y, l->h, y1);
        if (left < right && top < bottom && c != ' ') {
            const unsigned char *px = l->px + glyph(c) * l->w * l->h;
            for (int row = top; row < bottom; row++) {
                uint32_t *line = (uint32_t *)((char *)to + (size_t)(row - y0) * pitch_bytes);
                const unsigned char *cover = px + (row - y) * l->w;
                for (int i = left; i < right; i++) {
                    unsigned part = (cover[i - at] * (unsigned)strength + 127) / 255;
                    if (part) line[i] = mix(line[i], colour, part + (part >> 7));
                }
            }
        }
        at += l->w;
    }
}

void letters_shade(uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int x, int y, int w, int h, int keep)
{
    int left = x < 0 ? 0 : x, right = end(x, w, width);
    int top = y < y0 ? y0 : y, bottom = end(y, h, y1);
    unsigned part = 256 - (unsigned)(keep < 0 ? 0 : keep > 256 ? 256 : keep);
    for (int row = top; row < bottom; row++) {
        uint32_t *line = (uint32_t *)((char *)to + (size_t)(row - y0) * pitch_bytes);
        int i = left;
        if (part == 192)                                       // the console, over the whole picture: a quarter is one shift, for two pixels at once
            for (uint64_t two; right - i >= 2; i += 2) {       // not i + 2: a box may begin at INT_MAX
                __builtin_memcpy(&two, line + i, sizeof two);
                two = two >> 2 & 0x003f3f3f003f3f3f;
                __builtin_memcpy(line + i, &two, sizeof two);
            }
        for (; i < right; i++) line[i] = mix(line[i], 0, part);
    }
}
