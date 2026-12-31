/* Stands in for QEMU's header of this name: HMAC-SHA1 only (RFC 2104, FIPS 180-4), written for this test */
#pragma once
#define QCRYPTO_HASH_ALGO_SHA1 1

struct sha1 { uint32_t h[5]; uint64_t bytes; uint8_t block[64]; };

static uint32_t rotl(uint32_t x, int n) { return x << n | x >> (32 - n); }

static void sha1_block(struct sha1 *s)
{
    uint32_t w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        w[i] = i < 16 ? (uint32_t)s->block[4 * i] << 24 | s->block[4 * i + 1] << 16 | s->block[4 * i + 2] << 8 | s->block[4 * i + 3]
                      : rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t f = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999 : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1
                   : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6;
        uint32_t t = rotl(a, 5) + f + e + w[i];
        e = d; d = c; c = rotl(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

static void sha1_add(struct sha1 *s, const void *data, size_t len)
{
    for (const uint8_t *p = data; len--; p++) {
        s->block[s->bytes++ % 64] = *p;
        if (s->bytes % 64 == 0) sha1_block(s);
    }
}

static void sha1_begin(struct sha1 *s)
{
    *s = (struct sha1){ { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 }, 0, { 0 } };
}

static void sha1_end(struct sha1 *s, uint8_t out[20])
{
    uint64_t bits = s->bytes * 8;
    uint8_t n[8];
    sha1_add(s, "\x80", 1);
    while (s->bytes % 64 != 56) sha1_add(s, "", 1);
    for (int i = 0; i < 8; i++) n[i] = bits >> (56 - 8 * i);
    sha1_add(s, n, 8);
    for (int i = 0; i < 20; i++) out[i] = s->h[i / 4] >> (24 - 8 * (i % 4));
}

typedef struct QCryptoHmac { struct sha1 in, out; } QCryptoHmac;

static inline QCryptoHmac *qcrypto_hmac_new(int algo, const uint8_t *key, size_t len, void *err)
{
    QCryptoHmac *h = malloc(sizeof *h);
    uint8_t k[64] = { 0 }, pad[64];
    (void)algo; (void)err;
    if (len > 64) { sha1_begin(&h->in); sha1_add(&h->in, key, len); sha1_end(&h->in, k); } else memcpy(k, key, len);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha1_begin(&h->in); sha1_add(&h->in, pad, 64);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha1_begin(&h->out); sha1_add(&h->out, pad, 64);
    return h;
}

static inline int qcrypto_hmac_bytes(QCryptoHmac *h, const void *buf, size_t len, uint8_t **out, size_t *out_len, void *err)
{
    uint8_t inner[20];
    (void)err;
    assert(*out_len == 20);
    sha1_add(&h->in, buf, len); sha1_end(&h->in, inner);
    sha1_add(&h->out, inner, 20); sha1_end(&h->out, *out);
    return 0;
}

static inline void qcrypto_hmac_free(QCryptoHmac *h) { free(h); }
