// Passwords: the pieces against published values and other libraries, both logins, and what they leave behind on the stack.
// Where it says "random", the wanted value is an MD5 over many results, made without any of our code: with hashlib and pow() of
// Python 3.12, and OpenSSL 3.0 for DES and AES, from the same random numbers.
// "auth DIRECTORY" also writes the numbers of the logins, and some more, as seeds for fuzz-auth.c.
#include "../src/core/core.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LARGEST 512                                            // of the numbers, in bytes

struct piece { const void *at; size_t size; };

static int failed;
static const char *seeds;                                      // the directory for them, or NULL

static void from_hex(uint8_t *to, const char *text)
{
    for (unsigned byte; sscanf(text, "%2x", &byte) == 1; text += 2) *to++ = byte;
}

static bool same(const char *what, const uint8_t *got, size_t n, const char *wanted)
{
    char text[33];
    for (size_t i = 0; i < n; i++) snprintf(text + 2 * i, 3, "%02x", got[i]);
    if (!strcmp(text, wanted)) return true;
    printf("FAILED %s: got %s, wanted %s\n", what, text, wanted);
    failed = 1;
    return false;
}

static void ok(bool good, const char *what)
{
    if (good) printf("ok %s\n", what);
}

static void expect(const char *what, long got, long wanted)
{
    if (got == wanted) printf("ok %s\n", what);
    else printf("FAILED %s: got %ld, wanted %ld\n", what, got, wanted);
    failed |= got != wanted;
}

static void keep_seed(const struct piece *piece)               // the last one is empty; the first byte: which part of the fuzzer
{
    static int count;
    char path[500];
    if (!seeds) return;
    snprintf(path, sizeof path, "%s/%03d", seeds, count++);
    FILE *file = fopen(path, "wb");
    if (!file) abort();
    for (; piece->at; piece++) fwrite(piece->at, 1, piece->size, file);
    fclose(file);
}

static uint64_t seed;

static uint64_t next(void)                                     // splitmix64
{
    uint64_t z = seed += 0x9e3779b97f4a7c15;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
    z = (z ^ z >> 27) * 0x94d049bb133111eb;
    return z ^ z >> 31;
}

// awkward: most of its words make a carry run on and on; in plain random numbers that hardly ever happens
static void number(uint8_t *to, size_t size, bool awkward)
{
    const uint64_t special[] = { 0, 1, 1ull << 63, ~0ull - 1, ~0ull, ~0ull };
    uint64_t word = 0;
    for (size_t i = 0; i < size; i++, word >>= 8) {
        if (i % 8 == 0) {
            uint64_t which = awkward ? next() % 8 : 7;
            word = which < 6 ? special[which] : next();
        }
        to[size - 1 - i] = word;
    }
}

static void add(uint8_t sum[16], const uint8_t *data, size_t n)
{
    static uint8_t both[16 + LARGEST];
    memcpy(both, sum, 16);
    memcpy(both + 16, data, n);
    md5(both, 16 + n, sum);
}

// ---- the pieces

static void test_md5(void)
{
    const char *const known[][2] = {                           // RFC 1321, A.5
        { "", "d41d8cd98f00b204e9800998ecf8427e" },
        { "a", "0cc175b9c0f1b6a831c399e269772661" },
        { "abc", "900150983cd24fb0d6963f7d28e17f72" },
        { "message digest", "f96b697d7cb7938d525a2f31aaf161d0" },
        { "abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b" },
        { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f" },
        { "12345678901234567890123456789012345678901234567890123456789012345678901234567890",
          "57edf4a22be3c955ac49da2e2107b67a" },
    };
    static uint8_t digest[16], data[300], all[sizeof data][16];
    bool good = true;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        md5(known[i][0], strlen(known[i][0]), digest);
        good &= same(known[i][0], digest, 16, known[i][1]);
    }
    ok(good, "MD5: the values of RFC 1321");
    for (size_t n = 0; n < sizeof data; n++) {
        for (size_t i = 0; i < n; i++) data[i] = 7 * i + n;
        md5(data, n, all[n]);
    }
    md5(all, sizeof all, digest);
    ok(same("MD5 of 0 to 299 bytes", digest, 16, "07078cab541bc45f0a66e2c0213a32f4"), "MD5 of 0 to 299 bytes");
}

typedef void cipher(const uint8_t *key, const uint8_t *in, uint8_t *out);

static void test_cipher(const char *name, cipher *encrypt, size_t size, const char *const known[][3], const char *random)
{
    uint8_t key[16], block[16], sum[16] = { 0 };
    char what[64];
    bool good = true;
    snprintf(what, sizeof what, "%s: published values", name);
    for (; (*known)[0]; known++) {
        from_hex(key, (*known)[0]);
        from_hex(block, (*known)[1]);
        encrypt(key, block, block);
        good &= same(what, block, size, (*known)[2]);
    }
    ok(good, what);
    for (int i = 0; i < 2000; i++) {
        number(key, size, false);
        number(block, size, false);
        encrypt(key, block, block);
        add(sum, block, size);
    }
    snprintf(what, sizeof what, "%s: 2000 random blocks", name);
    ok(same(what, sum, 16, random), what);
}

static void test_ciphers(void)
{
    const char *const des[][3] = {                             // NIST SP 800-17, table 4: uses every entry of S1 to S8
        { "7ca110454a1a6e57", "01a1d6d039776742", "690f5b0d9a26939b" },
        { "0131d9619dc1376e", "5cd54ca83def57da", "7a389d10354bd271" },
        { "07a1133e4a0b2686", "0248d43806f67172", "868ebb51cab4599a" },
        { "3849674c2602319e", "51454b582ddf440a", "7178876e01f19b2a" },
        { "04b915ba43feb5b6", "42fd443059577fa2", "af37fb421f8c4095" },
        { "0113b970fd34f2ce", "059b5e0851cf143a", "86a560f10ec6d85b" },
        { "0170f175468fb5e6", "0756d8e0774761d2", "0cd3da020021dc09" },
        { "43297fad38e373fe", "762514b829bf486a", "ea676b2cb7db2b7a" },
        { "07a7137045da2a16", "3bdd119049372802", "dfd64a815caf1a0f" },
        { "04689104c2fd3b2f", "26955f6835af609a", "5c513c9c4886c088" },
        { "37d06bb516cb7546", "164d5e404f275232", "0a2aeeae3ff4ab77" },
        { "1f08260d1ac2465e", "6b056e18759f5cca", "ef1bf03e5dfa575a" },
        { "584023641aba6176", "004bd6ef09176062", "88bf0db6d70dee56" },
        { "025816164629b007", "480d39006ee762f2", "a1f9915541020b56" },
        { "49793ebc79b3258f", "437540c8698f3cfa", "6fbf1cafcffd0556" },
        { "4fb05e1515ab73a7", "072d43a077075292", "2f22e49bab7ca1ac" },
        { "49e95d6d4ca229bf", "02fe55778117f12a", "5a6b612cc26cce4a" },
        { "018310dc409b26d6", "1d9d5c5018f728c2", "5f4c038ed12b2e41" },
        { "1c587f1c13924fef", "305532286d6f295a", "63fac0d034d9f793" },
        { 0 },
    };
    const char *const aes[][3] = {                             // FIPS 197, B and (edition of 2001) C.1; NIST SP 800-38A, F.1.1
        { "2b7e151628aed2a6abf7158809cf4f3c", "3243f6a8885a308d313198a2e0370734", "3925841d02dc09fbdc118597196a0b32" },
        { "000102030405060708090a0b0c0d0e0f", "00112233445566778899aabbccddeeff", "69c4e0d86a7b0430d8cdb78070b4c55a" },
        { "2b7e151628aed2a6abf7158809cf4f3c", "6bc1bee22e409f96e93d7e117393172a", "3ad77bb40d7a3660a89ecaf32466ef97" },
        { "2b7e151628aed2a6abf7158809cf4f3c", "ae2d8a571e03ac9c9eb76fac45af8e51", "f5d3d58503b9699de785895a96fdbaaf" },
        { "2b7e151628aed2a6abf7158809cf4f3c", "30c81c46a35ce411e5fbc1191a0a52ef", "43b1cd7f598ece23881b00e3ed030688" },
        { "2b7e151628aed2a6abf7158809cf4f3c", "f69f2445df4f9b17ad2b417be66c3710", "7b0c785e27e8ad3f8223207104725dd4" }, { 0 },
    };
    seed = 1;
    test_cipher("DES", des_encrypt, 8, des, "57d8e95c2322b842c68181dbdcde1e7c");
    seed = 2;
    test_cipher("AES-128", aes128_encrypt, 16, aes, "1c904ea59534db037a70092dfe1df5ae");
}

static void test_power_mod(void)
{
    const struct { size_t size; int count; const char *sum; } random[] = {
        { 8, 2000, "9b9b5c739f5bf7f8f193fb4a0ebba07d" },   { 13, 2000, "ff9e353d0f8f65b6c52344a83b6a2558" },
        { 24, 2000, "9f77217146967770d9ca6ef59c8346dd" },  { 64, 500, "3450fc656e9a4f113b274229df31afe2" },
        { 128, 100, "dc93a0bbc505ab6f61012220ce497471" },  { 256, 20, "6c4a672e5b22796a62b04e8420015fc9" },
        { 512, 4, "543c2cb4597b323bff6f6d4290567277" },
    };
    static uint8_t base[LARGEST + 1], exponent[LARGEST + 1], modulus[LARGEST + 1];
    long wrong = 0;
    for (int n = 3; n < 60; n += 2)
        for (int b = 0; b < 256; b += 3)
            for (int e = 0, power = 1; e < 20; e++, power = power * b % n) {
                *base = b, *exponent = e, *modulus = n;
                wrong += !power_mod(base, base, exponent, modulus, 1) || *base != power;
            }
    expect("powers: small ones, multiplied out; wrong", wrong, 0);

    for (size_t k = 0; k < sizeof random / sizeof *random; k++) {
        size_t size = seed = random[k].size;
        uint8_t sum[16] = { 0 };
        char what[64];
        for (int i = 0; i < random[k].count; i++) {
            number(base, size, i % 4);
            number(exponent, size, i % 4);
            number(modulus, size, i % 4);
            modulus[size - 1] |= 1;
            if (i % 8 == 1) memcpy(base, modulus, size), base[size - 1]--;         // the largest one below the modulus
            if (i < 8 && size < 40)
                keep_seed((struct piece[]){ { (uint8_t[]){ 2, size }, 2 }, { base, size }, { exponent, size }, { exponent, size },
                                            { modulus, size }, { 0 } });
            if (power_mod(base, base, exponent, modulus, size)) add(sum, base, size);              // false: the modulus was 1
        }
        snprintf(what, sizeof what, "powers: %d random ones of %zu bytes", random[k].count, size);
        ok(same(what, sum, 16, random[k].sum), what);
    }

    memset(modulus, 0xff, sizeof modulus);
    expect("powers: 513 bytes are too many", power_mod(base, base, exponent, modulus, 513), false);
    expect("powers: 0 bytes are too few", power_mod(base, base, exponent, modulus, 0), false);
    modulus[63] = 0xfe;
    expect("powers: refuses an even modulus", power_mod(base, base, exponent, modulus, 64), false);
    memset(modulus, 0, 64);
    expect("powers: refuses the modulus 0", power_mod(base, base, exponent, modulus, 64), false);
    modulus[63] = 1;
    expect("powers: refuses the modulus 1", power_mod(base, base, exponent, modulus, 64), false);
}

// ---- the logins

static void test_vnc(void)
{
    // Password, challenge, response. The first eight are the examples in John the Ripper (vnc_fmt_plug.c), which reads such pairs
    // from recorded connections; the last one is from OpenSSL. noVNC 1.6.0 gives the same responses.
    const char *const known[][3] = {
        { "1234567890", "2f7532b3efd17eea5dd3a0949ffdf1d8", "0eb42d4d9ac1ef1b6ef6647b9594a621" },
        { "123", "7963f9bb7ba6a42a085763808156f570", "475b10d05648e4110d77f03916106f98" },
        { "pass1234", "84076f040550eea9341967633b5f3855", "dd96d21781a70da49443279975404dd0" },
        { "pass1234", "6eff78767762ad104e52a2e15fda3a1a", "c448c3c4ba7218ebac29fd6623e85bac" },
        { "Password", "0805b790b58e967f2a350a0c99de3881", "aecb26faeaaa62d79636a5934bac1078" },
        { "openwall", "addc021f444f999b8e27144c0dce7389", "afaf1bb57588784333962a124668a2c6" },
        { "openwall", "1d03c57f2dffcc72a5ae3ad559c9c3db", "547b7a6f36a154db03a2575c6f2a4ec5" },
        { "pass\xc2\xa3", "84076f040550eea9341967633b5f3855", "807575689582379f7d807f736de9e434" },
        { "", "000102030405060708090a0b0c0d0e0f", "491e890de9ace932838a49792f2213f3" },
    };
    uint8_t block[16];
    bool good = true;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        const char *word = known[i][0];
        from_hex(block, known[i][1]);
        keep_seed((struct piece[]){ { (uint8_t[]){ 3 }, 1 }, { block, 8 }, { block, 16 }, { word, strlen(word) }, { 0 } });
        vnc_response(word, block, block);
        good &= same(word, block, 16, known[i][2]);
    }
    ok(good, "VNC password: published values");
}

static const char *const user = "anna", *const password = "correct horse";
static struct { uint8_t prime[LARGEST + 1], key[LARGEST + 1], secret[LARGEST + 1], login[128], public_key[LARGEST + 1]; } mac;

static void mac_numbers(size_t size, uint64_t from)
{
    seed = from;
    number(mac.prime, size, false);
    mac.prime[0] |= 0x80;
    mac.prime[size - 1] |= 1;
    if (size == 128)                                           // the second group of RFC 2409: a real prime
        from_hex(mac.prime, "ffffffffffffffffc90fdaa22168c234c4c6628b80dc1cd129024e088a67cc74020bbea63b139b22514a08798e3404dd"
                            "ef9519b3cd3a431b302b0a6df25f14374fe1356d6d51c245e485b576625e7ec6f44c42e9a637ed6b0bff5cb6f406b7ed"
                            "ee386bfb5a899fa5ae9f24117c4b1fe649286651ece65381ffffffffffffffff");
    number(mac.key, size, false);
    mac.key[0] &= 0x7f;
    number(mac.secret, size, false);
}

static bool mac_login(const char *name, const char *word, int generator, size_t size)
{
    const uint8_t two_bytes[2] = { generator >> 8, generator };
    memset(mac.login, 0xee, sizeof mac.login);
    memset(mac.public_key, 0xee, sizeof mac.public_key);
    return apple_response(name, word, two_bytes, mac.prime, mac.key, size, mac.secret, mac.login, mac.public_key);
}

static void keep_login(const char *name, const char *word, int generator, size_t size)
{
    char words[2][81] = { 0 };
    snprintf(words[0], sizeof *words, "%.80s", name);
    snprintf(words[1], sizeof *words, "%.80s", word);
    struct piece all[] = { { (uint8_t[]){ 0, generator >> 8, generator, size >> 8, size }, 5 }, { mac.prime, size },
                           { mac.key, size }, { mac.secret, size }, { words, sizeof words }, { 0 } };
    keep_seed(all);
    if (size < 64 || size > 80) return;
    all[0] = (struct piece){ (uint8_t[]){ 1, generator >> 8, generator, size - 64 }, 4 };
    keep_seed(all);
}

static void test_mac(void)
{
    // MD5 of all that noVNC 1.6.0 sends for the same numbers: the login and its public key. A program written in Python from the
    // documents gives the same. With other numbers auth.c was compared with libvncclient 0.9.15 and gtk-vnc 1.3.1, byte for byte.
    char wide[200];                                            // 63 of these characters and a 0 are what fits
    memset(wide, 'w', sizeof wide);
    wide[199] = 0;
    const struct { size_t size; uint64_t seed; const char *name, *word, *sum, *what; } known[] = {
        { 128, 128, user, password, "3faedc9ca738bd0bcb55f663f887938d", "Mac login: 128 bytes" },
        { 128, 1279, user, password, "97d0efb6d1223f32e025a043b3f32060", "Mac login: the shared secret begins with a zero" },
        { 128, 1478, user, password, "3c404d99b07ffab0df74713567962adc", "Mac login: our public key begins with a zero" },
        { 64, 64, user, password, "f579989a30ed663b1f377168e5477551", "Mac login: 64 bytes" },
        { 65, 65, user, password, "b89dc75bd504118720733d11b8044e25", "Mac login: 65 bytes" },
        { 100, 100, user, password, "397dfb88468aeeae56939283532cc39c", "Mac login: 100 bytes" },
        { 256, 256, user, password, "111c9cff49262df443df3f88655cb891", "Mac login: 256 bytes" },
        { 512, 512, user, password, "f551afd98fe06f913b7adb5a0725db1a", "Mac login: 512 bytes" },
        { 64, 1, wide, wide, "f8a2cc11faa0dec3f58d2a51446d35f6", "Mac login: cuts long words" },
        { 64, 2, "", "", "82be4ba595e78c73ac645ab263853eda", "Mac login: empty words" },
        { 64, 3, "b\xc3\xbcro", "Pa55w\xc3\xb6rd", "452ed4a5963928de61b9274f434d3f5d", "Mac login: words with an umlaut" },
    };
    static uint8_t all[128 + LARGEST], sum[16];
    long too_long = 0;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        size_t size = known[i].size;
        mac_numbers(size, known[i].seed);
        keep_login(known[i].name, known[i].word, 2, size);
        if (!mac_login(known[i].name, known[i].word, 2, size)) memset(mac.login, 0, 128);
        memcpy(all, mac.login, 128);
        memcpy(all + 128, mac.public_key, size);
        md5(all, 128 + size, sum);
        ok(same(known[i].what, sum, 16, known[i].sum), known[i].what);
        too_long += mac.public_key[size] != 0xee;
    }
    expect("Mac login: writes nothing behind our public key", too_long, 0);
}

static void takes(const char *what, int generator, size_t size)
{
    keep_login(user, password, generator, size);
    expect(what, mac_login(user, password, generator, size), true);
}

static void refuses(const char *what, int generator, size_t size)                  // and then it writes nothing
{
    keep_login(user, password, generator, size);
    bool wrong = mac_login(user, password, generator, size);
    for (size_t i = 0; i < 128; i++) wrong |= mac.login[i] != 0xee || mac.public_key[i] != 0xee;
    expect(what, wrong, false);
}

static void test_mac_refuses(void)
{
    mac_numbers(128, 1);
    takes("Mac login: takes the generator 5", 5, 128);
    takes("Mac login: takes the generator 256", 256, 128);
    refuses("Mac login: refuses the generator 0", 0, 128);
    refuses("Mac login: refuses the generator 1", 1, 128);

    memset(mac.key, 0, 128);
    refuses("Mac login: refuses the key 0", 2, 128);
    mac.key[127] = 1;
    refuses("Mac login: refuses the key 1", 2, 128);
    mac.key[127] = 2;
    takes("Mac login: takes the key 2", 2, 128);
    memcpy(mac.key, mac.prime, 128);
    mac.key[127] -= 2;
    takes("Mac login: takes the key prime - 2", 2, 128);
    mac.key[127]++;
    refuses("Mac login: refuses the key prime - 1", 2, 128);
    mac.key[127]++;
    refuses("Mac login: refuses the key prime", 2, 128);
    memset(mac.key, 0xff, 128);
    refuses("Mac login: refuses a key above the prime", 2, 128);

    mac_numbers(128, 1);
    mac.prime[127]--;
    refuses("Mac login: refuses an even modulus", 2, 128);
    memset(mac.prime, 0, 64);
    memset(mac.key, 0, 65);
    mac.prime[64] = 0x80, mac.prime[127] = 1;
    takes("Mac login: takes a modulus of 512 bits", 2, 128);
    mac.prime[64] = 0x7f;
    refuses("Mac login: refuses a modulus of 511 bits", 2, 128);
    mac_numbers(63, 1);
    refuses("Mac login: refuses 63 bytes", 2, 63);
    mac_numbers(513, 1);
    refuses("Mac login: refuses 513 bytes", 2, 513);
    refuses("Mac login: refuses 0 bytes", 2, 0);
}

// ---- what stays on the stack: the same login with two passwords and two private keys has to leave the same bytes there

const char *__asan_default_options(void) { return "detect_stack_use_after_return=0"; }     // else ASan moves variables elsewhere

static uint8_t stack[1 << 17] __attribute__((aligned(1 << 12))), before[sizeof stack];
static size_t top;                                             // what is below it belonged to the login
static char word[9];

static void careless(void)
{
    volatile char copy[64];
    for (size_t i = 0; i < sizeof copy; i++) copy[i] = word[i % 8];
}

static void log_in_vnc(void)
{
    static const uint8_t challenge[16];                        // auth.c uses it as a password, and this is an empty one
    vnc_response(word, challenge, mac.login);
}

static void log_in_mac(void) { mac_login(user, word, 2, 128); }

static size_t __attribute__((noinline)) further_down(void (*work)(void))
{
    volatile uint8_t room[1024];                               // work begins below it, where the stack is clean
    room[0] = 0;
    work();
    return (uintptr_t)room - (uintptr_t)stack;
}

static long left_behind(void (*work)(void))
{
    uint8_t *ours = (uint8_t *)__builtin_frame_address(0) - 512;
    static volatile int pass;                                  // in a register it would end up on the stack too
    long differ = 0;
    for (pass = 0; pass < 2; pass++) {
        memcpy(word, pass ? "Wrong999" : "Correct1", sizeof word);
        seed = pass;
        number(mac.secret, 128, false);
        for (volatile uint8_t *p = stack; p < ours; p++) *p = 0;
        top = further_down(work);
        for (volatile uint8_t *p = stack; p < stack + top; p++) {
            if (pass) differ += *p != before[p - stack];
            else before[p - stack] = *p;
        }
    }
    return differ;
}

static void *test_stack(void *unused)                          // a thread: here we know where the stack is
{
    mac_numbers(128, 1);
    expect("stack: a careless function leaves its copy there", left_behind(careless), 64);
    expect("stack: a VNC password leaves nothing", left_behind(log_in_vnc), 0);
    expect("stack: a Mac login leaves nothing", left_behind(log_in_mac), 0);
    size_t untouched = 0;
    while (untouched < top && !before[untouched]) untouched++;
    expect("stack: a Mac login needs less than 8 KB", top - untouched > 1024 && top - untouched < 8192, true);
    return unused;
}

int main(int argc, char **argv)
{
    if (argc > 1) seeds = argv[1];
    test_md5();
    test_ciphers();
    test_power_mod();
    test_vnc();
    test_mac();
    test_mac_refuses();

    pthread_attr_t attr;
    pthread_t id;
    pthread_attr_init(&attr);
    bool runs = !pthread_attr_setstack(&attr, stack, sizeof stack) && !pthread_create(&id, &attr, test_stack, NULL);
    expect("stack: its thread runs", runs && !pthread_join(id, NULL), true);
    return failed;
}
