// The Pi's half of WebRTC, see rtc.h. In the order of its layers, and what says how each of them works:
//   finding each other: ICE in its "lite" form, RFC 8445 and 8489 (STUN). We only answer; the browser looks for the way
//   the lock: DTLS 1.2, RFC 6347, by Mbed TLS. We are the server. Both sides show a certificate that nobody has signed, and only its fingerprint counts, RFC 8122
//   picture and sound: SRTP with AES-128 in counter mode and HMAC-SHA1-80, RFC 3711 and 5764; H.264 in packets, RFC 6184; reports, RFC 3550 and 4585
//   the data channel: SCTP, RFC 9260, as much of it as a browser uses over DTLS, RFC 8831 and 8832
#include "rtc.h"
#include <string.h>
#include <mbedtls/aes.h>
#include <mbedtls/ecp.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

enum { FOUND_IN = 30000, SECURE_IN = 20000, SILENT = 30000 };  // ms: for the browser to find us, for its key; without a sign of life it is gone, RFC 7675
enum { ALL = RTC_MTU, TAG = 10, HEAD = 12 };                   // bytes of the longest packet we send, of the seal of SRTP, and before each packet of a stream
enum { PORT = 5000, RESEND = 200, SLOWEST = 3000 };            // the port that all browsers use for SCTP; ms until something is sent again, at first and at most

// ---- numbers in packets, the big end first

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint8_t *put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; return p + 2; }
static uint8_t *put32(uint8_t *p, uint32_t v) { return put16(put16(p, v >> 16), v & 0xffff); }
static uint8_t *put(uint8_t *p, const void *from, size_t n) { memcpy(p, from, n); return p + n; }

// CRC-32 with this polynomial, four bits at a time: of Ethernet for STUN, of Castagnoli for SCTP
static uint32_t crc(uint32_t polynomial, const uint8_t *p, size_t n)
{
    uint32_t row[16], c = ~0u;
    for (uint32_t i = 0; i < 16; i++) {
        row[i] = i;
        for (int bit = 0; bit < 4; bit++) row[i] = row[i] >> 1 ^ (row[i] & 1 ? polynomial : 0);
    }
    while (n--) c ^= *p++, c = c >> 4 ^ row[c & 15], c = c >> 4 ^ row[c & 15];
    return ~c;
}

// Compares without telling by its time how much of it was right
static bool same(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t d = 0;
    while (n--) d |= (uint8_t)(*a++ ^ *b++);
    return !d;
}

// ---- the parts of a connection

struct lock { mbedtls_aes_context aes; mbedtls_md_context_t seal; uint8_t salt[16]; };              // of one direction, for a stream or for its reports

struct stream {                                                // one that we send
    int kind;                                                  // its number in the packets, from the offer. -1: the browser does not want it
    uint32_t ssrc, stamp, at, packets, bytes, rolled;          // at: when that stamp was. rolled: how often the number has begun again
    uint16_t number;
    int rate;                                                  // ticks of its stamp in a second
};

struct piece {                                                 // of a message, on its way
    uint32_t number, kind, at;
    uint16_t stream, turn, n;
    uint8_t flags, tries, missed;
    bool got;
    uint8_t data[RTC_THEIRS];
};

struct rtc {
    struct rtc_io io;
    const struct rtc_host *host;
    enum rtc_state state;
    const char *why;
    uint32_t now, since, heard;                                // since: in this state
    struct rtc_offer offer;
    char name[9], password[33];
    struct rtc_address to;
    bool known;                                                // "to" is somebody who knows our password

    mbedtls_ssl_config config;
    mbedtls_ssl_context tls;
    bool made;                                                 // these two are in use
    const uint8_t *in;                                         // the packet that Mbed TLS shall read next
    size_t in_n;
    uint32_t timer, between, end;
    uint8_t master[48], both[64];                              // for the keys of the streams
    mbedtls_tls_prf_types prf;
    bool have_master;

    struct lock out, out_reports, theirs, theirs_reports;
    bool locks;
    struct stream picture, sound;
    uint32_t report, reported, reports_seen, sound_ssrc, sound_rolled;
    uint16_t sound_number;
    bool sound_begun;
    struct rtc_count count;
    struct { uint16_t number, n; uint8_t data[ALL]; } *again;  // RTC_AGAIN of them: the last packets of the picture

    enum { CLOSED, GREETED, JOINED } sctp;
    uint32_t tag, their_tag, next, seen, room, window, wait, rtt;                  // next: the number of our next piece. seen: all of theirs up to this one are here
    uint8_t cookie[16];
    uint32_t reset;                                            // the last request to close a stream that we have answered
    int channel;                                               // its stream, -1: none
    uint16_t turn;                                             // the number of our next message
    struct piece *first, *early;                               // RTC_PIECES each: ours that wait for their answer, a ring; theirs that came before one that is missing
    unsigned from, waiting;                                    // of the ring
    bool answer;                                               // a SACK is due
    uint8_t *message;                                          // RTC_MESSAGE: one of theirs that comes in pieces
    size_t message_n;
    bool broken;                                               // it is too long, or its beginning is missing
};

struct rtc_host { mbedtls_pk_context key; mbedtls_x509_crt paper; uint8_t fingerprint[32]; int (*random)(void *, uint8_t *, size_t); void *user; };

static void over(struct rtc *r, const char *why)
{
    if (r->state == RTC_GONE) return;
    r->state = RTC_GONE, r->why = why, r->since = r->now;
}

static void enter(struct rtc *r, enum rtc_state state) { r->state = state, r->since = r->now; }

static void send(struct rtc *r, const uint8_t *packet, size_t n) { if (r->known) r->io.send(r->io.user, &r->to, packet, n); }

// ---- our key, and the paper that goes with it

static int from_host(void *h, unsigned char *to, size_t n) { return ((struct rtc_host *)h)->random(((struct rtc_host *)h)->user, to, n); }

struct rtc_host *rtc_host_new(int (*random)(void *user, uint8_t *to, size_t n), void *user)
{
    struct rtc_host *h = mbedtls_calloc(1, sizeof *h);
    uint8_t *room = mbedtls_calloc(1, 1024), number[8] = { 0 };
    mbedtls_x509write_cert paper;
    mbedtls_x509write_crt_init(&paper);
    int n = -1;
    if (h && room) {
        h->random = random, h->user = user;
        mbedtls_pk_init(&h->key), mbedtls_x509_crt_init(&h->paper);
        bool good = !mbedtls_pk_setup(&h->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) &&
                    !mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(h->key), from_host, h) && !random(user, number + 1, 7);
        number[1] = (uint8_t)((number[1] & 0x7f) | 1);         // a number above zero, without a zero before it
        mbedtls_x509write_crt_set_version(&paper, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&paper, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&paper, &h->key), mbedtls_x509write_crt_set_issuer_key(&paper, &h->key);
        if (good && !mbedtls_x509write_crt_set_serial_raw(&paper, number + 1, 7) && !mbedtls_x509write_crt_set_subject_name(&paper, "CN=pi") &&
            !mbedtls_x509write_crt_set_issuer_name(&paper, "CN=pi") && !mbedtls_x509write_crt_set_validity(&paper, "20200101000000", "20491231235959"))
            n = mbedtls_x509write_crt_der(&paper, room, 1024, from_host, h);           // it stands at the end of the room
        if (n > 0 && (mbedtls_sha256(room + 1024 - n, (size_t)n, h->fingerprint, 0) || mbedtls_x509_crt_parse_der(&h->paper, room + 1024 - n, (size_t)n))) n = -1;
    }
    mbedtls_x509write_crt_free(&paper), mbedtls_free(room);
    if (n > 0) return h;
    rtc_host_free(h);
    return NULL;
}

void rtc_host_free(struct rtc_host *h)
{
    if (!h) return;
    mbedtls_pk_free(&h->key), mbedtls_x509_crt_free(&h->paper);
    mbedtls_platform_zeroize(h, sizeof *h), mbedtls_free(h);
}

// ---- finding each other: STUN

enum { BINDING = 0x0001, GOOD = 0x0101, USERNAME = 0x0006, INTEGRITY = 0x0008, MAPPED = 0x0020, NOMINATED = 0x0025, FINGERPRINT = 0x8028 };
enum { STUN_HEAD = 20, INTEGRITY_ALL = 24, FINGERPRINT_ALL = 8 };                  // bytes, each with the 4 before its value
#define COOKIE 0x2112a442u

static bool is_stun(const uint8_t *p, size_t n) { return n >= STUN_HEAD && p[0] < 4 && get32(p + 4) == COOKIE && get16(p + 2) + STUN_HEAD == (int)n && !(n & 3); }

// The value of an attribute, NULL if there is none. what stands behind INTEGRITY is not sealed, so it does not count
static const uint8_t *attribute(const uint8_t *p, size_t n, int kind, size_t *length)
{
    for (size_t at = STUN_HEAD; at + 4 <= n;) {
        size_t long_ = get16(p + at + 2);
        if (at + 4 + long_ > n) return NULL;
        if (get16(p + at) == kind) return *length = long_, p + at + 4;
        if (get16(p + at) == INTEGRITY) return NULL;
        at += 4 + ((long_ + 3) & ~(size_t)3);
    }
    return NULL;
}

static bool stun_seal(const char *password, uint8_t *p, size_t n, uint8_t to[20])  // of the first n bytes, as if the seal was the last thing in it
{
    uint8_t length[2] = { p[2], p[3] };
    put16(p + 2, (unsigned)(n + INTEGRITY_ALL - STUN_HEAD));
    bool good = !mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), (const uint8_t *)password, strlen(password), p, n, to);
    p[2] = length[0], p[3] = length[1];
    return good;
}

// "OURS:THEIRS" stands in each question. Is the first half our name?
static bool names_us(const struct rtc *r, const uint8_t *p, size_t n)
{
    size_t length, ours = strlen(r->name);
    const uint8_t *name = attribute(p, n, USERNAME, &length);
    return name && length > ours && !memcmp(name, r->name, ours) && name[ours] == ':';
}

static void stun(struct rtc *r, const struct rtc_address *from, const uint8_t *packet, size_t n)
{
    uint8_t p[RTC_PACKET], seal[20], answer[STUN_HEAD + 12 + INTEGRITY_ALL + FINGERPRINT_ALL], *a = answer;
    size_t length, ignored;
    if (get16(packet) != BINDING || !names_us(r, packet, n)) return;
    const uint8_t *name = attribute(packet, n, USERNAME, &length), *theirs = attribute(packet, n, INTEGRITY, &ignored);
    size_t ours = strlen(r->name) + 1;
    if (length - ours != strlen(r->offer.name) || memcmp(name + ours, r->offer.name, length - ours) || !theirs || ignored != 20) return;
    memcpy(p, packet, n);
    if (!stun_seal(r->password, p, (size_t)(theirs - 4 - packet), seal) || !same(seal, theirs, 20)) return;

    r->heard = r->now;                                         // whoever knows the password is the browser, or the page that it is on
    if (!r->known || attribute(packet, n, NOMINATED, &ignored)) r->to = *from, r->known = true;
    if (r->state == RTC_WAITS) enter(r, RTC_FOUND);

    a = put16(put16(a, GOOD), 12 + INTEGRITY_ALL), a = put(a, packet + 4, 16);                      // the cookie and the number of the question
    a = put16(put16(a, MAPPED), 8), *a++ = 0, *a++ = 1;
    a = put16(a, from->port ^ (COOKIE >> 16)), a = put32(a, get32(from->ip) ^ COOKIE);
    if (!stun_seal(r->password, answer, (size_t)(a - answer), seal)) return;
    a = put(put16(put16(a, INTEGRITY), 20), seal, 20);
    put16(answer + 2, (unsigned)(a - answer) + FINGERPRINT_ALL - STUN_HEAD);
    uint32_t c = crc(0xedb88320, answer, (size_t)(a - answer)) ^ 0x5354554e;
    a = put32(put16(put16(a, FINGERPRINT), 4), c);
    r->io.send(r->io.user, from, answer, (size_t)(a - answer));
}

// ---- the lock of the streams: SRTP

static void lock_free(struct lock *l) { mbedtls_aes_free(&l->aes), mbedtls_md_free(&l->seal), mbedtls_platform_zeroize(l->salt, sizeof l->salt); }

// The three keys of one use come out of the master key: the same machine, with another number in the salt. RFC 3711 section 4.3
static bool lock_make(struct lock *l, const uint8_t key[16], const uint8_t salt[14], uint8_t label)
{
    mbedtls_aes_context master;
    uint8_t out[3][32] = { 0 }, counter[16], block[16];
    static const size_t need[3] = { 16, 20, 14 };
    mbedtls_aes_init(&master), mbedtls_aes_init(&l->aes), mbedtls_md_init(&l->seal);
    bool good = !mbedtls_aes_setkey_enc(&master, key, 128);
    for (int i = 0; i < 3 && good; i++) {
        size_t offset = 0;
        memcpy(counter, salt, 14), counter[14] = counter[15] = 0, counter[7] ^= (uint8_t)(label + i);
        good = !mbedtls_aes_crypt_ctr(&master, need[i], &offset, counter, block, out[i], out[i]);
    }
    memset(l->salt, 0, sizeof l->salt), memcpy(l->salt, out[2], 14);
    good = good && !mbedtls_aes_setkey_enc(&l->aes, out[0], 128) && !mbedtls_md_setup(&l->seal, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1) &&
           !mbedtls_md_hmac_starts(&l->seal, out[1], 20);
    mbedtls_aes_free(&master), mbedtls_platform_zeroize(out, sizeof out), mbedtls_platform_zeroize(block, sizeof block);
    return good;
}

// The same for both ways: a stream of bytes from its key, its source and its number is laid over it. high, low: that number, 48 bits
static bool lock_turn(struct lock *l, uint32_t ssrc, uint32_t high, uint16_t low, uint8_t *data, size_t n)
{
    uint8_t counter[16], block[16], mix[16] = { 0 };
    size_t offset = 0;
    put32(mix + 4, ssrc), put32(mix + 8, high), put16(mix + 12, low);
    for (int i = 0; i < 16; i++) counter[i] = l->salt[i] ^ mix[i];
    return !mbedtls_aes_crypt_ctr(&l->aes, n, &offset, counter, block, data, data);
}

static bool lock_seal(struct lock *l, const uint8_t *data, size_t n, const uint8_t *more, size_t more_n, uint8_t to[20])
{
    return !mbedtls_md_hmac_reset(&l->seal) && !mbedtls_md_hmac_update(&l->seal, data, n) && (!more_n || !mbedtls_md_hmac_update(&l->seal, more, more_n)) &&
           !mbedtls_md_hmac_finish(&l->seal, to);
}

static void locks_free(struct rtc *r)
{
    if (r->locks) lock_free(&r->out), lock_free(&r->out_reports), lock_free(&r->theirs), lock_free(&r->theirs_reports);
    r->locks = false;
}

static bool locks_make(struct rtc *r)                          // RFC 5764 section 4.2: the keys of the client, of the server, their salts
{
    uint8_t k[2 * 16 + 2 * 14];
    if (!r->have_master || mbedtls_ssl_tls_prf(r->prf, r->master, sizeof r->master, "EXTRACTOR-dtls_srtp", r->both, sizeof r->both, k, sizeof k)) return false;
    r->locks = true;
    bool good = lock_make(&r->theirs, k, k + 32, 0), more = lock_make(&r->theirs_reports, k, k + 32, 3);
    good = lock_make(&r->out, k + 16, k + 46, 0) && good && more, more = lock_make(&r->out_reports, k + 16, k + 46, 3);
    mbedtls_platform_zeroize(k, sizeof k), mbedtls_platform_zeroize(r->master, sizeof r->master);
    return good && more;
}

// ---- picture and sound

// One packet of a stream: "head" are bytes that stand before the data (of the way H.264 is cut)
static void stream_send(struct rtc *r, struct stream *s, bool last, const uint8_t *head, size_t head_n, const uint8_t *data, size_t n)
{
    uint8_t p[ALL + 20], *a = p, more[4], seal[20];
    if (HEAD + head_n + n + TAG > ALL) return;
    *a++ = 0x80, *a++ = (uint8_t)(s->kind | (last ? 0x80 : 0));
    a = put32(put32(put16(a, s->number), s->stamp), s->ssrc), a = put(put(a, head, head_n), data, n);
    put32(more, s->rolled);
    if (!lock_turn(&r->out, s->ssrc, s->rolled, s->number, p + HEAD, head_n + n) || !lock_seal(&r->out, p, (size_t)(a - p), more, 4, seal)) return;
    a = put(a, seal, TAG);
    if (s == &r->picture && r->again) {
        r->again[s->number % RTC_AGAIN].number = s->number, r->again[s->number % RTC_AGAIN].n = (uint16_t)(a - p);
        memcpy(r->again[s->number % RTC_AGAIN].data, p, (size_t)(a - p));
    }
    s->packets++, s->bytes += (uint32_t)(head_n + n);
    if (!++s->number) s->rolled++;
    send(r, p, (size_t)(a - p));
}

static bool can(const struct rtc *r, const struct stream *s) { return r->locks && r->state >= RTC_SECURE && r->state < RTC_GONE && s->kind >= 0; }

void rtc_sound(struct rtc *r, const uint8_t *data, size_t n, uint32_t stamp, uint32_t ms)
{
    r->now = ms;
    if (!can(r, &r->sound)) return;
    r->sound.stamp = stamp, r->sound.at = ms;
    stream_send(r, &r->sound, false, NULL, 0, data, n);
}

// The next part of the picture begins behind 00 00 01. Returns its place, and "end" is where the one after it begins, or the end of all
static const uint8_t *part(const uint8_t *p, const uint8_t *end, const uint8_t **next)
{
    while (p + 3 <= end && (p[0] || p[1] || p[2] != 1)) p++;
    if (p + 3 > end) return NULL;
    const uint8_t *begin = p += 3;
    while (p + 3 <= end && (p[0] || p[1] || p[2] > 1)) p++;
    *next = p + 3 <= end ? p : end;
    return begin;
}

void rtc_picture(struct rtc *r, const uint8_t *data, size_t n, uint32_t stamp, uint32_t ms)
{
    enum { MOST = ALL - HEAD - TAG };
    const uint8_t *end = data + n, *next = data, *p = part(data, end, &next);
    r->now = ms;
    if (!can(r, &r->picture)) return;
    r->picture.stamp = stamp, r->picture.at = ms;
    while (p) {
        const uint8_t *after = next, *following = part(next, end, &after);
        size_t length = (size_t)(next - p);
        while (length && !p[length - 1]) length--;             // zeros behind a part belong to nothing
        if (length && length <= MOST) {
            stream_send(r, &r->picture, !following, NULL, 0, p, length);
        } else if (length) {                                   // too long for one packet: in pieces, RFC 6184 section 5.8
            uint8_t head[2] = { (uint8_t)((p[0] & 0xe0) | 28), (uint8_t)(0x80 | (p[0] & 0x1f)) };
            for (size_t at = 1; at < length;) {
                size_t now = length - at < MOST - 2 ? length - at : MOST - 2;
                if (at + now == length) head[1] |= 0x40;
                stream_send(r, &r->picture, !following && at + now == length, head, 2, p + at, now);
                at += now, head[1] &= 0x7f;
            }
        }
        p = following, next = after;
    }
}

// Once a second: how much we have sent, and which stamp belongs to which time. So the browser can bring sound and picture together
static void report(struct rtc *r, struct stream *s)
{
    uint8_t p[8 + 20 + 16 + 4 + 20], *a = p, seal[20];
    if (!can(r, s) || !s->packets) return;
    uint32_t fraction = (uint32_t)(((uint64_t)(r->now % 1000) << 32) / 1000);
    *a++ = 0x80, *a++ = 200, a = put32(put16(a, 6), s->ssrc);
    a = put32(put32(a, r->now / 1000 + 3900000000u), fraction), a = put32(a, s->stamp + (uint32_t)((uint64_t)(r->now - s->at) * (unsigned)s->rate / 1000));
    a = put32(put32(a, s->packets), s->bytes);
    *a++ = 0x81, *a++ = 202, a = put32(put16(a, 3), s->ssrc), a = put(a, "\1\2pi\0\0\0\0", 8);      // its name, as in the answer
    if (!lock_turn(&r->out_reports, s->ssrc, r->report >> 16, (uint16_t)r->report, p + 8, (size_t)(a - p) - 8)) return;
    a = put32(a, r->report | 0x80000000);
    if (!lock_seal(&r->out_reports, p, (size_t)(a - p), NULL, 0, seal)) return;
    r->report = (r->report + 1) & 0x7fffffff;
    a = put(a, seal, TAG);
    send(r, p, (size_t)(a - p));
}

static void once_more(struct rtc *r, uint16_t number)          // the browser misses this packet of the picture
{
    if (!r->again || r->again[number % RTC_AGAIN].number != number || !r->again[number % RTC_AGAIN].n) return;
    r->count.again++;
    send(r, r->again[number % RTC_AGAIN].data, r->again[number % RTC_AGAIN].n);
}

static void reports(struct rtc *r, const uint8_t *packet, size_t n)                // what the browser says about our streams
{
    uint8_t p[RTC_PACKET], seal[20];
    if (n < 8 + 4 + TAG || n > sizeof p || !r->locks) return;
    memcpy(p, packet, n), n -= TAG;
    if (!lock_seal(&r->theirs_reports, p, n, NULL, 0, seal) || !same(seal, packet + n, TAG)) return;
    uint32_t number = get32(p + n - 4);
    n -= 4;
    if (!(number & 0x80000000) || ((number &= 0x7fffffff) < r->reports_seen)) return;               // not locked, or one that somebody plays again
    r->reports_seen = number + 1, r->heard = r->now;
    if (!lock_turn(&r->theirs_reports, get32(p + 4), number >> 16, (uint16_t)number, p + 8, n - 8)) return;
    for (size_t at = 0; at + 8 <= n;) {
        size_t length = 4 * (size_t)(get16(p + at + 2) + 1);
        const uint8_t *q = p + at, *end = q + length;
        if (at + length > n) return;
        int what = q[0] & 0x1f;
        if (q[1] == 201 || q[1] == 200)                        // how much has arrived
            for (const uint8_t *b = q + (q[1] == 201 ? 8 : 28); what-- && b + 24 <= end; b += 24) {
                if (get32(b) == r->picture.ssrc) r->count.lost = b[4];
            }
        if (q[1] == 206 && (what == 1 || what == 4)) {         // "I cannot go on without a whole one", RFC 4585 section 6.3.1 and RFC 5104 section 4.3.1
            r->count.whole++;
            if (r->io.whole) r->io.whole(r->io.user);
        }
        if (q[1] == 205 && what == 1 && length >= 16 && get32(q + 8) == r->picture.ssrc)
            for (const uint8_t *b = q + 12; b + 4 <= end; b += 4) {
                once_more(r, get16(b));
                for (int bit = 0; bit < 16; bit++)
                    if (get16(b + 2) >> bit & 1) once_more(r, (uint16_t)(get16(b) + 1 + bit));
            }
        at += length;
    }
}

static void their_sound(struct rtc *r, const uint8_t *packet, size_t n)
{
    uint8_t p[RTC_PACKET], more[4], seal[20];
    if (n < HEAD + TAG || n > sizeof p || !r->locks || (packet[1] & 0x7f) != r->sound.kind) return;
    memcpy(p, packet, n), n -= TAG;
    uint16_t number = get16(p + 2);
    if (r->sound_begun && r->sound_ssrc != get32(p + 8)) r->sound_begun = false;
    // How often has their number begun again? As it is nearest to the last one. RFC 3711 section 3.3.1
    uint32_t rolled = !r->sound_begun ? 0 : r->sound_rolled;
    if (r->sound_begun && r->sound_number < 0x8000 && number > r->sound_number + 0x8000 && rolled) rolled--;
    else if (r->sound_begun && r->sound_number >= 0x8000 && number < r->sound_number - 0x8000) rolled++;
    put32(more, rolled);
    if (!lock_seal(&r->theirs, p, n, more, 4, seal) || !same(seal, packet + n, TAG)) return;
    if (!r->sound_begun || rolled > r->sound_rolled || (rolled == r->sound_rolled && number > r->sound_number)) r->sound_rolled = rolled, r->sound_number = number;
    r->sound_begun = true, r->sound_ssrc = get32(p + 8), r->heard = r->now;
    size_t at = HEAD + 4 * (size_t)(p[0] & 15);                // further sources, then an extension of the head
    if (p[0] & 0x10) at = at + 4 <= n ? at + 4 + 4 * (size_t)get16(p + at + 2) : n + 1;
    if (at > n || !lock_turn(&r->theirs, get32(p + 8), rolled, number, p + at, n - at)) return;
    if (p[0] & 0x20 && n > at) n = p[n - 1] <= n - at ? n - p[n - 1] : at;                          // what fills it up
    if (r->io.sound && n > at) r->io.sound(r->io.user, p + at, n - at, get32(p + 4));
}

// ---- the data channel: SCTP

enum { DATA, INIT, INIT_ACK, SACK, HEARTBEAT, HEARTBEAT_ACK, ABORT, SHUTDOWN, SHUTDOWN_ACK, ERROR_, COOKIE_ECHO, COOKIE_ACK, SHUTDOWN_COMPLETE = 14, RE_CONFIG = 130 };
enum { LAST = 1, FIRST = 2, UNORDERED = 4 };                   // flags of a piece
enum { CONTROL = 50, TEXT = 51, BYTES = 53, NO_TEXT = 56, NO_BYTES = 57 };         // what a message is, RFC 8831 section 8
enum { SCTP_HEAD = 12, WINDOW = RTC_PIECES * RTC_PIECE };

static bool after(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }         // of two numbers that begin again some day

static void tls_failed(struct rtc *r, int e) { if (e < 0 && e != MBEDTLS_ERR_SSL_WANT_READ && e != MBEDTLS_ERR_SSL_WANT_WRITE) over(r, "the lock has failed"); }

// Puts the head before what lies at p + SCTP_HEAD, and sends it through the lock
static void sctp_send(struct rtc *r, uint8_t *p, const uint8_t *end, uint32_t tag)
{
    size_t n = (size_t)(end - p);
    while (n & 3) p[n++] = 0;
    put32(put32(put16(put16(p, PORT), PORT), tag), 0);
    uint32_t c = crc(0x82f63b78, p, n);
    p[8] = (uint8_t)c, p[9] = (uint8_t)(c >> 8), p[10] = (uint8_t)(c >> 16), p[11] = (uint8_t)(c >> 24);        // the only number with the small end first
    tls_failed(r, mbedtls_ssl_write(&r->tls, p, n));
}

static uint8_t *chunk(uint8_t *p, int kind, int flags, size_t n) { *p++ = (uint8_t)kind, *p++ = (uint8_t)flags; return put16(p, (unsigned)(n + 4)); }

static void sack(struct rtc *r)                                // up to here all is there; of what came early, from where to where
{
    uint8_t p[SCTP_HEAD + 16 + 4 * RTC_PIECES], *a = p + SCTP_HEAD + 16;
    int gaps = 0;
    for (unsigned i = 2; i <= RTC_PIECES; i++) {
        #define HERE(i) (r->early[(r->seen + (i)) % RTC_PIECES].got && r->early[(r->seen + (i)) % RTC_PIECES].number == r->seen + (i))
        if (!HERE(i)) continue;
        unsigned to = i;
        while (to < RTC_PIECES && HERE(to + 1)) to++;
        a = put16(put16(a, i), to), gaps++, i = to;
        #undef HERE
    }
    put16(put16(put32(put32(chunk(p + SCTP_HEAD, SACK, 0, 12 + 4 * (size_t)gaps), r->seen), WINDOW), (unsigned)gaps), 0);
    r->answer = false;
    sctp_send(r, p, a, r->their_tag);
}

static void piece_send(struct rtc *r, struct piece *s)
{
    uint8_t p[SCTP_HEAD + 16 + RTC_PIECE + 4], *a = chunk(p + SCTP_HEAD, DATA, s->flags, 12 + (size_t)s->n);
    a = put32(put16(put16(put32(a, s->number), s->stream), s->turn), s->kind);
    s->at = r->now, s->tries++, s->missed = 0;
    sctp_send(r, p, put(a, s->data, s->n), r->their_tag);
}

static struct piece *waiting(struct rtc *r, unsigned i) { return &r->first[(r->from + i) % RTC_PIECES]; }

static void pieces_send(struct rtc *r)                         // as many as the other side has room for, and not all at once
{
    uint32_t out = 0;
    for (unsigned i = 0; i < r->waiting; i++) if (waiting(r, i)->tries && !waiting(r, i)->got) out += waiting(r, i)->n;
    for (unsigned i = 0; i < r->waiting && r->state < RTC_GONE; i++) {
        struct piece *s = waiting(r, i);
        if (s->tries || s->got) continue;
        if (out && (out + s->n > r->window || out + s->n > r->room)) break;
        piece_send(r, s), out += s->n;
    }
}

static bool say(struct rtc *r, uint16_t stream, uint32_t kind, const uint8_t *data, size_t n)
{
    size_t pieces = n ? (n + RTC_PIECE - 1) / RTC_PIECE : 1;
    if (r->sctp != JOINED || r->waiting + pieces > RTC_PIECES) return false;
    for (size_t i = 0; i < pieces; i++) {
        struct piece *s = waiting(r, r->waiting++);
        *s = (struct piece){ .number = r->next++, .kind = kind, .stream = stream, .turn = r->turn, .flags = (uint8_t)((i ? 0 : FIRST) | (i + 1 < pieces ? 0 : LAST)) };
        s->n = (uint16_t)(n < RTC_PIECE ? n : RTC_PIECE);
        if (n) memcpy(s->data, data, s->n);
        else s->n = 1, s->data[0] = 0;                         // there is no piece without a byte
        data += s->n, n -= n ? s->n : 0;
    }
    r->turn++;
    return true;
}

bool rtc_say(struct rtc *r, const void *data, size_t n, bool text, uint32_t ms)
{
    r->now = ms;
    if (r->state != RTC_OPEN || r->channel < 0 || !say(r, (uint16_t)r->channel, text ? n ? TEXT : NO_TEXT : n ? BYTES : NO_BYTES, data, n)) return false;
    pieces_send(r);
    return true;
}

static void message(struct rtc *r, uint16_t stream, uint32_t kind)                 // a whole one lies in r->message
{
    uint8_t *m = r->message;
    if (kind == CONTROL && r->message_n >= 12 && m[0] == 3) {  // "open a channel", RFC 8832 section 5.1
        size_t length = get16(m + 8);
        if (12 + length + get16(m + 10) > r->message_n) return;
        r->turn = 0, r->channel = stream;
        say(r, stream, CONTROL, (const uint8_t *)"\2", 1);
        enter(r, RTC_OPEN);
        if (length > 63) length = 63;
        memmove(m, m + 12, length), m[length] = 0;
        if (r->io.opened) r->io.opened(r->io.user, (const char *)m);
    } else if (kind != CONTROL && r->io.message && stream == r->channel) {
        bool nothing = kind == NO_TEXT || kind == NO_BYTES;
        r->io.message(r->io.user, m, nothing ? 0 : r->message_n, kind == TEXT || kind == NO_TEXT);
    }
}

static void piece(struct rtc *r, const struct piece *s)        // the next one in order
{
    if (s->flags & FIRST) r->message_n = 0, r->broken = false;
    if (r->message_n + s->n > RTC_MESSAGE) r->broken = true;
    if (!r->broken) memcpy(r->message + r->message_n, s->data, s->n), r->message_n += s->n;
    if (s->flags & LAST) {
        if (!r->broken) message(r, s->stream, s->kind);
        r->broken = true;
    }
}

static void data(struct rtc *r, int flags, const uint8_t *p, size_t n)
{
    if (r->sctp != JOINED || n <= 12) return;
    r->answer = true;
    uint32_t number = get32(p);
    if (!after(number, r->seen) || number - r->seen > RTC_PIECES) return;       // we have it already, or it is too far ahead
    struct piece *s = &r->early[number % RTC_PIECES];
    if (s->got) return;
    if (n - 12 > sizeof s->data) return over(r, "a piece of a message is too long");
    *s = (struct piece){ .number = number, .stream = get16(p + 4), .turn = get16(p + 6), .kind = get32(p + 8), .flags = (uint8_t)flags, .n = (uint16_t)(n - 12), .got = true };
    memcpy(s->data, p + 12, n - 12);
    while ((s = &r->early[(r->seen + 1) % RTC_PIECES])->got && s->number == r->seen + 1 && r->state < RTC_GONE) r->seen++, s->got = false, piece(r, s);
}

static void acknowledged(struct rtc *r, const uint8_t *p, size_t n)
{
    if (r->sctp != JOINED || n < 12) return;
    uint32_t up_to = get32(p), highest = up_to;
    unsigned gaps = get16(p + 8), freed = 0;
    if (after(up_to, r->next - 1) || 12 + 4 * (size_t)gaps > n) return;            // it has seen what we have not sent
    r->room = get32(p + 4);
    for (unsigned i = 0; i < r->waiting; i++) {
        struct piece *s = waiting(r, i);
        bool here = !after(s->number, up_to);
        for (unsigned g = 0; g < gaps && !here; g++) here = s->number - up_to >= get16(p + 12 + 4 * g) && s->number - up_to <= get16(p + 14 + 4 * g);
        if (!here) continue;
        if (!s->got && s->tries == 1) {                        // how long is the way? RFC 9260 section 6.3.1
            uint32_t took = r->now - s->at;
            r->rtt = r->rtt ? (7 * r->rtt + took) / 8 : took, r->wait = 3 * r->rtt < RESEND ? RESEND : 3 * r->rtt < SLOWEST ? 3 * r->rtt : SLOWEST;
        }
        if (!s->got) r->window += s->n;                        // it arrives, so there may be more
        s->got = true;
        if (after(s->number, highest)) highest = s->number;
    }
    if (r->window > WINDOW) r->window = WINDOW;
    while (r->waiting && waiting(r, 0)->got) r->from = (r->from + 1) % RTC_PIECES, r->waiting--, freed++;
    for (unsigned i = 0; i < r->waiting && r->state < RTC_GONE; i++) {
        struct piece *s = waiting(r, i);                       // others that went later are there, three times: this one is lost
        if (!s->got && s->tries && after(highest, s->number) && ++s->missed == 3) r->window = r->window / 2 < 4 * RTC_PIECE ? 4 * RTC_PIECE : r->window / 2, piece_send(r, s);
    }
    pieces_send(r);
}

static void greeted(struct rtc *r, const uint8_t *p, size_t n)                     // the browser begins an association
{
    uint8_t out[SCTP_HEAD + 20 + 4 + sizeof r->cookie], *a;
    if (n < 16 || !get32(p) || r->sctp == JOINED) return;
    r->their_tag = get32(p), r->room = get32(p + 4), r->seen = get32(p + 12) - 1;
    r->sctp = GREETED;
    a = put32(put32(chunk(out + SCTP_HEAD, INIT_ACK, 0, 16 + 4 + sizeof r->cookie), r->tag), WINDOW);
    a = put32(put16(put16(a, 1024), 1024), r->next), a = put(put16(put16(a, 7), 4 + sizeof r->cookie), r->cookie, sizeof r->cookie);
    sctp_send(r, out, a, r->their_tag);
}

static void reconfigured(struct rtc *r, const uint8_t *p, size_t n)                // a channel is closed: its stream begins anew, RFC 6525
{
    uint8_t out[SCTP_HEAD + 4 + 12], *a;
    if (r->sctp != JOINED || n < 16 || get16(p) != 13 || get16(p + 2) < 16 || get16(p + 2) > n) return;
    r->reset = get32(p + 4);
    bool all = get16(p + 2) == 16;
    for (const uint8_t *s = p + 16; s + 2 <= p + get16(p + 2); s += 2) all = all || get16(s) == r->channel;
    a = put32(put32(put16(put16(chunk(out + SCTP_HEAD, RE_CONFIG, 0, 12), 16), 12), r->reset), 1);             // "done"
    sctp_send(r, out, a, r->their_tag);
    if (all && r->channel >= 0) r->channel = -1, enter(r, RTC_SECURE);
}

static void sctp(struct rtc *r, uint8_t *p, size_t n)
{
    if (n < SCTP_HEAD + 4 || get16(p + 2) != PORT) return;
    uint32_t theirs = (uint32_t)p[8] | (uint32_t)p[9] << 8 | (uint32_t)p[10] << 16 | (uint32_t)p[11] << 24, tag = get32(p + 4);
    put32(p + 8, 0);
    if (crc(0x82f63b78, p, n) != theirs) return;
    if (tag != (p[SCTP_HEAD] == INIT ? 0 : r->tag)) return;
    for (size_t at = SCTP_HEAD; at + 4 <= n && r->state < RTC_GONE;) {
        size_t length = get16(p + at + 2);
        const uint8_t *q = p + at + 4;
        if (length < 4 || at + length > n) return;
        int kind = p[at];
        length -= 4;
        if (kind == DATA) data(r, p[at + 1], q, length);
        else if (kind == SACK) acknowledged(r, q, length);
        else if (kind == INIT) greeted(r, q, length);
        else if (kind == RE_CONFIG) reconfigured(r, q, length);
        else if (kind == COOKIE_ECHO && r->sctp != CLOSED && length == sizeof r->cookie && same(q, r->cookie, length)) {
            uint8_t out[SCTP_HEAD + 4];
            r->sctp = JOINED;
            sctp_send(r, out, chunk(out + SCTP_HEAD, COOKIE_ACK, 0, 0), r->their_tag);
        } else if (kind == HEARTBEAT && length <= RTC_PIECE) {
            uint8_t out[SCTP_HEAD + 4 + RTC_PIECE + 4];
            sctp_send(r, out, put(chunk(out + SCTP_HEAD, HEARTBEAT_ACK, 0, length), q, length), r->their_tag);
        } else if (kind == ABORT) {
            over(r, "the browser has ended it");
        } else if (kind == SHUTDOWN) {
            uint8_t out[SCTP_HEAD + 4];
            sctp_send(r, out, chunk(out + SCTP_HEAD, SHUTDOWN_ACK, 0, 0), r->their_tag);
            over(r, "the browser has ended it");
        }
        at += (4 + length + 3) & ~(size_t)3;
    }
    if (r->answer && r->state < RTC_GONE) sack(r);
    if (r->sctp == JOINED && r->state < RTC_GONE) pieces_send(r);
}

static void sctp_tick(struct rtc *r)
{
    for (unsigned i = 0; i < r->waiting; i++) {
        struct piece *s = waiting(r, i);
        if (s->got || !s->tries || r->now - s->at < r->wait) continue;
        if (s->tries > 10) return over(r, "the browser does not take our messages");
        r->wait = 2 * r->wait < SLOWEST ? 2 * r->wait : SLOWEST, r->window = 4 * RTC_PIECE;
        return piece_send(r, s);                               // one is enough to see whether anybody is there
    }
}

// ---- the lock: DTLS

static int tls_out(void *r, const unsigned char *p, size_t n) { send(r, p, n); return (int)n; }

static int tls_in(void *of, unsigned char *to, size_t n)
{
    struct rtc *r = of;
    if (!r->in) return MBEDTLS_ERR_SSL_WANT_READ;
    if (n > r->in_n) n = r->in_n;
    memcpy(to, r->in, n), r->in = NULL;
    return (int)n;
}

static void tls_timer(void *of, uint32_t between, uint32_t end) { struct rtc *r = of; r->timer = r->now, r->between = between, r->end = end; }
static int tls_late(void *of) { struct rtc *r = of; return !r->end ? -1 : r->now - r->timer >= r->end ? 2 : r->now - r->timer >= r->between; }
static int tls_random(void *of, unsigned char *to, size_t n) { struct rtc *r = of; return r->io.random(r->io.user, to, n); }

static void tls_secret(void *of, mbedtls_ssl_key_export_type kind, const unsigned char *secret, size_t n, const unsigned char client[32], const unsigned char server[32],
                       mbedtls_tls_prf_types prf)
{
    struct rtc *r = of;
    if (kind != MBEDTLS_SSL_KEY_EXPORT_TLS12_MASTER_SECRET || n != sizeof r->master) return;
    memcpy(r->master, secret, n), memcpy(r->both, client, 32), memcpy(r->both + 32, server, 32), r->prf = prf, r->have_master = true;
}

static void tls_end(struct rtc *r)
{
    if (r->made) mbedtls_ssl_free(&r->tls), mbedtls_ssl_config_free(&r->config);
    r->made = false;
}

static bool tls_begin(struct rtc *r)
{
    static const mbedtls_ssl_srtp_profile profiles[] = { MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80, MBEDTLS_TLS_SRTP_UNSET };
    static const int suites[] = { MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0 };             // each browser has to know it, RFC 8827 section 6.5
    mbedtls_ssl_init(&r->tls), mbedtls_ssl_config_init(&r->config), r->made = true;
    if (mbedtls_ssl_config_defaults(&r->config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT)) return false;
    mbedtls_ssl_conf_rng(&r->config, tls_random, r);
    mbedtls_ssl_conf_ciphersuites(&r->config, suites);
    mbedtls_ssl_conf_authmode(&r->config, MBEDTLS_SSL_VERIFY_OPTIONAL);            // it has to show its paper; nobody has signed that, and what counts is looked at in proven()
    mbedtls_ssl_conf_handshake_timeout(&r->config, 200, 3000);
#if defined(MBEDTLS_SSL_DTLS_HELLO_VERIFY)
    mbedtls_ssl_conf_dtls_cookies(&r->config, NULL, NULL, NULL);                   // whoever gets here has shown its address with a password already
#endif
    if (mbedtls_ssl_conf_own_cert(&r->config, (mbedtls_x509_crt *)&r->host->paper, (mbedtls_pk_context *)&r->host->key) ||
        mbedtls_ssl_conf_dtls_srtp_protection_profiles(&r->config, profiles) || mbedtls_ssl_setup(&r->tls, &r->config)) return false;
    mbedtls_ssl_set_mtu(&r->tls, ALL);
    mbedtls_ssl_set_export_keys_cb(&r->tls, tls_secret, r);
    mbedtls_ssl_set_timer_cb(&r->tls, r, tls_timer, tls_late);
    mbedtls_ssl_set_bio(&r->tls, r, tls_out, tls_in, NULL);
    return true;
}

static bool proven(struct rtc *r)                              // is its paper the one of the offer?
{
    uint8_t is[32];
    const mbedtls_x509_crt *paper = mbedtls_ssl_get_peer_cert(&r->tls);
    return paper && !mbedtls_sha256(paper->raw.p, paper->raw.len, is, 0) && same(is, r->offer.fingerprint, 32);
}

static void tls(struct rtc *r)                                 // goes on as far as it can
{
    uint8_t p[RTC_PACKET + 64];
    if (r->state == RTC_FOUND) {
        int e = mbedtls_ssl_handshake(&r->tls);
        if (e == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE) return;
        if (e) return over(r, "no lock could be agreed on");
        if (!proven(r)) return over(r, "this is not the browser of the offer");
        if (!locks_make(r)) return over(r, "there are no keys for picture and sound");
        enter(r, RTC_SECURE);
        if (r->io.whole && r->picture.kind >= 0) r->io.whole(r->io.user);
    }
    while (r->state >= RTC_SECURE && r->state < RTC_GONE) {
        int n = mbedtls_ssl_read(&r->tls, p, sizeof p);
        if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || !n) return over(r, "the browser has ended it");
        if (n < 0) { if (n != MBEDTLS_ERR_SSL_WANT_READ && n != MBEDTLS_ERR_SSL_WANT_WRITE) over(r, "the lock has failed"); return; }
        r->heard = r->now;
        sctp(r, p, (size_t)n);
    }
}

// ---- a connection

struct rtc *rtc_new(const struct rtc_host *h, const struct rtc_io *io)
{
    struct rtc *r = mbedtls_calloc(1, sizeof *r);
    if (!r) return NULL;
    r->io = *io, r->host = h, r->channel = -1;
    r->again = mbedtls_calloc(RTC_AGAIN, sizeof *r->again), r->message = mbedtls_calloc(1, RTC_MESSAGE + 1);
    r->first = mbedtls_calloc(RTC_PIECES, sizeof *r->first), r->early = mbedtls_calloc(RTC_PIECES, sizeof *r->early);
    if (r->again && r->message && r->first && r->early) return r;
    rtc_free(r);
    return NULL;
}

static void clean(struct rtc *r)
{
    tls_end(r), locks_free(r);
    mbedtls_platform_zeroize(r->master, sizeof r->master), mbedtls_platform_zeroize(r->both, sizeof r->both), mbedtls_platform_zeroize(r->password, sizeof r->password);
}

void rtc_free(struct rtc *r)
{
    if (!r) return;
    clean(r);
    mbedtls_free(r->again), mbedtls_free(r->message), mbedtls_free(r->first), mbedtls_free(r->early);
    mbedtls_platform_zeroize(r, sizeof *r), mbedtls_free(r);
}

static bool letters(struct rtc *r, char *to, int n)            // a password that can stand in an answer
{
    static const char all[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (r->io.random(r->io.user, (uint8_t *)to, (size_t)n)) return false;
    for (int i = 0; i < n; i++) to[i] = all[(uint8_t)to[i] & 63];
    to[n] = 0;
    return true;
}

bool rtc_start(struct rtc *r, const struct rtc_offer *offer, struct rtc_answer *answer, uint32_t ms)
{
    static const char hex[] = "0123456789ABCDEF";
    uint32_t some[7];
    clean(r);
    struct rtc old = *r;                                       // only what belongs to this place and not to a connection stays
    memset(r, 0, sizeof *r);
    r->io = old.io, r->host = old.host, r->again = old.again, r->message = old.message, r->first = old.first, r->early = old.early, r->channel = -1, r->broken = true;
    mbedtls_platform_zeroize(&old, sizeof old);
    r->now = r->since = r->heard = ms, r->offer = *offer;
    const int sound = offer->sound == 9 && !offer->wide ? 0 : offer->sound;
    memset(r->again, 0, RTC_AGAIN * sizeof *r->again), memset(r->early, 0, RTC_PIECES * sizeof *r->early);
    size_t name = strnlen(offer->name, sizeof offer->name), password = strnlen(offer->password, sizeof offer->password);
    if (name < 4 || name > 256 || password < 22 || password > 256 || offer->picture > 127 || offer->sound > 127) return false;
    if (!letters(r, r->name, 8) || !letters(r, r->password, 32) || r->io.random(r->io.user, (uint8_t *)some, sizeof some) ||
        r->io.random(r->io.user, r->cookie, sizeof r->cookie) || !tls_begin(r)) return clean(r), false;
    r->picture = (struct stream){ .kind = offer->picture, .ssrc = some[0] | 1, .number = (uint16_t)(some[1] >> 17), .rate = 90000 };        // the first half: so it does not begin
    r->sound = (struct stream){ .kind = sound, .ssrc = sound == 9 ? (some[2] & 0xffff0000) | RTC_WIDE : some[2] & ~1u, .number = (uint16_t)(some[3] >> 17), .rate = 8000 };           // again in its first second
    r->tag = some[4] | 1, r->next = some[5], r->report = 0;
    r->window = 10 * RTC_PIECE, r->room = WINDOW, r->wait = 1000;
    memcpy(answer->name, r->name, sizeof r->name), memcpy(answer->password, r->password, sizeof r->password);
    for (int i = 0; i < 32; i++) {
        char *to = answer->fingerprint + 3 * i;
        to[0] = hex[r->host->fingerprint[i] >> 4], to[1] = hex[r->host->fingerprint[i] & 15], to[2] = i < 31 ? ':' : 0;
    }
    answer->picture = r->picture.ssrc, answer->sound = r->sound.ssrc;
    enter(r, RTC_WAITS);
    return true;
}

static bool is_from(const struct rtc *r, const struct rtc_address *from) { return r->known && !memcmp(r->to.ip, from->ip, 4) && r->to.port == from->port; }

bool rtc_mine(const struct rtc *r, const struct rtc_address *from, const uint8_t *packet, size_t n)
{
    if (r->state == RTC_NOTHING || r->state == RTC_GONE) return false;
    return is_stun(packet, n) ? names_us(r, packet, n) : is_from(r, from);
}

void rtc_packet(struct rtc *r, const struct rtc_address *from, const uint8_t *packet, size_t n, uint32_t ms)
{
    r->now = ms;
    if (r->state == RTC_NOTHING || r->state == RTC_GONE || !n || n > RTC_PACKET) return;
    if (is_stun(packet, n)) return stun(r, from, packet, n);
    if (!is_from(r, from)) return;
    if (packet[0] >= 20 && packet[0] < 64) {                   // which layer it is for says its first byte, RFC 7983
        r->in = packet, r->in_n = n;
        tls(r);
        r->in = NULL;
    } else if (packet[0] >= 128 && packet[0] < 192 && n > 2) {
        if (packet[1] >= 192 && packet[1] < 224) reports(r, packet, n);
        else their_sound(r, packet, n);
    }
}

void rtc_tick(struct rtc *r, uint32_t ms)
{
    r->now = ms;
    if (r->state == RTC_NOTHING || r->state == RTC_GONE) return;
    if (r->state == RTC_WAITS && ms - r->since > FOUND_IN) return over(r, "the browser has not found us");
    if (r->state == RTC_FOUND && ms - r->since > SECURE_IN) return over(r, "the browser has not finished");
    if (r->state >= RTC_FOUND && ms - r->heard > SILENT) return over(r, "nothing comes from the browser any more");
    if (r->state == RTC_FOUND && tls_late(r) == 2) tls(r);     // what we have sent may be lost
    if (r->state < RTC_SECURE || r->state == RTC_GONE) return;
    if (ms - r->reported >= 1000) r->reported = ms, report(r, &r->picture), report(r, &r->sound);
    if (r->sctp == JOINED) sctp_tick(r);
}

enum rtc_state rtc_state(const struct rtc *r) { return r->state; }
const char *rtc_why(const struct rtc *r) { return r->why ? r->why : ""; }

void rtc_hang_up(struct rtc *r, const char *why)
{
    if (r->state >= RTC_SECURE && r->state < RTC_GONE) mbedtls_ssl_close_notify(&r->tls);
    if (r->state != RTC_NOTHING) over(r, why);
}

void rtc_counted(const struct rtc *r, struct rtc_count *c)
{
    *c = r->count;
    c->packets = r->picture.packets, c->bytes = r->picture.bytes, c->rtt_ms = r->rtt;
}
