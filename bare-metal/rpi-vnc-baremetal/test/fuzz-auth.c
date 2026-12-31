// Fuzzer for the passwords: the numbers of a hostile server, and rules that hold for all numbers and need no reference.
// Each block of memory has exactly the size that auth.c may use, so that ASan sees every byte too many.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct input { const uint8_t *at; size_t left; };

static void check(bool good, const char *what)
{
    if (good) return;
    fprintf(stderr, "FAILED %s\n", what);
    abort();
}

static uint8_t *take(struct input *in, size_t n)               // the next n bytes, and zeros where the input is too short
{
    uint8_t *block = calloc(n, 1);
    size_t have = n < in->left ? n : in->left;
    check(block, "no memory");
    memcpy(block, in->at, have);
    in->at += have, in->left -= have;
    return block;
}

static char *take_word(struct input *in, size_t max)           // up to its first 0, in a block that ends with that
{
    uint8_t *bytes = take(in, max + 1);
    bytes[max] = 0;
    char *word = strdup((char *)bytes);
    free(bytes);
    return word;
}

static size_t bits(const uint8_t *number, size_t size)
{
    size_t n = size * 8;
    while (n && !(number[size - 1 - (n - 1) / 8] >> (n - 1) % 8 & 1)) n--;
    return n;
}

static bool below(const uint8_t *a, int more, const uint8_t *b, size_t size)       // a + more < b: something had to be borrowed
{
    long borrowed = more;
    for (size_t i = size; i--;) borrowed = (borrowed + a[i] - b[i]) >> 8;
    return borrowed < 0;
}

// Which numbers are a key exchange, worked out in another way than in auth.c
static bool proper(const uint8_t generator[2], const uint8_t *prime, const uint8_t *key, size_t size)
{
    return size >= 64 && size <= 512 && prime[size - 1] & 1 && bits(prime, size) >= 512 && bits(key, size) > 1 &&
           below(key, 1, prime, size) && bits(generator, 2) > 1;
}

static void hostile_server(struct input *in)
{
    uint8_t *head = take(in, 4);
    size_t size = head[2] << 8 | head[3];
    uint8_t *prime = take(in, size), *key = take(in, size), *secret = take(in, size);
    char *user = take_word(in, 80), *password = take_word(in, 80);
    uint8_t *login = malloc(128), *public_key = malloc(size);
    memset(login, 0xee, 128);
    memset(public_key, 0xee, size);
    bool fine = proper(head, prime, key, size);
    if (!fine || size <= 128) {                                // the larger ones are too slow for a fuzzer: test/auth.c has them
        check(apple_response(user, password, head, prime, key, size, secret, login, public_key) == fine, "the right numbers");
        check(!fine || below(public_key, 0, prime, size), "our public key is below the prime");
    }
    for (size_t i = 0; !fine && i < 128; i++) check(login[i] == 0xee, "writes no login when it refuses");
    for (size_t i = 0; !fine && i < size; i++) check(public_key[i] == 0xee, "writes no key when it refuses");
    free(head), free(prime), free(key), free(secret), free(user), free(password), free(login), free(public_key);
}

static void honest_server(struct input *in)                    // it can open what we send: with its own private number
{
    static const char name[] = "sixteen letters.", word[] = "and sixteen more";
    uint8_t *head = take(in, 3), aes[16], block[16];
    size_t size = 64 + head[2] % 17;
    uint8_t *prime = take(in, size), *own = take(in, size), *secret = take(in, size), *generator = calloc(size, 1);
    uint8_t *key = malloc(size), *public_key = malloc(size), *login = malloc(128);
    prime[0] |= 0x80, prime[size - 1] |= 1;
    memcpy(generator + size - 2, head, 2);
    check(power_mod(key, generator, own, prime, size), "a power of the generator");
    if (proper(head, prime, key, size)) {
        check(apple_response(name, word, head, prime, key, size, secret, login, public_key), "takes an honest server");
        check(power_mod(key, public_key, own, prime, size), "a power of our key");
        md5(key, size, aes);
        aes128_encrypt(aes, (const uint8_t *)name, block);
        check(!memcmp(block, login, 16), "the server finds the user name");
        aes128_encrypt(aes, (const uint8_t *)word, block);
        check(!memcmp(block, login + 64, 16), "the server finds the password");
    }
    free(head), free(key), free(public_key), free(login), free(prime), free(own), free(secret), free(generator);
}

static uint64_t small(const uint8_t *number, size_t size)
{
    uint64_t n = 0;
    for (size_t i = 0; i < size; i++) n = n << 8 | number[i];
    return n;
}

static void powers(struct input *in)                           // of any numbers, also those that no server would send
{
    uint8_t *head = take(in, 1);
    size_t size = *head % 41;
    uint8_t *base = take(in, size), *a = take(in, size), *b = take(in, size), *modulus = take(in, size);
    uint8_t *x = malloc(size), *y = malloc(size);
    bool fine = power_mod(x, base, a, modulus, size);
    check(fine == (size && modulus[size - 1] & 1 && bits(modulus, size) > 1), "takes each odd modulus above 1");
    if (fine) {
        check(below(x, 0, modulus, size), "a power is below the modulus");
        if (size <= 8) {                                       // here plain arithmetic can do it as well
            unsigned __int128 n = small(modulus, size), result = 1, square = small(base, size) % n;
            for (uint64_t e = small(a, size); e; e >>= 1, square = square * square % n)
                if (e & 1) result = result * square % n;
            check(small(x, size) == result, "the power is right");
        }
        check(power_mod(x, x, b, modulus, size), "a power of a power");
        check(power_mod(y, base, b, modulus, size) && power_mod(y, y, a, modulus, size), "the same in the other order");
        check(!memcmp(x, y, size), "(g^a)^b = (g^b)^a");
    }
    free(head), free(base), free(a), free(b), free(modulus), free(x), free(y);
}

static void rest(struct input *in)                             // DES, MD5 and the VNC password
{
    uint8_t *key = take(in, 8), *block = take(in, 16), *out = malloc(16), *other = malloc(16);
    des_encrypt(key, block, out);
    for (int i = 0; i < 8; i++) key[i] = ~key[i] ^ (i & 1), block[i] = ~block[i];      // the lowest bit of a key byte is not used
    des_encrypt(key, block, other);
    for (int i = 0; i < 8; i++) check((out[i] ^ other[i]) == 0xff, "DES of the opposite is the opposite");

    char *word = take_word(in, 12);
    vnc_response(word, block, out);
    if (strlen(word) > 8) word[8] = 0;
    for (int i = 0; word[i]; i++) if (word[i] != (char)0x80) word[i] ^= 0x80;
    vnc_response(word, block, other);
    check(!memcmp(out, other, 16), "only eight characters count, and seven bits of each");

    size_t left = in->left;
    uint8_t *data = take(in, left);
    md5(data, left, out);
    free(key), free(block), free(out), free(other), free(word), free(data);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t n)
{
    static void (*const parts[])(struct input *) = { hostile_server, honest_server, powers, rest };
    if (n) parts[*data % 4](&(struct input){ data + 1, n - 1 });
    return 0;
}
