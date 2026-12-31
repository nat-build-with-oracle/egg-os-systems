// A stranger, and then somebody who is logged in, sends anything at all. The cryptography is not in here: with the real one no try would ever get
// past the first seal. In its place stand functions that lock nothing, so what the fuzzer writes is what ssh.c reads.
//
// The input is a list of steps: MESSAGE and two bytes with its length, then the message, which gets into a good packet here; or RAW, the same
// without a packet; or one of the things that the caller of ssh.c does. test/ssh.c writes the first ones, and test/seeds-ssh has those of OpenSSH.
#include "../src/core/ssh.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#define MLK_CONFIG_PARAMETER_SET 768
#include "mlkem_native.h"
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#include "crypto/sha256_i.h"

static bool proven;                                            // a signature was right

static void make(uint8_t *to, size_t n, const uint8_t *from) { for (size_t i = 0; i < n; i++) to[i] = (uint8_t)(from[i % 32] + 1); }
uint64_t crypto_chacha20_djb(uint8_t *to, const uint8_t *from, size_t n, const uint8_t key[32], const uint8_t nonce[8], uint64_t at)
{
    (void)key, (void)nonce, (void)at;
    if (!from) memset(to, 0, n);
    else memmove(to, from, n);
    return 0;
}
void crypto_poly1305(uint8_t mac[16], const uint8_t *m, size_t n, const uint8_t key[32]) { (void)m, (void)n, (void)key, memset(mac, 0, 16); }
void crypto_wipe(void *at, size_t n) { memset(at, 0, n); }
int crypto_verify16(const uint8_t a[16], const uint8_t b[16]) { return memcmp(a, b, 16) ? -1 : 0; }
int crypto_verify32(const uint8_t a[32], const uint8_t b[32]) { return memcmp(a, b, 32) ? -1 : 0; }
void crypto_x25519_public_key(uint8_t open[32], const uint8_t secret[32]) { make(open, 32, secret); }
void crypto_x25519(uint8_t shared[32], const uint8_t mine[32], const uint8_t theirs[32]) { (void)mine, memcpy(shared, theirs, 32); }
void crypto_ed25519_key_pair(uint8_t secret[64], uint8_t open[32], uint8_t seed[32]) { make(secret, 64, seed), make(open, 32, seed); }
void crypto_ed25519_sign(uint8_t to[64], const uint8_t secret[64], const uint8_t *m, size_t n) { (void)secret, (void)n, make(to, 64, m); }
int crypto_ed25519_check(const uint8_t signature[64], const uint8_t open[32], const uint8_t *m, size_t n)
{
    volatile uint8_t sum = open[31];
    for (size_t i = 0; i < n; i++) sum ^= m[i];                // all of it has to be there: the sanitizer looks
    proven = signature[0] != 0;
    return proven ? 0 : -1;
}
void sha256_init(struct sha256_state *h) { memset(h, 0, sizeof *h); }
int sha256_process(struct sha256_state *h, const unsigned char *in, unsigned long n)
{
    for (unsigned long i = 0; i < n; i++) h->buf[i % 32] ^= in[i];
    return 0;
}
int sha256_done(struct sha256_state *h, unsigned char *out) { memcpy(out, h->buf, 32); return 0; }
int PQCP_MLKEM_NATIVE_MLKEM768_enc_derand(uint8_t ct[1088], uint8_t ss[32], const uint8_t pk[1184], const uint8_t coins[32])
{
    make(ct, 1088, coins), make(ss, 32, pk);
    return pk[0] == 0xff ? -1 : 0;
}

static struct ssh s;
static uint64_t opened, sent;                                  // bytes that the client gave room for, and those that came
static bool locked, answered_first;                            // the output is locked from its first NEWKEYS on

static void must(bool right) { if (!right) abort(); }
static uint32_t number_at(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static void random_numbers(void *to, size_t n) { memset(to, 0x5a, n); }

static void rules(void)                                        // what is always true
{
    must(s.state != SSH_INSIDE || proven);
    must(s.out_n <= sizeof s.out && s.typed_n <= sizeof s.typed && s.in_n <= SSH_PACKET);
    must(s.channel == CHANNEL_NONE || s.typed_n + s.eaten + s.window_in == SSH_TYPED);
    must(s.wants == SSH_NOTHING || proven);
    must(memchr(s.command, 0, sizeof s.command));
}

static void read_all(void)                                     // everything that the server sends: whole packets, of the right form
{
    const uint8_t *from;
    for (size_t n; (n = ssh_give(&s, &from));) {
        size_t at = 0;
        if (!answered_first) {
            while (from[at++] != '\n') must(at < n);
            answered_first = true;
        }
        while (at < n) {
            must(n - at >= 16);
            const uint32_t length = number_at(from + at);
            const uint8_t *p = from + at;
            must(length >= 12 - 4 && length <= n - at - 4 && p[4] >= 4 && p[4] + 2u <= length && (length + (locked ? 0 : 4)) % 8 == 0);
            at += 4 + length + (locked ? 16 : 0);
            must(at <= n);
            if (p[5] == 21) locked = true;
            if (p[5] == 94) sent += number_at(p + 10);
        }
        ssh_given(&s, n);
        rules();
    }
    must(sent <= opened);
}

static void give(const uint8_t *from, size_t n)
{
    while (n) {
        const size_t taken = ssh_take(&s, from, n);
        must(taken <= n);
        from += taken, n -= taken;
        rules();
        if (taken || ssh_work(&s)) continue;
        read_all();                                            // then this was what it waited for
        const size_t now = ssh_take(&s, from, n);
        must(now);
        from += now, n -= now;
    }
}

static void message(const uint8_t *from, size_t n)
{
    static uint8_t p[5000];
    const bool lock = s.lock_in.on;
    size_t padding = 8 - (n + (lock ? 1 : 5)) % 8;
    if (padding < 4) padding += 8;
    p[0] = 0, p[1] = 0, p[2] = (uint8_t)((1 + n + padding) >> 8), p[3] = (uint8_t)(1 + n + padding), p[4] = (uint8_t)padding;
    memcpy(p + 5, from, n);
    memset(p + 5 + n, 0, padding + 16);
    if (n > 9 && from[0] == 90 && s.state == SSH_INSIDE && s.channel == CHANNEL_NONE) {                 // what the session starts with
        const uint32_t kind = number_at(from + 1);
        if (kind == 7 && n >= 24) opened = number_at(from + 16);
    }
    if (n >= 9 && from[0] == 93) opened += number_at(from + 5);
    while (ssh_work(&s)) { }
    give(p, 5 + n + padding + (lock ? 16 : 0));
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t n)
{
    static struct ssh_key keys[2];
    static struct ssh_host host;
    uint8_t seed[32] = { 1 };
    memset(keys[0].key, 'a', 32), memset(keys[1].key, 'b', 32);
    ssh_host_make(&host, seed);
    proven = locked = answered_first = false, opened = sent = 0;
    ssh_start(&s, &host, keys, 2, random_numbers);
    if (n && *data++ & 1) give((const uint8_t *)"SSH-2.0-x\r\n", 11);
    n -= n > 0;
    while (n) {
        const uint8_t step = *data++;
        n--;
        char text[3000];
        if (step < 2) {                                        // MESSAGE, RAW
            if (n < 2) break;
            size_t k = (size_t)(data[0] << 8 | data[1]);
            data += 2, n -= 2;
            if (k > n) k = n;
            if (step) give(data, k);
            else message(data, k);
            data += k, n -= k;
        } else if (step < 3) {
            read_all();
        } else if (step < 64) {
            const int got = ssh_typed(&s, text, step * 40);
            must(got >= -1 && got <= step * 40);
        } else if (step < 128) {
            memset(text, 'x', sizeof text);
            must(ssh_print(&s, text, (step - 63u) * 40) <= (step - 63u) * 40);
        } else if (step < 132) {
            ssh_finish(&s, step);
        } else if (step < 140) {
            ssh_ask(&s);
        } else if (step == 140) {
            ssh_hang_up(&s, "why");
        }
        rules();
    }
    while (ssh_work(&s)) { }
    read_all();
    ssh_wipe(&s);
    return 0;
}
