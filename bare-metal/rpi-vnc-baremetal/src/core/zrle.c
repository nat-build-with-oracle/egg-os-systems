// ZRLE (RFC 6143, 7.7.6): a rectangle in tiles of 64x64 pixels, all of them packed by one zlib stream that lasts as long as the
// connection. A tile is drawn when the whole of it is unpacked, so the loops over its pixels never have to wait for more.
#include "core.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define TILE 64
#define LARGEST (1 + 4 * TILE * TILE)                          // bytes of a tile: at worst each pixel is a run, 3 + 1 bytes
#define ROOM 65536
#define SPARE 2                                                // two pixels are read as 8 bytes, of which 6 count

#define SHORT "Its picture ends too early"
#define PALETTE "Its picture uses a colour that is not in the palette"

struct zrle {
    z_stream stream;
    uint32_t unread;                                           // bytes of this rectangle that the host still has
    bool dry;                                                  // no more of it will come out than there is now
    const uint8_t *from, *end;                                 // the part of "out" that is not drawn yet
    uint8_t in[8192], out[ROOM + SPARE];
};

static void *give(void *ctx, unsigned count, unsigned size) { (void)ctx; return calloc(count, size); }
static void take(void *ctx, void *memory) { (void)ctx; free(memory); }

struct zrle *zrle_new(void)
{
    struct zrle *z = calloc(1, sizeof *z);
    if (!z) return NULL;
    z->stream.zalloc = give;
    z->stream.zfree = take;
    if (inflateInit(&z->stream) != Z_OK) {
        free(z);
        return NULL;
    }
    inflateValidate(&z->stream, 0);                            // no checksum: it is at the end of the stream, which never comes
    return z;
}

void zrle_free(struct zrle *z)
{
    if (z) inflateEnd(&z->stream);
    free(z);
}

static bool unpack(struct zrle *z, const struct rfb_host *host, const char **why)      // until out is full or the rectangle ends
{
    size_t rest = z->end - z->from;
    memmove(z->out, z->from, rest);
    z->stream.next_out = z->out + rest;
    z->stream.avail_out = ROOM - rest;
    while (z->stream.avail_out && !z->dry) {
        if (!z->stream.avail_in && z->unread) {
            z->stream.avail_in = z->unread < sizeof z->in ? z->unread : sizeof z->in;
            z->stream.next_in = z->in;
            if (!host->read(host->ctx, z->in, z->stream.avail_in)) return false;
            z->unread -= z->stream.avail_in;
        }
        int e = inflate(&z->stream, Z_SYNC_FLUSH);
        if (e != Z_OK && e != Z_BUF_ERROR) {                   // the latter: without more input there is nothing to do
            *why = e == Z_MEM_ERROR ? "There is not enough memory for its picture" : "Its picture is damaged";
            return false;
        }
        z->dry = z->stream.avail_out && !z->unread;
    }
    z->from = z->out;
    z->end = z->stream.next_out;
    return true;
}

// ---- the kinds of tiles. Each of them takes what it needs from z, and returns what is wrong with it, or NULL

struct tile { uint32_t *px; size_t stride; int w, h; };

static uint32_t colour(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16; }       // blue, green, red

static void fill(uint32_t *to, uint32_t *end, uint32_t c)     // at least one pixel
{
    uint64_t two = (uint64_t)c << 32 | c;
    end[-1] = c;                                               // the odd one, if there is one
    for (; to < end - 1; to += 2) __builtin_memcpy(to, &two, 8);
}

static const char *raw(struct zrle *z, struct tile t)
{
    const uint8_t *from = z->from;
    if (z->end - from < 3 * t.w * t.h) return SHORT;
    for (int y = 0; y < t.h; y++) {
        uint32_t *to = t.px + y * t.stride;
        int x = 0;
        for (; x < t.w - 1; x += 2, from += 6) {
            uint64_t two;
            __builtin_memcpy(&two, from, 8);
            two = (two & 0xffffff) | (two & 0xffffff000000) << 8;
            __builtin_memcpy(to + x, &two, 8);
        }
        if (x < t.w) to[x] = colour(from), from += 3;
    }
    z->from = from;
    return NULL;
}

static const char *solid(struct zrle *z, struct tile t)
{
    if (z->end - z->from < 3) return SHORT;
    for (int y = 0; y < t.h; y++) fill(t.px + y * t.stride, t.px + y * t.stride + t.w, colour(z->from));
    z->from += 3;
    return NULL;
}

// Inline, once for each number of bits: then the copies have a fixed size
static inline __attribute__((always_inline))
const char *packed(struct zrle *z, struct tile t, const uint32_t *palette, int colours, int bits)
{
    uint32_t look[16][4] = { 0 };                              // the pixels for each value of half a byte: 4, 2 or 1
    unsigned missing = 0, seen = 0;                            // bit n of the first: value n needs a colour that is not there
    int half = 4 / bits, bytes = (t.w * bits + 7) / 8;
    if (z->end - z->from < bytes * t.h) return SHORT;
    for (int value = 0; value < 16; value++) {
        for (int i = 0; i < half; i++) {
            int index = value >> (4 - bits - bits * i) & ((1 << bits) - 1);
            if (index < colours) look[value][i] = palette[index];
            else missing |= 1 << value;
        }
    }
    for (int y = 0; y < t.h; y++, z->from += bytes) {
        const uint8_t *from = z->from;
        uint32_t *to = t.px + y * t.stride;
        int x = 0;
        for (; x <= t.w - 2 * half; x += 2 * half, from++) {
            int left = *from >> 4, right = *from & 15;
            __builtin_memcpy(to + x, look[left], 4 * half);
            __builtin_memcpy(to + x + half, look[right], 4 * half);
            seen |= missing >> left | missing >> right;
        }
        for (int shift = 8 - bits; x < t.w; x++, shift -= bits) {      // the rest of the row does not fill a byte
            int index = *from >> shift & ((1 << bits) - 1);
            if (index >= colours) return PALETTE;
            to[x] = palette[index];
        }
    }
    return seen & 1 ? PALETTE : NULL;
}

static int run_length(const uint8_t **from, const uint8_t *end)            // 0: the end of it is missing
{
    for (int n = 1; *from < end;) {
        uint8_t more = *(*from)++;
        n += more;
        if (more < 255) return n;
    }
    return 0;
}

static const char *runs(struct zrle *z, struct tile t, const uint32_t *palette, int colours)   // NULL: each run has its colour
{
    const uint8_t *from = z->from, *end = z->end;
    uint32_t c = 0;
    int left = 0;                                              // pixels of a run that are still to be drawn
    for (int y = 0; y < t.h; y++) {
        uint32_t *to = t.px + y * t.stride, *row_end = to + t.w;
        while (to < row_end) {
            if (!left && palette) {
                if (from == end) return SHORT;
                int index = *from & 127;
                if (index >= colours) return PALETTE;
                c = palette[index];
                if (*from++ < 128) {                           // a single pixel, the most common of all
                    *to++ = c;
                    continue;
                }
            } else if (!left) {
                if (end - from < 3) return SHORT;
                c = colour(from);
                from += 3;
            }
            if (!left && !(left = run_length(&from, end))) return SHORT;
            uint32_t *stop = left < row_end - to ? to + left : row_end;
            fill(to, stop, c);
            left -= stop - to;
            to = stop;
        }
    }
    z->from = from;
    return left ? "Its picture has a run that is longer than the tile" : NULL;
}

static const char *draw(struct zrle *z, struct tile t)
{
    uint32_t palette[127];
    if (z->from == z->end) return SHORT;
    int kind = *z->from++, colours = kind & 127;
    if (kind == 0) return raw(z, t);
    if (kind == 1) return solid(z, t);
    if (kind == 128) return runs(z, t, NULL, 0);
    if ((kind > 16 && kind < 128) || kind == 129) return "Its picture has a tile of a kind that does not exist";
    if (z->end - z->from < 3 * colours) return SHORT;
    for (int i = 0; i < colours; i++, z->from += 3) palette[i] = colour(z->from);
    if (kind > 128) return runs(z, t, palette, colours);
    if (kind == 2) return packed(z, t, palette, colours, 1);
    return kind <= 4 ? packed(z, t, palette, colours, 2) : packed(z, t, palette, colours, 4);
}

// The most bytes that make sense: every pixel is a run of its own, every tile has a palette, and zlib makes all of it an eighth longer
static uint64_t longest(struct rect r)
{
    uint64_t tiles = (uint64_t)((r.w + TILE - 1) / TILE) * ((r.h + TILE - 1) / TILE);
    return 1000 + 500 * tiles + 5 * (uint64_t)r.w * r.h;
}

bool zrle_draw(struct zrle *z, const struct rfb_host *host, uint32_t *px, int w, struct rect r, const char **why)
{
    uint8_t length[4];
    if (!host->read(host->ctx, length, 4)) return false;
    z->unread = (uint32_t)length[0] << 24 | length[1] << 16 | length[2] << 8 | length[3];
    if (z->unread > longest(r)) {                              // it would hold us for hours, and nothing would look wrong
        *why = "Its picture is longer than it can be";
        return false;
    }
    z->dry = false;
    z->from = z->end = z->out;
    for (int y = 0; r.w && y < r.h; y += TILE) {
        int h = r.h - y < TILE ? r.h - y : TILE;
        for (int x = 0; x < r.w; x += TILE) {
            if (z->end - z->from < LARGEST && !z->dry && !unpack(z, host, why)) return false;
            uint32_t *to = px + (size_t)(r.y + y) * w + r.x + x;
            *why = draw(z, (struct tile){ to, w, r.w - x < TILE ? r.w - x : TILE, h });
            if (*why) return false;
        }
        host->drawn(host->ctx, (struct rect){ r.x, r.y + y, r.w, h });
    }
    while (!z->dry) {                                          // what is left belongs to no tile, but the stream has to know it
        z->from = z->end;
        if (!unpack(z, host, why)) return false;
    }
    return true;
}
