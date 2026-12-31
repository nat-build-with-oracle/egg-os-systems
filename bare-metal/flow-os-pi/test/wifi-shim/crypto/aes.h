/* Stands in for QEMU's header of this name: AES-128, encryption only (FIPS 197), written for this test */
#pragma once
#define AES_BLOCK_SIZE 16
typedef struct { uint8_t k[176]; } AES_KEY;

static uint8_t aes_x2(uint8_t a) { return a << 1 ^ (a & 0x80 ? 0x1b : 0); }

static uint8_t aes_sub(uint8_t x)
{
    static uint8_t box[256];
    if (!box[0]) {                                          /* p runs through all numbers but 0, q is always its inverse */
        uint8_t p = 1, q = 1;
        do {
            p ^= aes_x2(p);
            q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 9;
            box[p] = q ^ 0x63;
            for (int n = 1; n < 5; n++) box[p] ^= q << n | q >> (8 - n);
        } while (p != 1);
        box[0] = 0x63;
    }
    return box[x];
}

static inline int AES_set_encrypt_key(const uint8_t *key, int bits, AES_KEY *out)
{
    uint8_t *k = out->k, round = 1;
    assert(bits == 128);
    memcpy(k, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, k + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t first = t[0];
            t[0] = aes_sub(t[1]) ^ round; t[1] = aes_sub(t[2]); t[2] = aes_sub(t[3]); t[3] = aes_sub(first);
            round = aes_x2(round);
        }
        for (int j = 0; j < 4; j++) k[i + j] = k[i + j - 16] ^ t[j];
    }
    return 0;
}

static inline void AES_encrypt(const uint8_t *in, uint8_t *out, const AES_KEY *key)
{
    uint8_t s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ key->k[i];
    for (int r = 1; r <= 10; r++) {
        for (int i = 0; i < 16; i++) t[i] = aes_sub(s[(i + 4 * (i % 4)) % 16]);         /* bytes and rows */
        for (int c = 0; c < 16; c += 4)
            for (int i = 0; i < 4; i++) {
                uint8_t a = t[c + i], b = t[c + (i + 1) % 4];
                s[c + i] = (r == 10 ? a : a ^ aes_x2(a ^ b) ^ t[c] ^ t[c + 1] ^ t[c + 2] ^ t[c + 3]) ^ key->k[16 * r + c + i];
            }
    }
    memcpy(out, s, 16);
}
