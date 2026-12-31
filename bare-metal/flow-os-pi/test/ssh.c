// The pieces of ssh.c: the cryptography below it with the numbers of its RFCs, then a client that does everything that a real one never would.
// That one is no judge of the encryption itself, because it takes its keys out of the server's struct: the real clients are, in ssh.py.
// "ssh DIRECTORY" writes what this client says as seeds for fuzz-ssh.c.
#include "../src/core/ssh.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failed;

static void check(bool right, const char *what)
{
    printf("%s %s\n", right ? "ok" : "FAILED", what);
    failed |= !right;
}

static size_t hex(uint8_t *to, const char *from)
{
    size_t n = 0;
    for (; *from; from += 2) sscanf(from, "%2hhx", &to[n++]);
    return n;
}

static bool is_hex(const uint8_t *got, const char *wanted)
{
    uint8_t want[1200];
    return !memcmp(got, want, hex(want, wanted));
}

// ---- the published numbers

static void vectors(void)
{
    uint8_t a[64], b[64], c[1200], out[1200], secret[64], open[32], seed[32];
    ssh_sha256(out, "abc", 3);
    check(is_hex(out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "SHA-256, FIPS 180-4: abc");
    ssh_sha256(out, "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56);
    check(is_hex(out, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), "SHA-256: two blocks");

    hex(a, "a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
    hex(b, "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
    crypto_x25519(out, a, b);
    check(is_hex(out, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"), "X25519, RFC 7748 section 5.2");
    hex(a, "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    crypto_x25519_public_key(out, a);
    check(is_hex(out, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a"), "X25519, RFC 7748 section 6.1");

    hex(seed, "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb");
    crypto_ed25519_key_pair(secret, open, seed);
    crypto_ed25519_sign(out, secret, (const uint8_t *)"\x72", 1);
    check(is_hex(open, "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c") &&
          is_hex(out, "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"),
          "Ed25519, RFC 8032 section 7.1, test 2");
    out[40] ^= 1;
    check(crypto_ed25519_check(out, open, (const uint8_t *)"\x72", 1), "and not with one other bit");

    memset(c, 0, 64);                                          // the text, the key and the nonce: all zeros
    crypto_chacha20_djb(out, c, 64, c, c, 0);
    check(is_hex(out, "76b8e0ada0f13d90405d6ae55386bd28bdd219b8a08ded1aa836efcc8b770dc7da41597c5157488d7724e03fb8d84a376a43b8f41518a11cc387b669b2ee6586"),
          "ChaCha20, RFC 8439 A.1, test 1");
    hex(a, "85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
    crypto_poly1305(out, (const uint8_t *)"Cryptographic Forum Research Group", 34, a);
    check(is_hex(out, "a8061dc1305136c6c22b8baf0c0127a9"), "Poly1305, RFC 8439 section 2.5.2");
}

// ---- the client

struct bytes { uint8_t at[SSH_PACKET + 100]; size_t n; };

static struct ssh s;
static struct ssh_host host;
static struct ssh_key keys[4];
static uint8_t secrets[4][64];                                 // the halves that belong to them
static struct ssh_lock out, in;                                // how the client locks, and how the server does
static size_t piece;                                           // so many bytes at once
static struct bytes heard;                                     // the last answer
static struct bytes lists, half;                               // and the server's part of the last key exchange: messages 20 and 31
static uint8_t held[200000];                                   // packets that are written, and go out later all in one piece
static size_t held_n;
static bool hold;
static uint8_t kinds[4000];                                    // of all answers since listen()
static int answers, printed;
static bool strict, well;                                      // well: every packet of the server was a good one
static FILE *record;

static void numbers(void *to, size_t n)                        // the same ones each time
{
    static uint32_t v = 1;
    for (uint8_t *b = to; n--;) v = v * 1103515245 + 12345, *b++ = (uint8_t)(v >> 16);
}

static void number(uint8_t *to, uint32_t v) { for (int i = 0; i < 4; i++) to[i] = (uint8_t)(v >> (24 - 8 * i)); }
static uint32_t number_at(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

static void add(struct bytes *b, const void *from, size_t n) { memcpy(b->at + b->n, from, n), b->n += n; }
static void add_byte(struct bytes *b, int v) { b->at[b->n++] = (uint8_t)v; }
static void add_number(struct bytes *b, uint32_t v) { number(b->at + b->n, v), b->n += 4; }
static void add_string(struct bytes *b, const void *from, size_t n) { add_number(b, (uint32_t)n), add(b, from, n); }
static void add_text(struct bytes *b, const char *t) { add_string(b, t, strlen(t)); }

static void lock_bytes(const struct ssh_lock *l, int half, uint64_t from, uint8_t *at, size_t n)
{
    uint8_t nonce[8] = { 0 };
    number(nonce + 4, l->number);
    crypto_chacha20_djb(at, at, n, l->key + half, nonce, from);
}

static void tag(const struct ssh_lock *l, const uint8_t *packet, size_t n, uint8_t to[16])
{
    uint8_t key[32] = { 0 };
    lock_bytes(l, 0, 0, key, sizeof key);
    crypto_poly1305(to, packet, n, key);
}

static void listen(void)                                       // takes everything that the server sends
{
    const uint8_t *from;
    static uint8_t got[SSH_OUT];
    for (size_t n; (n = ssh_give(&s, &from));) {
        memcpy(got, from, n);
        ssh_given(&s, n);
        for (size_t at = 0; at < n;) {
            if (n - at > 8 && !memcmp(got + at, "SSH-2.0-", 8)) {
                while (got[at++] != '\n') { }
                continue;
            }
            uint8_t *p = got + at, length[4], seal[16];
            const bool locked = in.on;
            memcpy(length, p, 4);
            if (in.on) lock_bytes(&in, 32, 0, length, 4);
            const size_t all = number_at(length) + 4;
            if (all > n - at) { well = false; return; }
            if (in.on) {
                tag(&in, p, all, seal);
                well = well && !crypto_verify16(seal, p + all);
                lock_bytes(&in, 0, 1, p + 4, all - 4);
            }
            well = well && (all - (in.on ? 4 : 0)) % 8 == 0 && all >= 12 && p[4] >= 4 && p[4] + 6u <= all;
            in.number++;
            heard.n = 0;
            add(&heard, p + 5, all - 5 - p[4]);
            kinds[answers++ % (int)sizeof kinds] = heard.at[0];
            if (heard.at[0] == 20) lists = heard;
            if (heard.at[0] == 31) half = heard;
            if (heard.at[0] == 94) printed += (int)number_at(heard.at + 5);
            if (heard.at[0] == 21) {                           // NEWKEYS
                memcpy(in.key, s.lock_out.key, sizeof in.key);
                in.on = true;
                if (strict) in.number = 0;
            }
            at += all + (locked ? 16 : 0);
        }
    }
}

static void give(const uint8_t *from, size_t n)
{
    while (n) {
        size_t k = piece && piece < n ? piece : n, taken = ssh_take(&s, from, k);
        from += taken, n -= taken;
        if (taken) continue;
        if (!ssh_work(&s)) listen();
    }
    while (ssh_work(&s)) { }
}

static void send(const struct bytes *m)                        // in a packet
{
    static uint8_t p[SSH_PACKET + 200];
    const size_t counted = m->n + (out.on ? 1 : 5);
    size_t padding = 8 - counted % 8;
    if (padding < 4) padding += 8;
    number(p, (uint32_t)(1 + m->n + padding));
    p[4] = (uint8_t)padding;
    memcpy(p + 5, m->at, m->n);
    memset(p + 5 + m->n, 'p', padding);
    size_t n = 5 + m->n + padding;
    if (record) fputc(0, record), fputc((int)(m->n >> 8), record), fputc((int)(m->n & 255), record), fwrite(m->at, 1, m->n, record);
    if (out.on) {
        lock_bytes(&out, 32, 0, p, 4);
        lock_bytes(&out, 0, 1, p + 4, n - 4);
        tag(&out, p, n, p + n);
        n += 16;
    }
    out.number++;
    if (m->at[0] == 21) {
        memcpy(out.key, s.next_in, sizeof out.key);
        out.on = true;
        if (strict) out.number = 0;
    }
    if (hold) { memcpy(held + held_n, p, n), held_n += n; return; }
    give(p, n);
    listen();
}

static void let_go(void) { hold = false, give(held, held_n), held_n = 0, listen(); }

static bool answered(int kind) { for (int i = 0; i < answers; i++) if (kinds[i] == kind) return true; return false; }
static bool over(const char *why) { return s.state == SSH_OVER && s.why && !strcmp(s.why, why); }

static struct bytes *say(int kind)                             // a new message: more gets added to it, then send(m)
{
    static struct bytes m;
    m.n = 0;
    add_byte(&m, kind);
    answers = 0;
    return &m;
}

static const char *ciphers = "aes128-ctr,chacha20-poly1305@openssh.com";

static struct bytes *say_lists(const char *kex, const char *host_key, int guess)
{
    struct bytes *m = say(20);
    add(m, "0123456789abcdef", 16);
    add_text(m, kex);
    add_text(m, host_key);
    for (int i = 0; i < 2; i++) add_text(m, ciphers);
    for (int i = 0; i < 2; i++) add_text(m, "hmac-sha1");
    for (int i = 0; i < 2; i++) add_text(m, "zlib,none");
    for (int i = 0; i < 2; i++) add_text(m, "");
    add_byte(m, guess);
    add_number(m, 0);
    return m;
}

#define STRICT "curve25519-sha256,kex-strict-c-v00@openssh.com"

static struct bytes *say_half(size_t n)
{
    uint8_t secret[32], open[32];
    numbers(secret, sizeof secret);
    crypto_x25519_public_key(open, secret);
    struct bytes *m = say(30);
    add_number(m, (uint32_t)n);
    add(m, open, 32);
    for (size_t i = 32; i < n; i++) add_byte(m, 0);
    return m;
}

static struct bytes *say_hybrid(int filled)                    // ML-KEM's half first, all bytes the same: 0 is a good one
{
    struct bytes *m = say_half(1216);
    memmove(m->at + 5 + 1184, m->at + 5, 32);
    memset(m->at + 5, filled, 1184);
    return m;
}

// Each one goes on from the one before it
static void to_version(int accepted)
{
    ssh_start(&s, &host, keys, accepted, numbers);
    memset(&in, 0, sizeof in), memset(&out, 0, sizeof out);
    strict = well = true, answers = printed = 0;
    give((const uint8_t *)"SSH-2.0-test of ours\r\n", 22);
    listen();
}

static void to_half(int accepted) { to_version(accepted), send(say_lists(STRICT, "ssh-ed25519", 0)); }
static void to_keys(int accepted) { to_half(accepted), send(say_half(32)), send(say(21)); }

static void to_service(int accepted)
{
    to_keys(accepted);
    struct bytes *m = say(5);
    add_text(m, "ssh-userauth");
    send(m);
}

static struct bytes *say_login(int key, const char *kind, const char *signature_kind, const char *service, bool with_signature)
{
    struct bytes *m = say(50), blob = { .n = 0 }, all = { .n = 0 };
    add_text(m, "somebody");
    add_text(m, service);
    add_text(m, "publickey");
    add_byte(m, with_signature);
    add_text(m, kind);
    add_text(&blob, "ssh-ed25519");
    add_string(&blob, keys[key].key, 32);
    add_string(m, blob.at, blob.n);
    if (!with_signature) return m;
    uint8_t signature[64];
    add_string(&all, s.session, 32);
    add(&all, m->at, m->n);
    crypto_ed25519_sign(signature, secrets[key], all.at, all.n);
    blob.n = 0;
    add_text(&blob, signature_kind);
    add_string(&blob, signature, 64);
    add_string(m, blob.at, blob.n);
    return m;
}

static struct bytes *login(int key) { return say_login(key, "ssh-ed25519", "ssh-ed25519", "ssh-connection", true); }
static void to_inside(void) { to_service(1), send(login(0)); }

static struct bytes *say_open(const char *kind, uint32_t window, uint32_t most)
{
    struct bytes *m = say(90);
    add_text(m, kind);
    add_number(m, 7);
    add_number(m, window);
    add_number(m, most);
    return m;
}

static struct bytes *say_request(const char *kind, bool answer, const char *more)
{
    struct bytes *m = say(98);
    add_number(m, 0);
    add_text(m, kind);
    add_byte(m, answer);
    if (more) add_text(m, more);
    return m;
}

static struct bytes *say_data(int kind, const char *data, size_t n)
{
    struct bytes *m = say(kind);
    add_number(m, 0);
    if (kind == 95) add_number(m, 1);
    add_string(m, data, n);
    return m;
}

static struct bytes *say_adjust(uint32_t more)
{
    struct bytes *m = say(93);
    add_number(m, 0);
    add_number(m, more);
    return m;
}

static struct bytes *say_about_session(int kind) { struct bytes *m = say(kind); add_number(m, 0); return m; }

static void to_session(uint32_t window, uint32_t most) { to_inside(), send(say_open("session", window, most)); }
static void to_shell(uint32_t window, uint32_t most) { to_session(window, most), send(say_request("shell", true, NULL)); }

// ---- what it tries

static void first_line(void)
{
    static const struct { const char *line, *what; bool good; } lines[] = {
        { "SSH-2.0-x\r\n", "the shortest version", true }, { "SSH-2.0-x y\n", "a line without \\r", true },
        { "SSH-1.5-x\r\n", "ssh of 1995", false }, { "GET / HTTP/1.1\r\n", "a web browser", false }, { "\r\n", "an empty line", false }, { "ssh-2.0-x\r\n", "small letters", false },
    };
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        ssh_start(&s, &host, keys, 1, numbers);
        give((const uint8_t *)lines[i].line, strlen(lines[i].line));
        check(lines[i].good ? s.state == SSH_OUTSIDE && s.greeted : over("it speaks no ssh"), lines[i].what);
    }
    ssh_start(&s, &host, keys, 1, numbers);
    check(s.key < 0, "nobody has come in yet");
    give((const uint8_t *)"SSH-2.0-a\0b\r\n", 13);
    check(over("it speaks no ssh"), "a 0 in the first line");
    char line[300] = "SSH-2.0-";
    memset(line + 8, 'x', 247);
    ssh_start(&s, &host, keys, 1, numbers);
    give((const uint8_t *)line, 255);
    give((const uint8_t *)"\n", 1);
    check(s.greeted, "the longest line");
    ssh_start(&s, &host, keys, 1, numbers);
    line[255] = 'x';
    give((const uint8_t *)line, 256);
    check(over("it speaks no ssh"), "one that never ends");
}

static void exchange(void)
{
    to_half(1);
    check(s.kex == KEX_HALF && s.strict && well, "both lists");
    send(say_half(32));
    check(answered(31) && answered(21) && well, "the server answers with its half and with new keys");
    send(say(21));
    check(s.lock_in.on && !s.lock_in.number && !s.lock_out.number && s.kex == KEX_NONE, "strict: the numbers of both sides begin at 0 again");
    uint8_t zero[128] = { 0 };
    check(!memcmp(s.once, zero, 32) && !memcmp(s.secret, zero, 32) && !memcmp(s.shared, zero, sizeof s.shared) && !memcmp(s.next_in, zero, 64) &&
          !memcmp(s.hash, zero, sizeof s.hash), "nothing of the secrets stays behind");

    static const char *const first_only = "something else in the middle of a key exchange";
    static const int ignored[] = { 2, 3, 4 };
    bool right = true;
    for (size_t i = 0; i < 3; i++)                             // before the lists, before the half, before the new keys
        for (int k = 0; k < 3; k++) {
            if (i == 0) to_version(1);
            else to_half(1);
            if (i == 2) send(say_half(32));
            struct bytes *m = say(ignored[k]);
            add_text(m, "x");
            send(m);
            right &= over(first_only);
        }
    check(right, "strict: not even IGNORE or DEBUG in the first key exchange");
    to_version(1);
    strict = false;
    send(say_lists("curve25519-sha256@libssh.org", "ssh-ed25519", 0));
    send(say_half(32));
    send(say(21));
    check(!s.strict && s.lock_in.number == 3 && s.kex == KEX_NONE, "a client of before 2024 that does not know \"strict\": its numbers go on");

    to_version(1);
    send(say_lists("aes,curve25519-sha256", "ssh-ed25519", 1));
    send(say_half(5));
    check(s.kex == KEX_HALF, "a wrong guess is ignored");
    send(say_half(32));
    check(answered(31), "and what comes after it counts");
    to_version(1);
    send(say_lists("mlkem768x25519-sha256,curve25519-sha256", "ssh-ed25519", 1));
    check(!s.skip && s.hybrid, "a right one counts");

    to_version(1);
    send(say_lists("ecdh-sha2-nistp256,kex-strict-s-v00@openssh.com", "ssh-ed25519", 0));
    check(s.state == SSH_OVER && answered(1), "no common method, and the sign for \"strict\" is none");
    to_version(1);
    send(say_lists("curve25519-sha25,curve25519-sha2567", "ssh-ed25519", 0));
    check(s.state == SSH_OVER, "a part of a name is another name");
    to_version(1);
    send(say_lists("curve25519-sha256", "ssh-rsa", 0));
    check(s.state == SSH_OVER, "no common kind of key");
    ciphers = "aes128-ctr,aes256-gcm@openssh.com";
    to_version(1);
    send(say_lists(STRICT, "ssh-ed25519", 0));
    ciphers = "aes128-ctr,chacha20-poly1305@openssh.com";
    check(s.state == SSH_OVER, "no common encryption");
    to_half(1);
    hold = true, send(say_half(32)), send(say(21)), let_go();
    check(s.state == SSH_OUTSIDE && s.kex == KEX_NONE && s.lock_in.on, "the new keys come before the server has worked: they wait");
    to_half(1), send(say_half(31));
    check(over("a broken half of a key"), "a half that is too short");
    to_half(1), send(say_half(33));
    check(over("a broken half of a key"), "a half that is too long");
    to_half(1);
    struct bytes *m = say(30);
    add_string(m, zero, 32);
    send(m);
    check(over("a half of a key that gives no secret"), "a half of only zeros: the secret would be 0 for everybody");
    to_version(1);
    send(say_lists("mlkem768x25519-sha256", "ssh-ed25519", 0));
    send(say_hybrid(0xff));                                    // numbers over 3328 are not allowed in there: FIPS 203 section 7.2
    check(over("a broken half of a key"), "a broken half of ML-KEM");
    to_version(1);
    send(say_lists("mlkem768x25519-sha256", "ssh-ed25519", 0));
    send(say_hybrid(0));
    check(answered(31) && answered(21), "a good one");
    to_keys(1), send(say_lists(STRICT, "ssh-ed25519", 0));
    check(over("a wish before the login"), "new keys before the login: it would only cost us time");
}

static void packets(void)
{
    static const struct { uint32_t length; int padding; const char *what; } wrong[] = {
        { 0, 4, "length 0" }, { 4, 4, "length 4" }, { 13, 4, "no multiple of 8" }, { 34996 + 8, 4, "too long" }, { 0xffffffff, 4, "much too long" }, { 0x80000004, 4, "negative" },
        { 12, 3, "too little padding" }, { 12, 11, "nothing but padding" }, { 12, 255, "more padding than packet" },
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        uint8_t p[16] = { 0 };
        number(p, wrong[i].length);
        p[4] = (uint8_t)wrong[i].padding;
        to_version(1);
        give(p, sizeof p);
        check(over("a broken packet"), wrong[i].what);
    }
    to_inside();
    struct bytes *m = say(2);
    add_number(m, 34970);
    while (m->n < 34970) add_byte(m, 'x');
    send(m);
    check(s.state == SSH_INSIDE && s.packets == 6, "35000 bytes, the longest packet that a server has to take");
    m = say(2);
    while (m->n < 34979) add_byte(m, 'x');
    send(m);
    check(over("a broken packet"), "one that is longer");

    bool right = true;
    for (int at = 0; at < 36; at++) {                          // of a packet with 4 + 16 + 16 bytes
        to_inside();
        m = say(2);
        add_text(m, "123456");
        const uint8_t change = (uint8_t)(1 << at % 8);
        struct ssh_lock before = out;
        uint8_t p[64];
        number(p, 16), p[4] = 4;
        memcpy(p + 5, m->at, 11), memset(p + 16, 0, 4);
        lock_bytes(&before, 32, 0, p, 4), lock_bytes(&before, 0, 1, p + 4, 16), tag(&before, p, 20, p + 20);
        p[at] ^= change;
        give(p, 36);
        for (int i = 0; at < 4 && i < 1000 && s.state != SSH_OVER; i++) give(p, 36);   // another length: it waits for that many
        right &= over("a packet that was changed on its way") || (at < 4 && over("a broken packet"));
    }
    check(right, "one bit of a packet changed, in each of its bytes: noticed");
    to_inside();
    m = say(2);
    add_text(m, "123456");
    send(m);
    out.number--;
    send(m);
    check(s.state == SSH_OVER, "the same packet twice: noticed");
    to_inside();
    s.lock_in.number = out.number = UINT32_MAX - 11;
    m = say(2);
    send(m), send(m);
    check(over("too many packets without new keys"), "no number comes twice with the same key");
    to_inside();
    send(say(150));
    check(answered(3) && number_at(heard.at + 1) == 2 && s.state == SSH_INSIDE, "a message that nobody knows: the answer names its number");
}

static void logins(void)
{
    to_keys(1), send(login(0));
    check(over("a login without its service"), "a login before its service");
    to_keys(1);
    struct bytes *m = say(5);
    add_text(m, "ssh-connection");
    send(m);
    check(over("a service that is not here"), "another service");
    to_service(1), send(say_login(0, "ssh-ed25519", "", "ssh-connection", false));
    check(answered(60) && s.state == SSH_OUTSIDE, "the question whether a key would be right: yes");
    send(say_login(1, "ssh-ed25519", "", "ssh-connection", false));
    check(answered(51) && s.state == SSH_OUTSIDE, "and no");
    send(login(1));
    check(answered(51) && s.state == SSH_OUTSIDE, "a good signature with a key that may not come in");
    send(login(0));
    check(answered(52) && s.state == SSH_INSIDE && s.key == 0, "the right one");
    send(login(1));
    check(!answers && s.state == SSH_INSIDE && s.key == 0, "one more login afterwards is ignored");
    to_service(2), send(login(1));
    check(s.state == SSH_INSIDE && s.key == 1, "the second key of two");
    to_service(0), send(login(0));
    check(answered(51), "no keys: nobody");

    static const struct { const char *kind, *signature, *service, *what; } wrong[] = {
        { "ssh-rsa", "ssh-ed25519", "ssh-connection", "a wrong name for the key" }, { "ssh-ed25519", "ssh-rsa", "ssh-connection", "a wrong name for the signature" },
    };
    for (size_t i = 0; i < 2; i++) {
        to_service(1), send(say_login(0, wrong[i].kind, wrong[i].signature, wrong[i].service, true));
        check(answered(51) && s.state == SSH_OUTSIDE, wrong[i].what);
    }
    to_service(1), send(say_login(0, "ssh-ed25519", "ssh-ed25519", "ssh-userauth", true));
    check(over("a service that is not here"), "a login for something else than a session");

    bool right = true;
    static struct bytes good, bad;
    for (size_t at = 0;; at++) {                               // one bit in each byte of the login
        to_service(1);
        good = *login(0);
        if (at == good.n) break;
        bad = good;
        bad.at[at] ^= 1;
        send(&bad);
        right &= s.state != SSH_INSIDE;
    }
    check(right, "one bit of a login changed, in each of its bytes: refused");
    for (size_t n = 1; n < good.n; n++) {
        to_service(1);
        bad = *login(0);
        bad.n = n;
        send(&bad);
        right &= s.state != SSH_INSIDE;
    }
    check(right, "a login that ends too early, at each byte: refused");
    to_service(1);
    good = *login(0);
    to_service(1);                                             // another connection, with another name
    send(&good);
    check(answered(51) && s.state == SSH_OUTSIDE, "a signature from another connection");
    to_service(1);
    int tries = 0;
    while (s.state == SSH_OUTSIDE && tries < 100) {
        m = say(50);
        add_text(m, "root"), add_text(m, "ssh-connection"), add_text(m, "password"), add_byte(m, 0), add_text(m, "secret");
        send(m), tries++;
    }
    check(over("too many tries") && tries == 21, "passwords: refused, and after 20 the connection ends");
    static const int early[] = { 80, 90, 93, 94, 98, 96, 97 };
    right = true;
    for (size_t i = 0; i < sizeof early / sizeof *early; i++) {
        to_service(1), send(say_about_session(early[i]));
        right &= over("a wish before the login");
        to_keys(1), send(say_about_session(early[i]));
        right &= over("a wish before the login");
    }
    check(right, "nothing of a session before the login");
}

static void sessions(void)
{
    char some[SSH_TYPED + 100];
    memset(some, 'x', sizeof some);
    to_inside(), send(say_open("direct-tcpip", 1000, 1000));
    check(answered(92) && number_at(heard.at + 5) == 3, "a way through to somewhere else: refused");
    send(say_open("session", 1000, 1000));
    check(answered(91), "a session");
    send(say_open("session", 1000, 1000));
    check(answered(92) && number_at(heard.at + 5) == 4, "a second one: refused");
    send(say_request("env", true, "A"));
    check(answered(100) && !s.wants, "a request that is not for us: refused");
    send(say_request("env", false, "A"));
    check(!answers, "without an answer, if none is wanted");
    send(say_request("pty-req", true, "xterm"));
    send(say_request("shell", true, NULL));
    check(answered(99) && s.wants == SSH_SHELL && s.terminal, "a shell at a terminal");
    send(say_request("exec", true, "x"));
    check(answered(100) && s.wants == SSH_SHELL, "and then a command: refused");
    to_session(1000, 1000), send(say_request("exec", true, "ps"));
    check(answered(99) && s.wants == SSH_COMMAND && !strcmp(s.command, "ps"), "a command");
    to_session(1000, 1000);
    struct bytes *m = say_request("exec", true, NULL);
    add_string(m, "a\0b", 3);
    send(m);
    check(answered(100) && !s.wants, "one with a 0 in it: refused");
    to_session(1000, 1000), send(say_request("exec", true, ""));
    check(answered(100) && !s.wants, "one without anything: refused");
    struct bytes *g = say(80);
    add_text(g, "tcpip-forward"), add_byte(g, 1);
    send(g);
    check(answered(82), "to open a port here: refused");

    to_shell(1000000, 100000);
    send(say_data(94, some, 100));
    char got[SSH_TYPED + 100];
    check(ssh_typed(&s, got, sizeof got) == 100 && !memcmp(got, some, 100) && !ssh_typed(&s, got, 1), "what was typed");
    send(say_data(94, some, SSH_TYPED - 100));
    check(s.state == SSH_INSIDE && s.window_in == 0 && !answered(93), "the window is full");
    check(ssh_typed(&s, got, sizeof got) == SSH_TYPED - 100, "all of it can be read");
    listen();
    check(answered(93) && s.window_in == SSH_TYPED, "and it opens again");
    send(say_data(95, some, 3000));
    check(answered(93) && !ssh_typed(&s, got, 1), "input of a kind that there is not: ignored, and it takes no room for good");
    send(say_data(94, "a", 1)), send(say_about_session(96)), send(say_data(94, "b", 1));
    check(ssh_typed(&s, got, 5) == 1 && *got == 'a' && ssh_typed(&s, got, 5) == -1, "the end of the input, and nothing after it");
    to_shell(1000000, 100000);
    send(say_data(94, some, SSH_TYPED + 1));
    check(over("more input than there is room for"), "more input than the window has room for");
    to_shell(1000000, 100000);
    send(say_data(94, some, 100));
    ssh_typed(&s, got, 100);                                   // there is room for it again, but the client was not told
    send(say_data(94, some, SSH_TYPED - 99));
    check(over("more input than there is room for"), "also if only the client cannot know that there is room");

    to_shell(10, 4);
    check(ssh_print(&s, some, 100) == 4 && ssh_print(&s, some, 100) == 4 && ssh_print(&s, some, 100) == 2 && ssh_print(&s, some, 100) == 0, "no more output than the client has room for");
    send(say_adjust(1));
    check(ssh_print(&s, some, 100) == 1, "and more when it says so");
    send(say_adjust(UINT32_MAX)), send(say_adjust(UINT32_MAX));
    check(s.window_out == UINT32_MAX, "a window over 4 GB is one of 4 GB");
    printed = 0;
    size_t done = 0;
    while (done < sizeof some) done += ssh_print(&s, some + done, sizeof some - done), listen();
    check(printed == (int)sizeof some && well, "output in pieces");

    to_shell(1000000, 32768);
    while (ssh_print(&s, some, sizeof some)) { }
    check(s.out_n > SSH_OUT / 2 && s.out_n <= SSH_OUT - 2048, "nobody takes the output: it stops, and leaves room for answers");
    listen();
    send(say_lists(STRICT, "ssh-ed25519", 0));                 // new keys in the middle of it
    check(answered(20) && s.kex == KEX_HALF, "new keys, when the client wants them");
    uint8_t session[32];
    memcpy(session, s.session, 32);
    answers = 0;
    const bool silent = !ssh_print(&s, "x", 1);
    ssh_ask(&s), ssh_finish(&s, 5);
    listen();
    check(!answers && silent, "nothing else gets sent meanwhile");
    m = say(2), add_text(m, "x"), send(m);
    check(s.state == SSH_INSIDE, "IGNORE is allowed this time");
    send(say_half(32));
    check(answered(31) && answered(21) && !answered(96), "still not");
    send(say(21));
    check(answered(80) && answered(96) && answered(98) && answered(97) && well && !memcmp(session, s.session, 32), "but after it, and the name of the connection is still the first one");
    to_shell(1000, 1000), send(say_lists(STRICT, "ssh-ed25519", 0)), send(say_data(94, "x", 1));
    check(over("something else in the middle of a key exchange"), "typing in the middle of a key exchange");

    to_shell(1000, 1000);
    answers = 0, ssh_finish(&s, 127), listen();
    check(answers == 3 && kinds[0] == 96 && kinds[1] == 98 && kinds[2] == 97 && s.state == SSH_INSIDE, "goodbye: end of output, status, end of session");
    send(say_data(94, "x", 1)), send(say_request("exec", true, "ps"));
    check(!answers && s.state == SSH_INSIDE, "the client did not know that yet");
    send(say_about_session(97));
    check(s.state == SSH_OVER && !s.why && !answers, "then it says goodbye, too");
    to_shell(1000, 1000), send(say_about_session(97));
    check(s.state == SSH_OVER && !s.why && answered(97), "or it is the first one to do so");
    check(ssh_print(&s, "x", 1) == 1 && ssh_typed(&s, got, 1) == -1 && ssh_take(&s, "x", 1) == 1 && !ssh_work(&s), "nothing happens after the end");
    to_inside(), send(say_about_session(94));
    check(over("a message for a session that there is not"), "input without a session");
    to_shell(1000, 1000), send(say(1));
    check(over("it has hung up") && !answers, "the client hangs up");
    to_shell(1000, 1000), answers = 0, ssh_hang_up(&s, "silence"), listen();
    check(over("silence") && answered(1), "the server hangs up");
    ssh_wipe(&s);
    const uint8_t *b = (const uint8_t *)&s;
    size_t n = 0;
    while (n < sizeof s && !b[n]) n++;
    check(n == sizeof s, "and forgets everything");
}

static void broken(void)                                       // each message of a session, cut at each place
{
    int tried = 0;
    for (int kind = 0; kind < 12; kind++)
        for (size_t n = 1; n < 80; n++) {
            to_shell(1000, 1000);
            struct bytes *m = kind == 0 ? say_open("session", 1, 1) : kind == 1 ? say_request("window-change", true, "x") : kind == 2 ? say_data(94, "abc", 3) :
                              kind == 3 ? say_data(95, "abc", 3) : kind == 4 ? say_adjust(1) : kind == 5 ? say_about_session(96) : kind == 6 ? say_about_session(97) :
                              kind == 7 ? say_lists(STRICT, "ssh-ed25519", 0) : kind == 8 ? say(80) : kind == 9 ? say(5) : kind == 10 ? say(1) : say_about_session(99);
            if (n > m->n) break;
            m->n = n;
            send(m);
            tried++;
        }
    check(tried > 150 && well, "messages that end too early");
}

static void random_numbers(void)
{
    uint32_t raw[16];
    uint8_t key[32], next[32], got[3][100], want[100];
    static const uint8_t nonce[8];
    for (int i = 0; i < 16; i++) raw[i] = 4711;
    check(!ssh_random_start(raw), "hardware that gives the same number again and again: noticed");
    raw[15]++;
    check(ssh_random_start(raw), "one that gives others");
    ssh_sha256(key, raw, sizeof raw);
    bool right = true;
    for (int i = 0; i < 3; i++) {                              // the same by hand: from each key come first the next one, then the numbers
        ssh_random(got[i], sizeof *got);
        crypto_chacha20_djb(next, NULL, 32, key, nonce, 0);
        crypto_chacha20_djb(want, NULL, sizeof want, key, nonce, 1);
        right &= !memcmp(got[i], want, sizeof want) && memcmp(next, want, 32);
        memcpy(key, next, 32);
    }
    check(right && memcmp(got[0], got[1], 32) && memcmp(got[1], got[2], 32) && memcmp(got[0], got[2], 32), "each call gives others, and none of them is the next key");
    raw[0] ^= 1;
    ssh_random_start(raw), ssh_random(got[1], sizeof *got);
    check(memcmp(got[0], got[1], 32), "another start, other numbers");
}

// Two connections with nothing different but the random numbers. What has to be new for each one is new: the session, the key of the encryption,
// and with it everything that nobody else can read depends on this
static void only_once(void)
{
    static struct bytes lists_before, half_before;
    enum { ANSWER = 1 + 4 + 51 + 4, SENT = 1088 };             // in message 31: behind the key of this Pi. ML-KEM first, if it is there
    for (int hybrid = 0; hybrid < 2; hybrid++) {
        for (int i = 0; i < 2; i++) {
            lists_before = lists, half_before = half;
            to_version(1);
            send(say_lists(hybrid ? "mlkem768x25519-sha256,kex-strict-c-v00@openssh.com" : STRICT, "ssh-ed25519", 0));
            send(hybrid ? say_hybrid(0) : say_half(32));
        }
        check(memcmp(lists.at + 1, lists_before.at + 1, 16), "another connection, another cookie");
        check(memcmp(half.at + ANSWER + hybrid * SENT, half_before.at + ANSWER + hybrid * SENT, 32), "and another half of X25519");
        if (hybrid) check(memcmp(half.at + ANSWER, half_before.at + ANSWER, 32), "and of ML-KEM");
    }
}

// The right login of the first key, but the key in it, what stands behind it, and the signature can have another length
static struct bytes *say_odd_login(size_t key, size_t more, size_t signature)
{
    struct bytes *m = say(50);
    static struct bytes blob, all;
    uint8_t from[100] = { 0 };
    blob.n = all.n = 0;
    add_text(m, "somebody"), add_text(m, "ssh-connection"), add_text(m, "publickey"), add_byte(m, 1), add_text(m, "ssh-ed25519");
    add_text(&blob, "ssh-ed25519"), add_string(&blob, keys[0].key, key), add(&blob, from, more);
    add_string(m, blob.at, blob.n);
    add_string(&all, s.session, 32), add(&all, m->at, m->n);
    crypto_ed25519_sign(from, secrets[0], all.at, all.n);
    blob.n = 0;
    add_text(&blob, "ssh-ed25519"), add_string(&blob, from, signature);
    add_string(m, blob.at, blob.n);
    return m;
}

static void odd_ones(void)                                     // that no real client sends
{
    to_service(1), send(say_odd_login(32, 0, 64));
    check(s.state == SSH_INSIDE, "a login that is put together by hand");
    static const struct { size_t key, more, signature; } odd[] = { { 31, 0, 64 }, { 32, 1, 64 }, { 32, 40, 64 }, { 32, 0, 63 }, { 32, 0, 65 }, { 32, 0, 0 } };
    bool right = true;
    for (size_t i = 0; i < sizeof odd / sizeof *odd; i++) {
        to_service(1), send(say_odd_login(odd[i].key, odd[i].more, odd[i].signature));
        right &= s.state != SSH_INSIDE && !answered(52);
    }
    check(right, "the same with another length of the key or of the signature: refused");
    keys[0].key[31] ^= 1;
    to_service(1);
    struct bytes *m = say_login(0, "ssh-ed25519", "", "ssh-connection", false);
    keys[0].key[31] ^= 1;
    send(m);
    check(answered(51), "the question for a key with one other bit at its end: no");

    to_inside();
    m = say(5);
    add_text(m, "ssh-userauth"), send(m);
    check(s.state == SSH_OVER, "the service for the login once more, after it");
    to_inside(), send(say_open("session", 1000, 0));
    check(answered(92), "a session whose packets may carry nothing: refused");
    to_shell(1000, 1000);
    m = say(94);
    add_number(m, 1), add_text(m, "ps\n"), send(m);
    check(s.state == SSH_OVER, "input for another session than there is");
    for (int asks = 0; asks < 2; asks++) {
        to_inside();
        m = say(80);
        add_text(m, "something@else"), add_byte(m, asks), send(m);
        check(answered(82) == asks, asks ? "a request that nobody knows: no" : "and no answer if none is wanted");
    }
    to_inside();
    s.lock_out.number = in.number = UINT32_MAX - 11;
    send(say(150)), send(say(150));
    check(over("too many packets without new keys"), "no number comes twice with the same key, also not in what the server sends");

    to_shell(1000, 1000);
    ssh_finish(&s, 0), listen();
    answers = 0;
    check(ssh_print(&s, "late", 4) == 4 && (listen(), !answered(94)), "after the end nothing more is printed");
    to_shell(1000, 1000);
    ssh_print(&s, "lost", 4), ssh_gone(&s);
    const uint8_t *from;
    check(!ssh_give(&s, &from) && s.key == 0, "nobody is there any more: nothing goes out, and it is still known who it was");
    to_session(1000, 1000), send(say_request("exec", true, "ps")), send(say_data(94, "for nobody", 10));
    char typed[20];
    check(ssh_typed(&s, typed, sizeof typed) <= 0, "a command does not get what is typed");

    to_service(1);
    hold = true, send(login(0)), send(say_open("session", 1000, 1000)), send(say_request("exec", false, "mem")), send(say(1)), let_go();
    check(s.state == SSH_OVER && s.key == 0 && s.wants == SSH_COMMAND, "somebody logs in, wants something and is gone, all in one piece: it is known who it was");

    to_inside();
    hold = true;
    enum { MANY = 3000 };
    for (int i = 0; i < MANY; i++) send(say(150));
    hold = false, answers = 0;
    size_t at = 0, times = 0;
    for (size_t n; at < held_n; times++) {                     // nobody takes the answers, until it takes nothing more either
        while ((n = ssh_take(&s, held + at, held_n - at))) at += n;
        right &= s.out_n <= sizeof s.out - SSH_FRONT;
        listen();
        if (times > MANY) break;
    }
    held_n = 0;
    check(right && at && times > 10 && times < MANY && answers == MANY && well, "3000 messages in one piece, and the answers are taken only when it stops: none is lost");
}

static void whys(void)                                         // what the log says of somebody who goes
{
    to_keys(1), ssh_gone(&s);
    check(over("it has hung up"), "gone before the login");
    to_service(1);
    struct bytes *m = say(50);
    add_text(m, "me"), add_text(m, "ssh-connection"), add_text(m, "none"), send(m), ssh_gone(&s);
    check(over("it has no key of the kind ssh-ed25519"), "one that only asks how to log in, and has nothing for that");
    to_service(1), send(login(1)), send(login(2)), ssh_gone(&s);
    check(over("it has no key that may come in"), "one that has only wrong keys");
    to_service(1);
    m = say(50);
    add_text(m, "me"), add_text(m, "ssh-connection"), add_text(m, "none"), send(m);
    send(say_login(0, "ssh-ed25519", "", "ssh-connection", false)), ssh_gone(&s);
    check(over("it asked for a right key, but did not sign with it"), "one that has a right key, and forgot its password");
    to_service(1);
    m = say(50);
    add_text(m, "me"), add_text(m, "ssh-connection"), add_text(m, "none"), send(m);
    send(login(0)), ssh_gone(&s);
    check(over("it has hung up") && s.key == 0, "one that was logged in");
    to_inside();
    for (s.out_n = sizeof s.out - 40; s.out_n < sizeof s.out; s.out_n += 13) {                      // so full it never is, but who knows
        const size_t full = s.out_n;
        memset(s.in, 'i', 200), s.state = SSH_INSIDE;
        ssh_hang_up(&s, "enough");
        bool kept = s.out_n == full;
        for (int i = 0; i < 200; i++) kept &= s.in[i] == 'i';
        if (!kept || !over("enough")) printf("with %zu bytes in it: ", full), check(false, "no room for the reason");
    }
    check(true, "whom we send away gets the reason only if there is room for it");
}

static void fingerprint(void)
{
    char print[SSH_FINGERPRINT];
    uint8_t open[32];
    hex(open, "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    ssh_fingerprint(print, open);
    check(!strcmp(print, "SHA256:F34nin7tcaYH6WR5LSWSfj6weFBPfBpuyUUoPFP9YjA"), "a fingerprint, as ssh-keygen -l shows it");
}

int main(int argc, char **argv)
{
    alarm(100);                                                // a broken ssh.c can leave this waiting for something that never comes
    uint8_t seed[32];
    memset(seed, 's', sizeof seed);
    ssh_host_make(&host, seed);
    for (int i = 0; i < 4; i++) {
        memset(seed, 'a' + i, sizeof seed);
        crypto_ed25519_key_pair(secrets[i], keys[i].key, seed);
    }
    if (argc > 1) {                                            // first a byte: 1 is a line with a version. Then the messages, see fuzz-ssh.c
        char name[1000];
        memset(keys[0].key, 'a', 32);                          // the one that the fuzzer knows
        for (int i = 0; i < 3; i++) {
            snprintf(name, sizeof name, "%s/ssh-%d", argv[1], i);
            if (!(record = fopen(name, "wb"))) return perror(name), 1;
            fputc(1, record);
            to_shell(1000, 1000);
            if (i == 1) send(say_lists(STRICT, "ssh-ed25519", 0)), send(say_half(32)), send(say(21));
            static const char long_line[2100];
            if (i == 0) send(say_request("window-change", false, NULL)), send(say_data(94, long_line, sizeof long_line)), fputc(60, record);          // read
            if (i == 2) send(say_data(94, "ps\n", 3)), send(say_adjust(100)), send(say_about_session(96)), send(say_about_session(97));
            fclose(record);
        }
        return 0;
    }
    vectors();
    fingerprint();
    random_numbers();
    for (piece = 0; piece < 2; piece++) {                      // all at once, then byte by byte
        first_line();
        exchange();
        only_once();
        odd_ones();
        whys();
        packets();
        logins();
        sessions();
        broken();
    }
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
