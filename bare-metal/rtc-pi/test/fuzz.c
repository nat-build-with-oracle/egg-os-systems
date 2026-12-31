// The core against bytes that nobody would send: on a Pi one step out of an array stops everything. With the sanitizers of the compiler (./build fuzz).
// It takes good packets of each layer, spoils them in a few places, and also makes some up. The lock is left out: behind it nobody would get with that.
#include <stdint.h>
#include <stddef.h>
struct mbedtls_ssl_context;
static int fake_write(struct mbedtls_ssl_context *t, const unsigned char *p, size_t n);
#include <mbedtls/ssl.h>
#define mbedtls_ssl_write(t, p, n) fake_write((struct mbedtls_ssl_context *)(t), p, n)
#include "../src/rtc.c"
#include <stdio.h>
#include <stdlib.h>

static uint32_t seed = 1, writes, sent, messages, sounds, wholes;
static uint32_t some(void) { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return seed; }

static int fake_write(struct mbedtls_ssl_context *t, const unsigned char *p, size_t n)
{
    static volatile uint8_t last;
    for (size_t i = 0; i < n; i++) last ^= p[i];               // the sanitizer sees if one of them is not ours
    if (n > RTC_MTU) printf("a packet of %zu\n", n), exit(1);
    writes++;
    return (int)n;
}
static int random_(void *u, uint8_t *to, size_t n) { while (n--) *to++ = (uint8_t)some(); return 0; }
static void out(void *u, const struct rtc_address *to, const uint8_t *p, size_t n) { sent++; if (n > RTC_MTU) printf("a packet of %zu\n", n), exit(1); }
static void got(void *u, const uint8_t *d, size_t n, bool text) { static volatile uint8_t last; for (size_t i = 0; i < n; i++) last ^= d[i]; messages++; }
static void heard(void *u, const uint8_t *d, size_t n, uint32_t stamp) { static volatile uint8_t last; for (size_t i = 0; i < n; i++) last ^= d[i]; sounds++; }
static void whole(void *u) { wholes++; }

static uint8_t *copy(const uint8_t *p, size_t n) { uint8_t *c = malloc(n ? n : 1); memcpy(c, p, n); return c; }          // so that each step behind its end is seen

static size_t spoil(uint8_t *p, size_t n)
{
    static const uint8_t edges[] = { 0, 1, 2, 3, 4, 7, 8, 15, 16, 127, 128, 254, 255 };
    for (unsigned k = some() % 4; k && n; k--) p[some() % n] = some() & 1 ? (uint8_t)some() : edges[some() % sizeof edges];
    if (!(some() % 5) && n) n = some() % n;
    return n;
}

// A packet of SCTP with one to four chunks that look right
static size_t association(struct rtc *r, uint8_t *p)
{
    uint8_t *a = p + SCTP_HEAD;
    int kind = 0;
    for (unsigned k = 1 + some() % 4; k; k--) {
        static const int kinds[] = { DATA, DATA, DATA, DATA, SACK, SACK, SACK, HEARTBEAT, INIT, COOKIE_ECHO, RE_CONFIG, RE_CONFIG, 192, 9 };
        int c = kinds[some() % 14];
        if (k > 1 || a > p + SCTP_HEAD) { if (c == INIT) c = DATA; }
        if (a == p + SCTP_HEAD) kind = c;
        uint8_t body[1500];
        size_t n = 0;
        if (c == DATA) {
            n = some() % 5 ? 1 + some() % 60 : 1 + some() % 1465;
            put32(body, r->seen + (some() % 4 ? 1 : some() % 70)), put16(body + 4, some() % 3), put16(body + 6, some()), put32(body + 8, (const uint32_t[]){ CONTROL, TEXT, BYTES, NO_TEXT, NO_BYTES, some() }[some() % 6]);
            random_(NULL, body + 12, n);
            if (get32(body + 8) == CONTROL && n > 14) memset(body + 12, 0, 12), body[12] = 3, put16(body + 20, some() % 20), put16(body + 22, some() % 5);
            n += 12;
        } else if (c == SACK) {
            unsigned gaps = some() % 3 ? some() % 4 : some() % 200;
            put32(body, r->next - 1 - some() % 70), put32(body + 4, some() % 3 ? 70000 : some() % 4000), put16(body + 8, gaps), put16(body + 10, 0), n = 12;
            for (unsigned g = 0; g < gaps && n < 1000; g++, n += 4) put16(body + n, 2 + some() % 60), put16(body + n + 2, 2 + some() % 60);
        } else if (c == INIT) n = 16, random_(NULL, body, n);
        else if (c == COOKIE_ECHO) n = sizeof r->cookie, memcpy(body, r->cookie, n);
        else if (c == RE_CONFIG) n = 16 + 2 * (some() % 4), random_(NULL, body, n), put16(body, 13), put16(body + 2, (unsigned)n), memset(body + 16, 0, n - 16);
        else n = some() % 100, random_(NULL, body, n);
        if (a + 4 + n + 4 > p + 1500) break;
        a = put(chunk(a, c, (int)(some() % 8), n), body, n);
        while ((a - p) & 3) *a++ = 0;
    }
    size_t n = (size_t)(a - p);
    put16(put16(p, PORT), PORT), put32(p + 4, kind == INIT ? 0 : r->tag);
    if (!(some() % 3)) { size_t less = spoil(p + SCTP_HEAD, n - SCTP_HEAD); n = SCTP_HEAD + less; }
    put32(p + 8, 0);
    uint32_t c = crc(0x82f63b78, p, n);
    p[8] = (uint8_t)c, p[9] = (uint8_t)(c >> 8), p[10] = (uint8_t)(c >> 16), p[11] = (uint8_t)(c >> 24);
    return n;
}

static size_t seal_reports(struct rtc *r, uint8_t *p, size_t n, uint32_t number)   // as the browser would lock it
{
    uint8_t seal[20];
    lock_turn(&r->theirs_reports, get32(p + 4), number >> 16, (uint16_t)number, p + 8, n - 8);
    put32(p + n, number | 0x80000000), lock_seal(&r->theirs_reports, p, n + 4, NULL, 0, seal), memcpy(p + n + 4, seal, TAG);
    return n + 4 + TAG;
}

// What has to be true at any time, also where no sanitizer would see it
static void whole_and_sound(const struct rtc *r)
{
    if (r->waiting > RTC_PIECES || r->from >= RTC_PIECES || r->message_n > RTC_MESSAGE || r->state > RTC_GONE || r->channel > 0xffff || r->window > WINDOW)
        printf("out of its limits: %u wait, from %u, a message of %zu, state %d, channel %d, window %u\n", r->waiting, r->from, r->message_n, r->state, r->channel, r->window), exit(1);
}

// A question that looks right from outside, and is made of anything: also attributes that are longer than what is left of it
static size_t question(struct rtc *r, uint8_t *p)
{
    uint8_t *a = p + 20;
    put16(p, BINDING), put32(p + 4, COOKIE), random_(NULL, p + 8, 12);
    for (unsigned k = some() % 6; k; k--) {
        unsigned n = some() % 24;
        a = put16(put16(a, (const uint16_t[]){ USERNAME, USERNAME, INTEGRITY, NOMINATED, FINGERPRINT, 0x24 }[some() % 6]), some() % 4 ? n : (const uint16_t[]){ 0, 13, 20, 64, 1000, 65535 }[some() % 6]);
        random_(NULL, a, 24);
        if (some() & 1) memcpy(a, r->name, 8), memcpy(a + 8, ":abcd", 5);
        a += (n + 3) & ~3u;
    }
    put16(p + 2, (unsigned)(a - p) - 20);
    return (size_t)(a - p);
}

int main(int n, char **a)
{
    int rounds = n > 1 ? atoi(a[1]) : 300000;
    if (n > 2) seed = (uint32_t)atoi(a[2]) | 1;
    struct rtc_io io = { NULL, out, random_, NULL, got, whole, heard };
    struct rtc_host *host = rtc_host_new(random_, NULL);
    struct rtc *r = rtc_new(host, &io);
    struct rtc_offer offer = { .name = "abcd", .password = "abcdefghijklmnopqrstuv", .picture = 102, .sound = 0 };
    struct rtc_answer answer;
    struct rtc_address from = { { 192, 0, 2, 7 }, 5555 };
    uint32_t ms = 0, reports_ = 0, sounds_ = 0;
    if (!host || !r) return puts("no room"), 1;
    for (int i = 0; i < rounds; i++, ms += some() % 40) {
        uint8_t p[2000], *c;
        size_t length = 0;
        if (r->state == RTC_NOTHING || r->state == RTC_GONE || !(some() % 3000)) {
            if (!rtc_start(r, &offer, &answer, ms)) return puts("it does not start"), 1;
            memset(r->master, 7, 48), r->have_master = true, r->prf = MBEDTLS_SSL_TLS_PRF_SHA256, r->to = from, r->known = true, reports_ = 0, sounds_ = 0;
            if (!locks_make(r)) return puts("no keys"), 1;
            r->state = RTC_SECURE, r->sctp = JOINED, r->their_tag = 9, r->seen = some();
        }
        r->now = r->heard = ms;
        switch (some() % 8) {
        case 0:                                                // finding each other: good, spoiled, or made up
            put16(p, BINDING), put32(p + 4, COOKIE), random_(NULL, p + 8, 12), length = 20;
            put16(p + 20, USERNAME), put16(p + 22, 13), memcpy(p + 24, r->name, 8), memcpy(p + 32, ":abcd", 5), memset(p + 37, 0, 3), length = 40;
            if (some() & 1) put16(p + 40, NOMINATED), put16(p + 42, 0), length = 44;
            stun_seal(r->password, p, length, p + length + 4), put16(p + length, INTEGRITY), put16(p + length + 2, 20), length += 24, put16(p + 2, (unsigned)length - 20);
            if (some() & 1) length = some() & 1 ? spoil(p, length) : question(r, p);
            c = copy(p, length), rtc_mine(r, &from, c, length), rtc_packet(r, &from, c, length, ms), free(c);
            break;
        case 1: case 2: case 3: case 4:
            for (unsigned k = some() % 400 ? 1 : 24; k; k--) {   // now and then a message without an end
                length = association(r, p);
                if (k > 1) {
                    uint8_t *d = chunk(p + SCTP_HEAD, DATA, k == 24 ? FIRST : 0, 12 + 1200);
                    put32(d, r->seen + 1), put16(d + 4, 0), put16(d + 6, 0), put32(d + 8, BYTES), length = SCTP_HEAD + 16 + 1200;
                    put32(p + 4, r->tag), put32(p + 8, 0);
                    uint32_t x = crc(0x82f63b78, p, length);
                    p[8] = (uint8_t)x, p[9] = (uint8_t)(x >> 8), p[10] = (uint8_t)(x >> 16), p[11] = (uint8_t)(x >> 24);
                }
                c = copy(p, length), sctp(r, c, length), free(c);
            }
            break;
        case 5:                                                // what the browser says of our streams
            random_(NULL, p, 1500), p[0] = (uint8_t)(0x80 | some() % 32), p[1] = (const uint8_t[]){ 200, 201, 205, 205, 206, 206, 203 }[some() % 7], put16(p + 2, some() % 12);
            put32(p + 8, r->picture.ssrc), length = 8 + 4 * (some() % 4 ? some() % 30 : some() % 365);
            if (some() & 1) put16(p + 2, some() & 1 ? (unsigned)length / 4 - 1 : some());
            length = seal_reports(r, p, length, reports_++), c = copy(p, length), reports(r, c, length), free(c);
            break;
        case 6: {                                              // and its microphone
            uint8_t more[4] = { 0 }, seal[20];
            random_(NULL, p, 300), p[0] = (uint8_t)(0x80 | some() % 64), p[1] = 0, put16(p + 2, sounds_++ & 0x7fff), put32(p + 8, 77), length = 12 + some() % 200;
            lock_seal(&r->theirs, p, length, more, 4, seal), memcpy(p + length, seal, TAG), length += TAG, c = copy(p, length), their_sound(r, c, length), free(c);
            break;
        }
        default: {                                             // our own side
            length = some() % 4 ? some() % 300 : some() % 1500, random_(NULL, p, length);
            for (size_t k = 0; k + 4 < length; k += 1 + some() % 400) p[k] = p[k + 1] = 0, p[k + 2] = 1;
            c = copy(p, length), rtc_picture(r, c, length, ms * 90, ms), free(c);
            c = copy(p, length);
            for (unsigned k = some() % 200 ? 1 : 80; k; k--) rtc_say(r, c, length, some() & 1, ms);         // and now and then more than there is room for
            free(c);
            rtc_tick(r, ms);
        }
        }
        whole_and_sound(r);
    }
    printf("%d rounds: %u packets out, %u through the lock, %u messages, %u sounds, %u whole ones asked for\n", rounds, sent, writes, messages, sounds, wholes);
    rtc_free(r), rtc_host_free(host);
    return !(messages && sounds && wholes && writes);
}
