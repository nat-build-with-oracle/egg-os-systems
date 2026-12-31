// The server is hostile: the input is all that it says. Only the first byte is ours: is there a password (bit 0) and a user name
// (bit 1) in vnc.txt; do other tasks send something whenever the client waits (bit 2); which message is the first that does not
// get through any more (bits 3 to 6, 0: they all do). With bit 7 the input is a single rectangle: width, height and its tiles,
// which we pack here; a second decoder, as simple as possible, has to come to the same pixels and the same complaint.
// Seeds: "rfb DIRECTORY", the program made of test/rfb.c.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

struct server {
    const uint8_t *says;
    size_t left;
    bool meddles, over;                                        // over: a read or a write has failed
    int sends;                                                 // the message that does not get through any more, -1: all do
    struct rfb r;
    int w, h;
    uint32_t *px, *told;                                       // told: what the client has reported with drawn()
    bool news;
};

static int get16(const uint8_t *p) { return p[0] << 8 | p[1]; }

static bool hear(void *ctx, const void *from, size_t n)        // whole messages, and nothing outside of the screen
{
    struct server *s = ctx;
    const uint8_t *m = from;
    if (!s->r.ready) MUST(n == 12 || n == 1 || n == 16 || (n >= 128 + 64 && n <= 128 + 256) || n == 20 || n == 24);
    else if (*m == 3) MUST(n == 10 && get16(m + 2) + get16(m + 6) <= s->w && get16(m + 4) + get16(m + 8) <= s->h);
    else if (*m == 4) MUST(n == 8);
    else MUST(*m == 5 && n == 6 && get16(m + 2) < s->w && get16(m + 4) < s->h);
    if (s->sends > 0) s->sends--;
    s->over |= !s->sends;
    return s->sends;
}

static bool speak(void *ctx, void *to, size_t n)
{
    struct server *s = ctx;
    if (s->meddles) {
        rfb_key(&s->r, 0xff0d, true);
        rfb_pointer(&s->r, 0x7fffffff, -1, 4);
        rfb_ask(&s->r, true, (struct rect){ -5, 7, 0x7fffffff, 70000 });
    }
    MUST(n);
    s->over |= n > s->left;
    if (n > s->left) return false;
    memcpy(to, s->says, n);
    s->says += n;
    s->left -= n;
    return true;
}

// In place of auth.c, whose arithmetic would take nearly all of the time here. It has a fuzzer of its own
void vnc_response(const char *password, const uint8_t challenge[16], uint8_t response[16])
{
    MUST(*password);
    memcpy(response, challenge, 16);
}

bool apple_response(const char *user, const char *password, const uint8_t generator[2], const uint8_t *prime,
                    const uint8_t *server_key, size_t size, const uint8_t *secret, uint8_t login[128], uint8_t *public_key)
{
    MUST(*user && *password && size >= 64 && size <= 256);
    memset(login, generator[0] ^ generator[1], 128);
    for (size_t i = 0; i < size; i++) public_key[i] = prime[i] ^ server_key[i] ^ secret[i];
    return prime[size - 1] & 1;
}

static void no_dice(void *ctx, void *to, size_t n) { (void)ctx; memset(to, 0x5a, n); }

static uint32_t *new_screen(void *ctx, int w, int h)           // exactly as large as it has to be
{
    struct server *s = ctx;
    MUST(w > 0 && h > 0 && w <= 16384 && h <= 16384);
    free(s->px), free(s->told);
    s->px = s->told = NULL;
    if (w * h > 1 << 16) return NULL;
    s->w = w, s->h = h;
    s->told = calloc(w * h, 4);
    return s->px = calloc(w * h, 4);
}

static void drawn(void *ctx, struct rect a)
{
    struct server *s = ctx;
    MUST(a.x >= 0 && a.y >= 0 && a.w > 0 && a.h > 0 && a.h <= 64 && a.w <= s->w - a.x && a.h <= s->h - a.y);
    for (int y = a.y; y < a.y + a.h; y++) {
        uint32_t *row = s->px + y * s->w + a.x, all = 0;
        for (int x = 0; x < a.w; x++) all |= row[x];
        MUST(all < 1 << 24);
        memcpy(s->told + y * s->w + a.x, row, a.w * 4);
    }
    s->news = true;
}

static void updated(void *ctx)
{
    struct server *s = ctx;
    if (s->news) MUST(!memcmp(s->told, s->px, s->w * s->h * 4));
    s->news = false;
}

static bool printable(const char *text, size_t size)           // UTF-8 by the table in RFC 3629, 4; and no control characters
{
    const uint8_t *s = (const uint8_t *)text;
    if (!memchr(s, 0, size)) return false;
    while (*s) {
        int more = *s < 0x80 ? 0 : *s < 0xe0 ? 1 : *s < 0xf0 ? 2 : 3;
        int low = *s == 0xc2 || *s == 0xe0 ? 0xa0 : *s == 0xf0 ? 0x90 : 0x80, high = *s == 0xed ? 0x9f : *s == 0xf4 ? 0x8f : 0xbf;
        if (*s < ' ' || *s == 0x7f || (*s > 0x7f && *s < 0xc2) || *s > 0xf4) return false;
        if (more && (s[1] < low || s[1] > high)) return false;
        for (s++; more; more--, s++) if (*s >> 6 != 2) return false;
    }
    return true;
}

static void conversation(uint8_t settings, const uint8_t *says, size_t n)
{
    struct server s = { .says = says, .left = n, .meddles = settings & 4, .sends = settings >> 3 ? settings >> 3 : -1 };
    const struct rfb_host host = { &s, speak, hear, no_dice, new_screen, drawn, updated };
    bool on = rfb_start(&s.r, &host, settings & 2 ? "someone" : "", settings & 1 ? "secret" : "");
    while (on) {
        MUST(s.r.ready && !*s.r.error && !s.r.refused && s.r.px == s.px && s.r.w == s.w && s.r.h == s.h);
        size_t left = s.left;
        on = rfb_message(&s.r);
        MUST(!on || s.left < left);                            // or it would never end
    }
    MUST(printable(s.r.name, sizeof s.r.name) && printable(s.r.error, sizeof s.r.error));
    MUST(*s.r.error || s.over);
    MUST(!s.r.refused || strstr(s.r.error, "vnc.txt"));
    MUST(!s.r.ready && !rfb_message(&s.r) && !rfb_key(&s.r, 'a', true) && !rfb_pointer(&s.r, 0, 0, 0));
    MUST(!rfb_ask(&s.r, true, (struct rect){ 0, 0, 1, 1 }));
    rfb_end(&s.r), rfb_end(&s.r);
    free(s.px), free(s.told);
}

// ---- tiles

#define ENDS "Its picture ends too early"

static uint32_t colour(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16; }

static const char *simple(const uint8_t **from, const uint8_t *end, uint32_t *px, int stride, int w, int h)     // one tile
{
    const uint8_t *p = *from;
    uint32_t palette[127], c;
    if (p == end) return ENDS;
    int kind = *p++, colours = kind & 127, bits = kind < 1 ? 24 : kind < 2 ? 0 : kind < 3 ? 1 : kind < 5 ? 2 : 4;
    if ((kind > 16 && kind < 128) || kind == 129) return "Its picture has a tile of a kind that does not exist";
    if (end - p < 3 * colours) return ENDS;
    for (int i = 0; i < colours; i++, p += 3) palette[i] = colour(p);
    if (kind < 128) {
        int bytes = (w * bits + 7) / 8;
        if (end - p < h * bytes) return ENDS;
        for (int i = 0; i < w * h; i++) {
            int at = i % w * bits, index = 0;
            const uint8_t *here = p + i / w * bytes + at / 8;
            if (bits && kind) index = *here >> (8 - bits - at % 8) & ((1 << bits) - 1);
            if (kind && index >= colours) return "Its picture uses a colour that is not in the palette";
            px[i / w * stride + i % w] = kind ? palette[index] : colour(here);
        }
        p += h * bytes;
    }
    for (int i = 0, length; kind >= 128 && i < w * h; i += length) {
        bool single = false;
        if (end - p < (colours ? 1 : 3)) return ENDS;
        if (colours) {
            if ((*p & 127) >= colours) return "Its picture uses a colour that is not in the palette";
            single = *p < 128;
            c = palette[*p++ & 127];
        } else {
            c = colour(p);
            p += 3;
        }
        for (length = 1; !single && p < end && *p == 255; p++) length += 255;
        if (!single && p == end) return ENDS;
        if (!single) length += *p++;
        if (length > w * h - i) return "Its picture has a run that is longer than the tile";
        for (int k = i; k < i + length; k++) px[k / w * stride + k % w] = c;
    }
    *from = p;
    return NULL;
}

static uint8_t *pack(const uint8_t *data, size_t n, size_t *packed)            // zlib's "stored" blocks (RFC 1951, 3.2.4)
{
    uint8_t *all = malloc(n + n / 65535 * 5 + 11), *to = all + 6;
    memcpy(all + 4, "\x78\x01", 2);
    do {
        unsigned k = n < 65535 ? n : 65535;
        memcpy(to, (uint8_t[]){ 0, k, k >> 8, ~k, ~k >> 8 }, 5);
        memcpy(to + 5, data, k);
        to += 5 + k, data += k, n -= k;
    } while (n);
    *packed = to - all;
    for (int i = 0; i < 4; i++) all[i] = (*packed - 4) >> (24 - 8 * i);
    return all;
}

static void rectangle(int w, int h, const uint8_t *data, size_t n)             // with other pixels all around it
{
    struct rect r = { 2, 1, w, h };
    struct server s = { .w = w + 3, .h = h + 2 };
    const struct rfb_host host = { .ctx = &s, .read = speak, .drawn = drawn };
    const uint8_t *at = data;
    const char *why = NULL, *wanted_why = NULL;
    uint32_t *wanted = calloc(s.w * s.h, 4);
    s.px = calloc(s.w * s.h, 4), s.told = calloc(s.w * s.h, 4);
    for (int y = 0; y < h; y += 64) {
        for (int x = 0; x < w && !wanted_why; x += 64) {
            uint32_t *to = wanted + (r.y + y) * s.w + r.x + x;
            wanted_why = simple(&at, data + n, to, s.w, w - x < 64 ? w - x : 64, h - y < 64 ? h - y : 64);
        }
    }

    uint8_t *packed = pack(data, n, &s.left);
    if (s.left - 4 > 1000u + 500 * ((w + 63) / 64) * ((h + 63) / 64) + 5 * w * h) wanted_why = "Its picture is longer than it can be";
    struct zrle *z = zrle_new();
    s.says = packed;
    bool good = zrle_draw(z, &host, s.px, s.w, r, &why);
    if (good != !why || !good != !!wanted_why || (why && strcmp(why, wanted_why)))
        fprintf(stderr, "it says \"%s\" and not \"%s\"\n", why ? why : "", wanted_why ? wanted_why : ""), abort();
    MUST(!good || (!s.left && !memcmp(s.px, wanted, s.w * s.h * 4) && !memcmp(s.told, wanted, s.w * s.h * 4)));
    for (int i = 0; i < s.w * s.h; i++) {
        int x = i % s.w, y = i / s.w;
        MUST(!s.px[i] || (x >= r.x && x < r.x + w && y >= r.y && y < r.y + h));
    }
    zrle_free(z);
    free(packed), free(wanted), free(s.px), free(s.told);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t n)
{
    if (n > 2 && *data & 128) rectangle(1 + data[1] % 150, 1 + data[2] % 150, data + 3, n - 3);
    else if (n && *data < 128) conversation(*data, data + 1, n - 1);
    return 0;
}
