// How a VNC server checks a password: DES for security type 2; Diffie-Hellman, MD5 and AES-128 for a Mac's account (type 30).
// The steps are the same for every user name, password and private key, and no table is read at a place that depends on them.
#include "core.h"
#include <string.h>

// ---- MD5 (RFC 1321)

static void md5_block(uint32_t state[4], const uint8_t *block)
{
    static const uint32_t sine[64] = {                         // 2^32 times |sin 1|, |sin 2|, |sin 3| ...
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
    };
    static const uint8_t turns[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };
    uint32_t words[16] = { 0 }, a = state[0], b = state[1], c = state[2], d = state[3];
    for (int i = 0; i < 64; i++) words[i / 4] |= (uint32_t)block[i] << i % 4 * 8;
    for (int i = 0; i < 64; i++) {
        uint32_t mix;
        int word, turn = turns[i / 16][i % 4];
        if (i < 16) mix = (b & c) | (~b & d), word = i;
        else if (i < 32) mix = (d & b) | (~d & c), word = 5 * i + 1;
        else if (i < 48) mix = b ^ c ^ d, word = 3 * i + 5;
        else mix = c ^ (b | ~d), word = 7 * i;
        mix += a + sine[i] + words[word % 16];
        a = d, d = c, c = b;
        b += mix << turn | mix >> (32 - turn);
    }
    state[0] += a, state[1] += b, state[2] += c, state[3] += d;
}

void md5(const void *data, size_t n, uint8_t digest[16])
{
    uint32_t state[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    uint8_t end[128] = { 0 };                                  // the rest of the data, one bit, zeros, and the length in bits
    size_t rest = n % 64, size = rest < 56 ? 64 : 128;
    const uint8_t *from = data;
    for (size_t i = 0; i < n / 64; i++) md5_block(state, from + 64 * i);
    memcpy(end, from + (n - rest), rest);
    end[rest] = 0x80;
    for (int i = 0; i < 8; i++) end[size - 8 + i] = (uint64_t)n * 8 >> i * 8;
    for (size_t i = 0; i < size; i += 64) md5_block(state, end + i);
    for (int i = 0; i < 16; i++) digest[i] = state[i / 4] >> i % 4 * 8;
}

// ---- DES (FIPS 46-3). Its tables count the bits from the left, and the first one is 1

static uint64_t choose(uint64_t from, int bits, const uint8_t *table, int count)
{
    uint64_t to = 0;
    for (int i = 0; i < count; i++) to = to << 1 | (from >> (bits - table[i]) & 1);
    return to;
}

static uint32_t des_mix(uint32_t half, uint64_t key)           // what the standard calls f; key: the 48 bits for this round
{
    static const uint8_t boxes[8][64] = {
        { 14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7, 0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5, 3, 8,
          4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0, 15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14, 10, 0, 6, 13 },
        { 15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10, 3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9, 11, 5,
          0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15, 13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12, 0, 5, 14, 9 },
        { 10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8, 13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11, 15, 1,
          13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7, 1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3, 11, 5, 2, 12 },
        { 7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15, 13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10, 14, 9,
          10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4, 3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11, 12, 7, 2, 14 },
        { 2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9, 14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9, 8, 6,
          4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14, 11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9, 10, 4, 5, 3 },
        { 12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11, 10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11, 3, 8,
          9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6, 4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7, 6, 0, 8, 13 },
        { 4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1, 13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15, 8, 6,
          1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2, 6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15, 14, 2, 3, 12 },
        { 13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7, 1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14, 9, 2,
          7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8, 2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0, 3, 5, 6, 11 },
    };
    static const uint8_t p[32] = { 16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10,
                                   2, 8, 24, 14, 32, 27, 3, 9, 19, 13, 30, 6, 22, 11, 4, 25 };
    uint32_t out = 0;
    for (int i = 0; i < 8; i++) {
        int turn = (4 * i + 5) % 32;                           // each box gets four bits and their neighbours on both sides
        unsigned in = ((half << turn | half >> (32 - turn)) ^ key >> (42 - 6 * i)) & 63, found = 0;
        unsigned place = (in & 32) | (in & 1) << 4 | (in >> 1 & 15);       // the row: its outer two bits
        for (unsigned k = 0; k < 64; k++) found |= boxes[i][k] & ((k ^ place) - 1) >> 8;       // looks at all, takes one
        out = out << 4 | found;
    }
    return choose(out, 32, p, 32);
}

void des_encrypt(const uint8_t key[8], const uint8_t in[8], uint8_t out[8])
{
    static const uint8_t ip[64] = { 58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4,
                                    62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
                                    57, 49, 41, 33, 25, 17, 9, 1, 59, 51, 43, 35, 27, 19, 11, 3,
                                    61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7 };
    static const uint8_t pc1[56] = { 57, 49, 41, 33, 25, 17, 9, 1, 58, 50, 42, 34, 26, 18,
                                     10, 2, 59, 51, 43, 35, 27, 19, 11, 3, 60, 52, 44, 36,
                                     63, 55, 47, 39, 31, 23, 15, 7, 62, 54, 46, 38, 30, 22,
                                     14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 28, 20, 12, 4 };
    static const uint8_t pc2[48] = { 14, 17, 11, 24, 1, 5, 3, 28, 15, 6, 21, 10, 23, 19, 12, 4,
                                     26, 8, 16, 7, 27, 20, 13, 2, 41, 52, 31, 37, 47, 55, 30, 40,
                                     51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32 };
    uint64_t halves = 0, block = 0;                            // of the key, 28 bits each
    for (int i = 0; i < 8; i++) halves = halves << 8 | key[i], block = block << 8 | in[i];
    halves = choose(halves, 64, pc1, 56);
    block = choose(block, 64, ip, 64);
    for (int round = 0; round < 16; round++) {
        for (int n = 0x8103 >> round & 1; n < 2; n++)          // both halves turn left by 2, in the rounds 1, 2, 9 and 16 by 1
            halves = (halves << 1 & 0xffffffeffffffe) | (halves >> 27 & 0x10000001);
        uint32_t left = block >> 32, right = block;
        block = (uint64_t)right << 32 | (left ^ des_mix(right, choose(halves, 56, pc2, 48)));
    }
    block = block << 32 | block >> 32;
    uint64_t end = 0;                                          // the first permutation, backwards
    for (int i = 0; i < 64; i++) end |= (block >> (63 - i) & 1) << (64 - ip[i]);
    for (int i = 0; i < 8; i++) out[i] = end >> (56 - 8 * i);
}

// ---- AES-128 (FIPS 197)

static uint8_t times(uint8_t a, uint8_t b)                     // in the field GF(2^8) of the standard
{
    uint8_t sum = 0;
    for (int i = 0; i < 8; i++) {
        sum ^= a & -(b >> i & 1);
        a = a << 1 ^ (0x1b & -(a >> 7));
    }
    return sum;
}

static uint8_t s_box(uint8_t a)                                // worked out, and not looked up in a table
{
    uint8_t inverse = a;
    for (int i = 0; i < 6; i++) inverse = times(times(inverse, inverse), a);       // a to the power of 3, 7, 15, 31, 63, 127
    inverse = times(inverse, inverse);                         // 254: this is 1 / a, and 0 for 0
    unsigned twice = inverse * 0x101;
    return twice ^ twice >> 4 ^ twice >> 5 ^ twice >> 6 ^ twice >> 7 ^ 0x63;
}

void aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    uint8_t k[16], state[16], moved[16], constant = 1;         // columns of four bytes
    memcpy(k, key, 16);
    for (int i = 0; i < 16; i++) state[i] = in[i] ^ k[i];
    for (int round = 1; round <= 10; round++) {
        for (int i = 0; i < 16; i++) moved[i] = s_box(state[(i + i % 4 * 4) % 16]);
        for (int i = 0; i < 16; i++) {
            const uint8_t *column = moved + i / 4 * 4;
            uint8_t mixed = times(moved[i], 2) ^ times(column[(i + 1) % 4], 3) ^ column[(i + 2) % 4] ^ column[(i + 3) % 4];
            state[i] = round < 10 ? mixed : moved[i];
        }
        for (int i = 0; i < 4; i++) k[i] ^= s_box(k[12 + (i + 1) % 4]);            // the key for this round
        k[0] ^= constant;
        constant = times(constant, 2);
        for (int i = 4; i < 16; i++) k[i] ^= k[i - 4];
        for (int i = 0; i < 16; i++) state[i] ^= k[i];
    }
    memcpy(out, state, 16);
}

// ---- powers of numbers with up to 4096 bits, by Montgomery multiplication

#define SIZE 512                                               // of the largest number, in bytes
#define WORDS (SIZE / 8)

typedef unsigned __int128 wide;
struct modulus { uint64_t n[WORDS], inverse; size_t words; };  // the lowest word is the first one; inverse * n[0] is -1 mod 2^64

static uint64_t add_product(uint64_t *to, const uint64_t *a, uint64_t b, size_t words)     // to += a * b; returns the next word
{
    wide sum = 0;
    for (size_t i = 0; i < words; i++) {
        sum = (wide)a[i] * b + to[i] + (uint64_t)(sum >> 64);
        to[i] = sum;
    }
    return sum >> 64;
}

static void reduce(uint64_t *x, uint64_t top, const struct modulus *m)     // x mod n; x is below 2n, and top is its highest bit
{
    uint64_t borrow = 0;
    for (size_t i = 0; i < m->words; i++) borrow = ((wide)x[i] - m->n[i] - borrow) >> 64 & 1;
    uint64_t too_large = -(top | (borrow ^ 1));                // all ones, or 0
    borrow = 0;
    for (size_t i = 0; i < m->words; i++) {
        wide less = (wide)x[i] - (m->n[i] & too_large) - borrow;
        x[i] = less;
        borrow = less >> 64 & 1;
    }
}

// out = a * b / 2^(64 * words) mod n: multiples of n turn the lower half of the product into zeros.
// Not inline: its memory and that of power_mod() would make one very large frame.
static void __attribute__((noinline)) multiply(uint64_t *out, const uint64_t *a, const uint64_t *b, const struct modulus *m)
{
    uint64_t product[2 * WORDS] = { 0 }, top = 0;
    for (size_t i = 0; i < m->words; i++) product[i + m->words] = add_product(product + i, a, b[i], m->words);
    for (size_t i = 0; i < m->words; i++) {
        wide sum = (wide)product[i + m->words] + add_product(product + i, m->n, product[i] * m->inverse, m->words) + top;
        product[i + m->words] = sum;
        top = sum >> 64;
    }
    reduce(product + m->words, top, m);
    memcpy(out, product + m->words, m->words * 8);
}

static uint64_t bit(const uint8_t *number, size_t i)           // of a big-endian number, from the left
{
    return number[i / 8] >> (7 - i % 8) & 1;
}

// x = number * 2^(64 * words) mod n: the form of all numbers that multiply() gets
static void to_montgomery(uint64_t *x, const uint8_t *number, size_t size, const struct modulus *m)
{
    memset(x, 0, m->words * 8);
    for (size_t i = 0; i < size * 8 + m->words * 64; i++) {
        uint64_t carry = i < size * 8 ? bit(number, i) : 0;
        for (size_t k = 0; k < m->words; k++) {
            uint64_t next = x[k] >> 63;
            x[k] = x[k] << 1 | carry;
            carry = next;
        }
        reduce(x, carry, m);
    }
}

static void swap(uint64_t yes, uint64_t *a, uint64_t *b, size_t words)     // yes is 1 or 0, and the work is the same for both
{
    for (size_t i = 0; i < words; i++) {
        uint64_t change = (a[i] ^ b[i]) & -yes;
        a[i] ^= change;
        b[i] ^= change;
    }
}

bool power_mod(uint8_t *result, const uint8_t *base, const uint8_t *exponent, const uint8_t *modulus, size_t size)
{
    struct modulus m = { .words = (size + 7) / 8 };
    uint64_t a[WORDS], b[WORDS], others = 0;
    if (size < 1 || size > SIZE || !(modulus[size - 1] & 1)) return false;
    for (size_t i = 0; i < size; i++) m.n[i / 8] |= (uint64_t)modulus[size - 1 - i] << i % 8 * 8;
    for (size_t i = 1; i < m.words; i++) others |= m.n[i];
    if (!others && m.n[0] == 1) return false;
    m.inverse = m.n[0];                                        // right in the lowest 3 bits; each step doubles that
    for (int i = 0; i < 5; i++) m.inverse *= 2 - m.n[0] * m.inverse;
    m.inverse = -m.inverse;

    to_montgomery(a, (const uint8_t[]){ 1 }, 1, &m);
    to_montgomery(b, base, size, &m);
    for (size_t i = 0; i < size * 8; i++) {                    // Montgomery's ladder: b is always a * base
        uint64_t one = bit(exponent, i);
        swap(one, a, b, m.words);
        multiply(b, a, b, &m);
        multiply(a, a, a, &m);
        swap(one, a, b, m.words);
    }
    memset(b, 0, sizeof b);
    b[0] = 1;
    multiply(a, a, b, &m);
    for (size_t i = 0; i < size; i++) result[size - 1 - i] = a[i / 8] >> i % 8 * 8;
    return true;
}

// ---- the two ways to log in

// Each runs twice, the second time with nothing secret. It takes the same steps, so it overwrites all that the first run has left
// on the stack, wherever the compiler has put it. The asm keeps the compiler from dropping a result that nobody reads.

static void __attribute__((noinline)) vnc_login(const char *password, const uint8_t challenge[16], uint8_t response[16])
{
    uint8_t key[8] = { 0 };
    for (int i = 0; i < 8; i++, password += *password != 0)    // stays on the 0 at the end of a short one
        for (int k = 0; k < 8; k++) key[i] |= (*password >> k & 1) << (7 - k);     // the bits of each byte are mirrored
    des_encrypt(key, challenge, response);
    des_encrypt(key, challenge + 8, response + 8);
}

void vnc_response(const char *password, const uint8_t challenge[16], uint8_t response[16])
{
    uint8_t lost[16];
    vnc_login(password, challenge, response);
    vnc_login((const char *)challenge, challenge, lost);
    __asm__ volatile("" : : "r"(lost) : "memory");
}

static bool has_512_bits(const uint8_t *number, size_t size)
{
    while (size > 64 && !*number) number++, size--;
    return size > 64 || *number >= 0x80;
}

// 1 < key < prime - 1. A key is below the prime, and with 0, 1 or prime - 1 everybody could guess the shared secret
static bool in_range(const uint8_t *key, const uint8_t *prime, size_t size)
{
    size_t last = size - 1, zeros = 0;
    while (zeros < last && !key[zeros]) zeros++;
    int above = memcmp(key, prime, last);
    return (zeros < last || key[last] > 1) && (above < 0 || (!above && key[last] + 1 < prime[last]));
}

static void put(uint8_t field[64], const char *word)           // up to 63 characters and a 0; the rest of the field stays
{
    uint8_t rest = 0;                                          // all ones after that 0
    for (int i = 0; i < 64; i++) {
        uint8_t c = i < 63 ? *word : 0;
        field[i] = c | (field[i] & rest);
        rest |= -(c == 0);
        word += c != 0;
    }
}

static bool __attribute__((noinline)) apple_login(const char *user, const char *password, const uint8_t generator[2],
                                                  const uint8_t *prime, const uint8_t *server_key, size_t size,
                                                  const uint8_t *secret, uint8_t login[128], uint8_t *public_key)
{
    uint8_t number[SIZE + 1] = { 0 }, key[16];
    if (size < 64 || size > SIZE || !has_512_bits(prime, size)) return false;
    memcpy(number + size - 2, generator, 2);
    if (!in_range(number, prime, size) || !in_range(server_key, prime, size)) return false;
    if (!power_mod(public_key, number, secret, prime, size) || !power_mod(number, server_key, secret, prime, size)) return false;
    md5(number, size, key);

    memcpy(number, secret, size);
    for (int i = 0; i < 8; i++) {                              // what the two words do not fill is random
        number[size] = i;
        md5(number, size + 1, login + 16 * i);
    }
    put(login, user);
    put(login + 64, password);
    for (int i = 0; i < 8; i++) aes128_encrypt(key, login + 16 * i, login + 16 * i);
    return true;
}

bool apple_response(const char *user, const char *password, const uint8_t generator[2], const uint8_t *prime,
                    const uint8_t *server_key, size_t size, const uint8_t *secret, uint8_t login[128], uint8_t *public_key)
{
    uint8_t lost[128 + SIZE];
    bool fine = apple_login(user, password, generator, prime, server_key, size, secret, login, public_key);
    if (fine) apple_login(user, user, generator, prime, server_key, size, prime, lost, lost + 128);
    __asm__ volatile("" : : "r"(lost) : "memory");
    return fine;
}
