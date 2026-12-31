// The server's half of ssh, in the order of its layers: packets, key exchange, login, and the one session with its command or its shell.
//
// There is one choice for each thing, so nobody can talk us into a weak one: keys from X25519, alone or together with ML-KEM-768; the Pi proves
// itself with Ed25519, and so does whoever comes in; everything is encrypted with ChaCha20 and sealed with Poly1305. All of these come from
// Monocypher and mlkem-native, SHA-256 from wpa_supplicant. This file only puts them together, as these say:
//   RFC 4253: packets and keys. RFC 4252: the login. RFC 4254: sessions. RFC 4251: how numbers and texts are written. RFC 8731: X25519.
//   PROTOCOL and PROTOCOL.chacha20poly1305 of OpenSSH: strict key exchange, and the encryption. draft-ietf-sshm-mlkem-hybrid-kex: ML-KEM.
#include "ssh.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#define MLK_CONFIG_PARAMETER_SET 768                           // see mlkem.c
#include "mlkem_native.h"
#include <string.h>

typedef uint8_t u8;                                            // the next header uses these names
typedef uint32_t u32;
typedef uint64_t u64;
#include "crypto/sha256_i.h"

// The first byte of each message says what it is
enum { DISCONNECT = 1, IGNORE, UNIMPLEMENTED, DEBUG, SERVICE_REQUEST, SERVICE_ACCEPT, KEXINIT = 20, NEWKEYS, KEX_INIT = 30, KEX_REPLY,
       USERAUTH_REQUEST = 50, USERAUTH_FAILURE, USERAUTH_SUCCESS, USERAUTH_PK_OK = 60, GLOBAL_REQUEST = 80, REQUEST_SUCCESS, REQUEST_FAILURE,
       CHANNEL_OPEN_REQUEST = 90, OPEN_CONFIRMATION, OPEN_FAILURE, WINDOW_ADJUST, DATA, EXTENDED_DATA, END_OF_INPUT, CLOSE, CHANNEL_REQUEST,
       CHANNEL_SUCCESS, CHANNEL_FAILURE };
enum { PROTOCOL_ERROR = 2, KEY_EXCHANGE_FAILED = 3, BY_APPLICATION = 11 };     // why somebody gets sent away, RFC 4253 section 11.1
enum { UNKNOWN_TYPE = 3, NO_ROOM = 4 };                        // or gets no session, RFC 4254 section 5.1

enum { TAG = 16, HEAD = 5 };                                   // bytes behind and before what a packet carries
enum { ROOM = 2048 };                                          // for all that one packet can make us answer: ssh_take() takes none without it
enum { TRIES = 20 };                                           // to log in. A client asks once for each key that its owner has
enum { MLKEM_PUBLIC = 1184, MLKEM_SENT = 1088 };

#define VERSION_LINE "SSH-2.0-rpi_flow_baremetal"
#define KEY_KIND "ssh-ed25519"

static void over(struct ssh *s, uint32_t code, const char *why);

// ---- reading a message: numbers and strings, RFC 4251 section 5. Behind its end there are only zeros, and "bad" remembers that

struct piece { const uint8_t *at; size_t n; };
struct reader { const uint8_t *at; size_t left; bool bad; };

static struct piece take(struct reader *r, size_t n)
{
    if (n > r->left) r->bad = true, n = r->left = 0;
    struct piece p = { r->at, n };
    r->at += n, r->left -= n;
    return p;
}

static uint8_t get_byte(struct reader *r) { struct piece p = take(r, 1); return p.n ? *p.at : 0; }

static uint32_t big_endian(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static uint32_t get_number(struct reader *r) { struct piece p = take(r, 4); return p.n ? big_endian(p.at) : 0; }
static struct piece get_string(struct reader *r) { return take(r, get_number(r)); }

static bool is(struct piece p, const char *s) { return p.n == strlen(s) && !memcmp(p.at, s, p.n); }

static struct piece next_name(struct piece *list)              // of names with commas between them
{
    size_t n = 0;
    while (n < list->n && list->at[n] != ',') n++;
    struct piece name = { list->at, n };
    n += n < list->n;
    list->at += n, list->n -= n;
    return name;
}

static bool has(struct piece list, const char *name)
{
    while (list.n)
        if (is(next_name(&list), name)) return true;
    return false;
}

// ---- writing one. It goes straight to where the packet will be: begin(), the pieces, end()

static void put(struct ssh *s, const void *from, size_t n)
{
    if (n > sizeof s->out - s->out_n) return;                  // cannot happen: whoever writes has made sure of ROOM
    memcpy(s->out + s->out_n, from, n);
    s->out_n += n;
}

static void put_byte(struct ssh *s, uint8_t b) { put(s, &b, 1); }
static void set_number(uint8_t *to, uint32_t v) { to[0] = (uint8_t)(v >> 24), to[1] = (uint8_t)(v >> 16), to[2] = (uint8_t)(v >> 8), to[3] = (uint8_t)v; }
static void put_number(struct ssh *s, uint32_t v) { uint8_t b[4]; set_number(b, v); put(s, b, 4); }
static void put_string(struct ssh *s, const void *from, size_t n) { put_number(s, (uint32_t)n); put(s, from, n); }
static void put_text(struct ssh *s, const char *text) { put_string(s, text, strlen(text)); }

static void begin(struct ssh *s, uint8_t message)
{
    s->begin = s->out_n;
    s->out_n += HEAD;                                          // end() knows how long it is
    put_byte(s, message);
}

// ---- packets, RFC 4253 section 6: length, length of the padding, the message, padding. Then the seal.
// The key has two halves: the first one encrypts everything but the length, and the second one only the length. The number of the packet makes
// each one different. Whoever does not know the key can change nothing in it: the seal is over the encrypted bytes

static void crypt(const struct ssh_lock *l, bool length, uint8_t *at, size_t n)                    // the same one locks and unlocks
{
    uint8_t number[8] = { 0 };
    set_number(number + 4, l->number);
    crypto_chacha20_djb(at, at, n, l->key + (length ? 32 : 0), number, length ? 0 : 1);
}

static void seal(const struct ssh_lock *l, const uint8_t *packet, size_t n, uint8_t to[TAG])
{
    uint8_t number[8] = { 0 }, key[32];
    set_number(number + 4, l->number);
    crypto_chacha20_djb(key, NULL, sizeof key, l->key, number, 0);
    crypto_poly1305(to, packet, n, key);
    crypto_wipe(key, sizeof key);
}

static void count(struct ssh *s, struct ssh_lock *l)           // no number may come twice with the same key. Clients ask for new keys long before that
{
    if (++l->number == UINT32_MAX - 9) over(s, PROTOCOL_ERROR, "too many packets without new keys");
}

static void end(struct ssh *s)
{
    uint8_t *packet = s->out + s->begin;
    const size_t n = s->out_n - s->begin - HEAD, counted = n + (s->lock_out.on ? 1 : HEAD);         // the length does not count if it is encrypted by itself
    size_t padding = 8 - counted % 8;
    if (padding < 4) padding += 8;
    set_number(packet, (uint32_t)(1 + n + padding));
    packet[4] = (uint8_t)padding;
    put(s, (const uint8_t[12]){ 0 }, padding);                 // random ones would hide nothing more: they get encrypted, too
    if (s->lock_out.on) {
        uint8_t tag[TAG];
        crypt(&s->lock_out, true, packet, 4);
        crypt(&s->lock_out, false, packet + 4, 1 + n + padding);
        seal(&s->lock_out, packet, HEAD + n + padding, tag);
        put(s, tag, TAG);
    }
    count(s, &s->lock_out);
}

static void over(struct ssh *s, uint32_t code, const char *why)
{
    if (s->state == SSH_OVER) return;
    s->state = SSH_OVER;
    s->why = why;
    if (!why || !s->greeted || sizeof s->out - s->out_n < ROOM / 4) return;
    begin(s, DISCONNECT);
    put_number(s, code);
    put_text(s, why);
    put_text(s, "");                                           // the language
    end(s);
}

// ---- key exchange, RFC 4253 section 7. Both send lists of what they know (KEXINIT). Then each makes a secret for this one time, and sends its
// open half (KEX_INIT, KEX_REPLY). From both together comes the shared secret, which nobody else can know. The Pi signs all of that with its own
// key, and from NEWKEYS on everything is locked with keys that are made from the shared secret

enum { BLOB = 4 + sizeof KEY_KIND - 1 + 4 + 32 };              // a key as it gets sent: its kind, and the open half

static void make_blob(uint8_t to[BLOB], const uint8_t open[32])
{
    memcpy(to, SSH_KEY_HEAD, BLOB - 32);
    memcpy(to + BLOB - 32, open, 32);
}

static void hash_start(uint64_t *h)
{
    _Static_assert(sizeof(struct sha256_state) <= sizeof((struct ssh *)0)->hash, "it does not fit");
    sha256_init((struct sha256_state *)h);
}

static void hash_add(uint64_t *h, const void *from, size_t n) { sha256_process((struct sha256_state *)h, from, n); }

static void hash_string(uint64_t *h, const void *from, size_t n)
{
    uint8_t length[4];
    set_number(length, (uint32_t)n);
    hash_add(h, length, sizeof length);
    hash_add(h, from, n);
}

static void hash_end(uint64_t *h, uint8_t to[32])
{
    sha256_done((struct sha256_state *)h, to);
    crypto_wipe(h, sizeof(struct sha256_state));
}

// The last name in the first list is no method: it says that we know strict key exchange. Who listens in on both could otherwise take away the
// first packets behind NEWKEYS, and nobody would notice ("Terrapin", CVE-2023-48795)
static const char *const methods[] = { "mlkem768x25519-sha256", "curve25519-sha256", "curve25519-sha256@libssh.org" };
static const char *const lists[] = {                           // what we know, in the order of RFC 4253 section 7.1
    "mlkem768x25519-sha256,curve25519-sha256,curve25519-sha256@libssh.org,kex-strict-s-v00@openssh.com",
    KEY_KIND,                                                  // of the Pi's key
    "chacha20-poly1305@openssh.com", "chacha20-poly1305@openssh.com",              // from the client, to the client
    "hmac-sha2-256", "hmac-sha2-256",                          // seals. Nobody uses them: this encryption has its own. Some clients want a name here
    "none", "none",                                            // packing
    "", "",                                                    // languages
};
enum { METHODS, HOST_KEYS, SEAL_IN = 4, SEAL_OUT, LISTS = sizeof lists / sizeof *lists };

static void send_lists(struct ssh *s)
{
    uint8_t cookie[16];
    s->random(cookie, sizeof cookie);
    begin(s, KEXINIT);
    put(s, cookie, sizeof cookie);
    for (int i = 0; i < LISTS; i++) put_text(s, lists[i]);
    put_byte(s, 0);                                            // no guess: see take_lists()
    put_number(s, 0);
    s->lists_n = s->out_n - s->begin - HEAD;
    memcpy(s->lists, s->out + s->begin + HEAD, s->lists_n);    // the signature is over them, too
    end(s);
}

static void take_lists(struct ssh *s, struct reader r, struct piece whole)
{
    struct piece theirs[LISTS];
    take(&r, 16);                                              // random numbers, so that no exchange is like another
    for (int i = 0; i < LISTS; i++) theirs[i] = get_string(&r);
    // The client may send its half right behind this, for the first method in its list. If that is not the first one in ours, it has to be ignored
    const bool guess = get_byte(&r);
    if (r.bad) return over(s, PROTOCOL_ERROR, "a broken list of methods");
    struct piece names = theirs[METHODS], keys = theirs[HOST_KEYS];
    s->skip = guess && !(is(next_name(&names), methods[0]) && is(next_name(&keys), KEY_KIND));

    int method = -1;                                           // the first one in their list that we know as well
    for (names = theirs[METHODS]; names.n && method < 0;) {
        struct piece name = next_name(&names);
        for (int i = 0; i < (int)(sizeof methods / sizeof *methods); i++)
            if (is(name, methods[i])) method = i;
    }
    bool same = method >= 0;
    for (int i = HOST_KEYS; i < LISTS; i++)
        if (*lists[i] && i != SEAL_IN && i != SEAL_OUT) same = same && has(theirs[i], lists[i]);
    if (!same) return over(s, KEY_EXCHANGE_FAILED, "no common method. Here they are curve25519-sha256, ssh-ed25519 and chacha20-poly1305@openssh.com");
    s->hybrid = method == 0;
    if (s->first) s->strict = has(theirs[METHODS], "kex-strict-c-v00@openssh.com");
    else send_lists(s);

    // What gets signed in the end, RFC 4253 section 8. The rest of it follows in take_half() and answer()
    uint8_t blob[BLOB];
    make_blob(blob, s->host->open);
    hash_start(s->hash);
    hash_string(s->hash, s->version, strlen(s->version));
    hash_string(s->hash, VERSION_LINE, sizeof VERSION_LINE - 1);
    hash_string(s->hash, whole.at, whole.n);
    hash_string(s->hash, s->lists, s->lists_n);
    hash_string(s->hash, blob, sizeof blob);
    s->kex = KEX_HALF;
}

static void take_half(struct ssh *s, struct reader r)          // of X25519, and before it that of ML-KEM if both go together
{
    struct piece half = get_string(&r);
    if (half.n != (s->hybrid ? MLKEM_PUBLIC + 32 : 32)) return over(s, PROTOCOL_ERROR, "a broken half of a key");
    hash_string(s->hash, half.at, half.n);
    s->half = half.at;                                         // stays where it is: ssh_take() takes nothing before the work is done
    s->kex = KEX_WORK;
    s->step = 0;
}

static void lock_key(const struct ssh *s, const uint8_t exchange[32], char letter, uint8_t to[64])                 // RFC 4253 section 7.2
{
    uint64_t h[sizeof s->hash / 8];
    hash_start(h);
    hash_add(h, s->shared, s->shared_n);
    hash_add(h, exchange, 32);
    hash_add(h, &letter, 1);
    hash_add(h, s->session, sizeof s->session);
    hash_end(h, to);
    hash_start(h);
    hash_add(h, s->shared, s->shared_n);
    hash_add(h, exchange, 32);
    hash_add(h, to, 32);
    hash_end(h, to + 32);
}

static void answer(struct ssh *s)                              // RFC 8731 section 3: our half, and the signature
{
    const size_t n = s->hybrid ? MLKEM_SENT + 32 : 32;
    uint8_t exchange[32], signature[64], blob[BLOB];
    hash_string(s->hash, s->answer, n);
    hash_add(s->hash, s->shared, s->shared_n);
    hash_end(s->hash, exchange);
    if (s->first) memcpy(s->session, exchange, sizeof exchange);                   // the name of this connection until its end
    crypto_ed25519_sign(signature, s->host->secret, exchange, sizeof exchange);
    make_blob(blob, s->host->open);
    begin(s, KEX_REPLY);
    put_string(s, blob, sizeof blob);
    put_string(s, s->answer, n);
    put_number(s, 4 + sizeof KEY_KIND - 1 + 4 + sizeof signature);
    put_text(s, KEY_KIND);
    put_string(s, signature, sizeof signature);
    end(s);
    begin(s, NEWKEYS);
    end(s);
    lock_key(s, exchange, 'D', s->lock_out.key);
    lock_key(s, exchange, 'C', s->next_in);
    s->lock_out.on = true;
    if (s->strict) s->lock_out.number = 0;
    crypto_wipe(s->shared, sizeof s->shared);
    s->kex = KEX_NEWKEYS;
}

static void share_one(struct ssh *s)                           // the secret of X25519 alone, as a number without zeros before it: RFC 4251 section 5, mpint
{
    size_t zeros = 0, n = 4;
    while (!s->secret[zeros]) zeros++;                         // ssh_work() has made sure that something is in it
    if (s->secret[zeros] & 0x80) s->shared[n++] = 0;           // or it would be a negative one
    memcpy(s->shared + n, s->secret + zeros, sizeof s->secret - zeros);
    s->shared_n = n + sizeof s->secret - zeros;
    set_number(s->shared, (uint32_t)(s->shared_n - 4));
}

static bool share_two(struct ssh *s)                           // the secret of ML-KEM and the one of X25519: both have to be broken to know it
{
    uint8_t random[32], kem[32];
    uint64_t h[sizeof s->hash / 8];
    s->random(random, sizeof random);
    const bool good = !PQCP_MLKEM_NATIVE_MLKEM768_enc_derand(s->answer, kem, s->half, random);
    hash_start(h);
    hash_add(h, kem, sizeof kem);
    hash_add(h, s->secret, sizeof s->secret);
    hash_end(h, s->shared + 4);
    set_number(s->shared, 32);
    s->shared_n = 4 + 32;
    crypto_wipe(random, sizeof random);
    crypto_wipe(kem, sizeof kem);
    return good;
}

bool ssh_work(struct ssh *s)
{
    static const uint8_t nothing[32];
    if (s->state == SSH_OVER || s->kex != KEX_WORK) return false;
    switch (s->step++) {
    case 0:
        s->random(s->once, sizeof s->once);
        crypto_x25519_public_key(s->answer + (s->hybrid ? MLKEM_SENT : 0), s->once);
        break;
    case 1:
        crypto_x25519(s->secret, s->once, s->half + (s->hybrid ? MLKEM_PUBLIC : 0));
        crypto_wipe(s->once, sizeof s->once);
        if (!crypto_verify32(s->secret, nothing)) over(s, PROTOCOL_ERROR, "a half of a key that gives no secret");         // RFC 8731 section 3
        break;
    case 2:
        if (!s->hybrid) share_one(s);
        else if (!share_two(s)) over(s, PROTOCOL_ERROR, "a broken half of a key");
        crypto_wipe(s->secret, sizeof s->secret);
        break;
    default:
        answer(s);
    }
    return true;
}

static void take_new_keys(struct ssh *s)
{
    memcpy(s->lock_in.key, s->next_in, sizeof s->next_in);
    crypto_wipe(s->next_in, sizeof s->next_in);
    s->lock_in.on = true;
    if (s->strict) s->lock_in.number = 0;
    s->first = false;
    s->kex = KEX_NONE;
}

// ---- the login, RFC 4252. There are no accounts here, so any name is right. Only the key counts

static void take_service(struct ssh *s, struct reader r)
{
    if (s->state == SSH_INSIDE || !is(get_string(&r), "ssh-userauth")) return over(s, PROTOCOL_ERROR, "a service that is not here");
    s->login = true;
    begin(s, SERVICE_ACCEPT);
    put_text(s, "ssh-userauth");
    end(s);
}

static int which_key(const struct ssh *s, struct piece kind, struct piece blob)
{
    uint8_t mine[BLOB];
    for (int i = 0; i < s->count && is(kind, KEY_KIND) && blob.n == BLOB; i++) {
        make_blob(mine, s->keys[i].key);
        if (!memcmp(mine, blob.at, BLOB)) return i;
    }
    return -1;
}

// Section 7: what gets signed is the name of this connection, then the message itself up to the signature. They have to lie one behind the other:
// that is what SSH_FRONT is for
static bool signed_by(struct ssh *s, int key, struct piece message, struct piece signature)
{
    struct reader r = { signature.at, signature.n, false };
    const bool kind = is(get_string(&r), KEY_KIND);
    struct piece value = get_string(&r);
    if (!kind || value.n != 64) return false;
    uint8_t *before = s->in + SSH_FRONT + HEAD - 4 - sizeof s->session;
    set_number(before, sizeof s->session);
    memcpy(before + 4, s->session, sizeof s->session);
    return !crypto_ed25519_check(value.at, s->keys[key].key, before, 4 + sizeof s->session + message.n);
}

static void take_login(struct ssh *s, struct reader r, struct piece message)
{
    if (s->state == SSH_INSIDE) return;                        // section 5.1: ignored
    if (!s->login) return over(s, PROTOCOL_ERROR, "a login without its service");
    get_string(&r);                                            // the name. It stays out of the log: people type their password there by mistake
    if (!is(get_string(&r), "ssh-connection")) return over(s, PROTOCOL_ERROR, "a service that is not here");
    if (is(get_string(&r), "publickey")) {
        const bool with_signature = get_byte(&r);
        struct piece kind = get_string(&r), blob = get_string(&r);
        message.n = (size_t)(r.at - message.at);
        const int key = which_key(s, kind, blob);
        if (key >= 0 && !with_signature) {                     // the client only asks whether this key would be right
            s->asked = true;
            begin(s, USERAUTH_PK_OK);
            put_text(s, KEY_KIND);
            put_string(s, blob.at, blob.n);
            end(s);
            return;
        }
        if (key >= 0 && signed_by(s, key, message, get_string(&r))) {
            s->state = SSH_INSIDE;
            s->key = key;
            begin(s, USERAUTH_SUCCESS);
            end(s);
            return;
        }
    }
    if (++s->tries > TRIES) return over(s, PROTOCOL_ERROR, "too many tries");
    begin(s, USERAUTH_FAILURE);
    put_text(s, "publickey");                                  // the only way in
    put_byte(s, 0);
    end(s);
}

// ---- the session, RFC 4254: one for each connection. Each side says how many bytes it has room for, its window, and later how many more

static void take_open(struct ssh *s, struct reader r)
{
    struct piece kind = get_string(&r);
    const uint32_t theirs = get_number(&r), window = get_number(&r), most = get_number(&r);
    if (r.bad) return over(s, PROTOCOL_ERROR, "a broken message");
    const bool known = is(kind, "session");
    if (!known || s->channel != CHANNEL_NONE || !most) {
        begin(s, OPEN_FAILURE);
        put_number(s, theirs);
        put_number(s, known ? NO_ROOM : UNKNOWN_TYPE);
        put_text(s, known ? "one session for each connection" : "there are only shells and commands here");
        put_text(s, "");                                       // the language
        end(s);
        return;
    }
    s->channel = CHANNEL_OPEN;
    s->theirs = theirs, s->window_out = window, s->most = most;
    s->window_in = SSH_TYPED;
    begin(s, OPEN_CONFIRMATION);
    put_number(s, theirs);
    put_number(s, 0);                                          // our number for it
    put_number(s, SSH_TYPED);
    put_number(s, SSH_TYPED);
    end(s);
}

static void take_request(struct ssh *s, struct reader r)       // section 6
{
    struct piece kind = get_string(&r);
    const bool answer = get_byte(&r);
    bool good = false;
    if (r.bad) return over(s, PROTOCOL_ERROR, "a broken message");
    if (is(kind, "window-change") || is(kind, "signal")) {
        good = true;                                           // there is nothing here that would care
    } else if (s->wants == SSH_NOTHING) {                      // a session is good for one thing
        if (is(kind, "pty-req")) good = s->terminal = true;
        if (is(kind, "shell")) good = true, s->wants = SSH_SHELL;
        if (is(kind, "exec")) {
            struct piece line = get_string(&r);
            if (line.n && line.n < sizeof s->command) {
                memcpy(s->command, line.at, line.n);
                s->command[line.n] = 0;
                good = strlen(s->command) == line.n;
                if (good) s->wants = SSH_COMMAND;
                s->input = good && s->takes && !strncmp(s->command, s->takes, strlen(s->takes));
            }
        }
    }
    if (!answer) return;
    begin(s, good ? CHANNEL_SUCCESS : CHANNEL_FAILURE);
    put_number(s, s->theirs);
    end(s);
}

static void take_data(struct ssh *s, struct piece data, bool wanted)
{
    if (data.n > s->window_in) return over(s, PROTOCOL_ERROR, "more input than there is room for");
    s->window_in -= (uint32_t)data.n;
    if (!wanted || s->ended || (s->wants == SSH_COMMAND && !s->input)) {      // nobody will read it
        s->eaten += (uint32_t)data.n;
        return;
    }
    memcpy(s->typed + s->typed_n, data.at, data.n);
    s->typed_n += data.n;
}

static void take_for_session(struct ssh *s, uint8_t kind, struct reader r)
{
    if (get_number(&r) || r.bad || s->channel == CHANNEL_NONE) return over(s, PROTOCOL_ERROR, "a message for a session that there is not");
    if (kind == CLOSE) {                                       // the end, section 5.3
        if (s->channel == CHANNEL_OPEN) {
            begin(s, CLOSE);
            put_number(s, s->theirs);
            end(s);
        }
        return over(s, 0, NULL);
    }
    if (s->channel == CHANNEL_CLOSED) return;                  // the client did not know that yet
    if (kind == CHANNEL_REQUEST) return take_request(s, r);
    if (kind == END_OF_INPUT) s->ended = true;
    if (kind == WINDOW_ADJUST) {
        const uint32_t more = get_number(&r);
        s->window_out = more > UINT32_MAX - s->window_out ? UINT32_MAX : s->window_out + more;
    }
    if (kind == EXTENDED_DATA) get_number(&r);
    if (kind == DATA || kind == EXTENDED_DATA) take_data(s, get_string(&r), kind == DATA);
    if (r.bad) over(s, PROTOCOL_ERROR, "a broken message");
}

static void settle(struct ssh *s)                              // sends what had to wait: in a key exchange nothing else may be sent, RFC 4253 section 7.1
{
    if (s->state != SSH_INSIDE || s->kex != KEX_NONE || sizeof s->out - s->out_n < ROOM / 4) return;
    if (s->channel == CHANNEL_OPEN && s->eaten >= SSH_TYPED / 2) {
        begin(s, WINDOW_ADJUST);
        put_number(s, s->theirs);
        put_number(s, s->eaten);
        end(s);
        s->window_in += s->eaten;
        s->eaten = 0;
    }
    if (s->ask) {                                              // nobody knows this request, but everybody has to say so
        begin(s, GLOBAL_REQUEST);
        put_text(s, "keepalive@openssh.com");
        put_byte(s, 1);
        end(s);
        s->ask = false;
    }
    if (s->finish && s->channel == CHANNEL_OPEN) {
        begin(s, END_OF_INPUT);
        put_number(s, s->theirs);
        end(s);
        begin(s, CHANNEL_REQUEST);                             // section 6.10
        put_number(s, s->theirs);
        put_text(s, "exit-status");
        put_byte(s, 0);
        put_number(s, (uint32_t)s->status);
        end(s);
        begin(s, CLOSE);
        put_number(s, s->theirs);
        end(s);
        s->channel = CHANNEL_CLOSED;
    }
}

// ---- what comes in: first a line with the version of the client, RFC 4253 section 4.2, then packets

static void take_message(struct ssh *s, const uint8_t *at, size_t n)
{
    struct reader r = { at, n, false };
    const struct piece whole = { at, n };
    const uint8_t kind = get_byte(&r);
    if (kind == DISCONNECT) return ssh_gone(s);
    if (s->skip) {                                             // the wrong guess
        s->skip = false;
        return;
    }
    if (s->kex != KEX_NONE) {
        if (s->kex == KEX_LISTS && kind == KEXINIT) return take_lists(s, r, whole);
        if (s->kex == KEX_HALF && kind == KEX_INIT) return take_half(s, r);
        if (s->kex == KEX_NEWKEYS && kind == NEWKEYS) return take_new_keys(s);
        // The first time nothing else may come, not even what everybody has to ignore at other times: that is the first half of "strict".
        // The other one is that the numbers of the packets begin at 0 again with new keys
        if (s->first || kind > DEBUG) over(s, PROTOCOL_ERROR, "something else in the middle of a key exchange");
        return;
    }
    if (s->state == SSH_OUTSIDE && (kind == KEXINIT || kind >= GLOBAL_REQUEST)) return over(s, PROTOCOL_ERROR, "a wish before the login");
    switch (kind) {
    case IGNORE: case UNIMPLEMENTED: case DEBUG: case REQUEST_SUCCESS: case REQUEST_FAILURE: case OPEN_CONFIRMATION: case OPEN_FAILURE:
        return;
    case KEXINIT: return take_lists(s, r, whole);              // the client wants new keys. It may do so at any time
    case SERVICE_REQUEST: return take_service(s, r);
    case USERAUTH_REQUEST: return take_login(s, r, whole);
    case CHANNEL_OPEN_REQUEST: return take_open(s, r);
    case GLOBAL_REQUEST:                                       // for example to open a port here: refused
        get_string(&r);
        if (get_byte(&r)) begin(s, REQUEST_FAILURE), end(s);
        return;
    case WINDOW_ADJUST: case DATA: case EXTENDED_DATA: case END_OF_INPUT: case CLOSE: case CHANNEL_REQUEST: case CHANNEL_SUCCESS: case CHANNEL_FAILURE:
        return take_for_session(s, kind, r);
    default:                                                   // RFC 4253 section 11.4
        begin(s, UNIMPLEMENTED);
        put_number(s, s->lock_in.number - 1);
        end(s);
    }
}

static void take_packet(struct ssh *s, uint8_t *packet)
{
    const size_t n = 4 + s->length;
    if (s->lock_in.on) {
        uint8_t tag[TAG];
        seal(&s->lock_in, packet, n, tag);
        if (crypto_verify16(tag, packet + n)) return over(s, PROTOCOL_ERROR, "a packet that was changed on its way");
        crypt(&s->lock_in, false, packet + 4, s->length);
    }
    const size_t padding = packet[4];
    if (padding < 4 || padding + 2 > s->length) return over(s, PROTOCOL_ERROR, "a broken packet");
    s->packets++;
    count(s, &s->lock_in);
    take_message(s, packet + HEAD, s->length - 1 - padding);
}

static size_t take_version(struct ssh *s, const char *from, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (from[i] == '\n') {
            if (s->version_n && s->version[s->version_n - 1] == '\r') s->version_n--;
            s->version[s->version_n] = 0;
            s->greeted = !strncmp(s->version, "SSH-2.0-", 8);
            if (!s->greeted) over(s, PROTOCOL_ERROR, "it speaks no ssh");
            return i + 1;
        }
        if (s->version_n == sizeof s->version - 1 || !from[i]) return over(s, PROTOCOL_ERROR, "it speaks no ssh"), n;
        s->version[s->version_n++] = from[i];
    }
    return n;
}

size_t ssh_take(struct ssh *s, const void *from, size_t n)
{
    if (s->state == SSH_OVER) return n;                        // nobody reads it any more
    if (s->kex == KEX_WORK || sizeof s->out - s->out_n < ROOM) return 0;
    if (!s->greeted) return take_version(s, from, n);
    uint8_t *packet = s->in + SSH_FRONT;
    const size_t behind = s->lock_in.on ? TAG : 0, whole = s->in_n < 4 ? 4 : 4 + s->length + behind;
    if (n > whole - s->in_n) n = whole - s->in_n;
    memcpy(packet + s->in_n, from, n);
    s->in_n += n;
    if (s->in_n < whole) return n;
    if (whole == 4) {                                          // the length is there
        uint8_t length[4];
        memcpy(length, packet, 4);                             // the seal is over the encrypted one
        if (s->lock_in.on) crypt(&s->lock_in, true, length, 4);
        s->length = big_endian(length);
        const size_t counted = s->length + (s->lock_in.on ? 0 : 4);
        if (s->length < 8 || s->length > SSH_PACKET - 4 - behind || counted % 8) over(s, PROTOCOL_ERROR, "a broken packet");
        return n;
    }
    s->in_n = 0;
    take_packet(s, packet);
    settle(s);
    return n;
}

// ---- for the caller

void ssh_start(struct ssh *s, const struct ssh_host *host, const struct ssh_key *keys, int count, void (*random)(void *to, size_t n))
{
    memset(s, 0, sizeof *s);
    s->host = host, s->keys = keys, s->count = count, s->random = random;
    s->key = -1;
    put(s, VERSION_LINE "\r\n", sizeof VERSION_LINE + 1);
    send_lists(s);
    s->first = true;
    s->kex = KEX_LISTS;
}

size_t ssh_give(const struct ssh *s, const uint8_t **from) { return *from = s->out, s->out_n; }

void ssh_given(struct ssh *s, size_t n)
{
    s->out_n -= n;
    memmove(s->out, s->out + n, s->out_n);
    settle(s);
}

int ssh_typed(struct ssh *s, char *to, int max)
{
    int n = s->typed_n < (size_t)max ? (int)s->typed_n : max;
    if (s->state == SSH_OVER || (!n && s->ended)) return -1;
    memcpy(to, s->typed, (size_t)n);
    s->typed_n -= (size_t)n;
    memmove(s->typed, s->typed + n, s->typed_n);
    s->eaten += (uint32_t)n;
    settle(s);
    return n;
}

size_t ssh_print(struct ssh *s, const char *from, size_t n)
{
    if (s->state == SSH_OVER || s->finish) return n;           // nobody reads it any more
    const size_t used = s->out_n + ROOM + 64;                  // 64: the packet around it
    if (s->kex != KEX_NONE || s->channel != CHANNEL_OPEN || used >= sizeof s->out) return 0;
    if (n > sizeof s->out - used) n = sizeof s->out - used;
    if (n > s->window_out) n = s->window_out;
    if (n > s->most) n = s->most;
    if (!n) return 0;
    s->window_out -= (uint32_t)n;
    begin(s, DATA);
    put_number(s, s->theirs);
    put_string(s, from, n);
    end(s);
    return n;
}

void ssh_finish(struct ssh *s, int status)
{
    if (s->finish) return;
    s->finish = true;
    s->status = status;
    settle(s);
}

void ssh_gone(struct ssh *s)
{
    if (s->state == SSH_OVER) return;
    // A client first asks without a key which ways there are: that is one try. It offers only keys of the kind that we take
    s->why = s->key >= 0 || !s->tries ? "it has hung up" : s->asked ? "it asked for a right key, but did not sign with it" :
             s->tries == 1 ? "it has no key of the kind " KEY_KIND : "it has no key that may come in";
    s->state = SSH_OVER;
    s->out_n = 0;
}

void ssh_ask(struct ssh *s) { s->ask = true, settle(s); }
void ssh_hang_up(struct ssh *s, const char *why) { over(s, BY_APPLICATION, why); }
void ssh_wipe(struct ssh *s) { crypto_wipe(s, sizeof *s); }
void ssh_host_make(struct ssh_host *h, uint8_t seed[32]) { crypto_ed25519_key_pair(h->secret, h->open, seed); }

void ssh_sha256(uint8_t to[32], const void *from, size_t n)
{
    uint64_t h[sizeof ((struct ssh *)0)->hash / 8];
    hash_start(h);
    hash_add(h, from, n);
    hash_end(h, to);
}

// ---- random numbers. ChaCha20 makes them, out of a key that the hardware has given: 512 bits, and a hash over them. Each call first takes a new key
// for the next one, so whoever sees the memory one day cannot tell which numbers came before

static uint8_t random_key[32];

bool ssh_random_start(const uint32_t raw[16])
{
    bool different = false;
    for (int i = 1; i < 16; i++) different |= raw[i] != raw[0];
    ssh_sha256(random_key, raw, 16 * sizeof *raw);
    return different;
}

void ssh_random(void *to, size_t n)
{
    static const uint8_t nonce[8];
    uint8_t next[sizeof random_key];
    crypto_chacha20_djb(next, NULL, sizeof next, random_key, nonce, 0);
    crypto_chacha20_djb(to, NULL, n, random_key, nonce, 1);
    memcpy(random_key, next, sizeof next);
    crypto_wipe(next, sizeof next);
}

void ssh_fingerprint(char to[SSH_FINGERPRINT], const uint8_t open[32])
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t blob[BLOB], hash[33] = { 0 };                      // one more than there are: 43 digits of 6 bits need 258
    make_blob(blob, open);
    ssh_sha256(hash, blob, sizeof blob);
    memcpy(to, "SHA256:", 7);
    for (int i = 0; i < 43; i++) to[7 + i] = digits[(hash[i * 6 / 8] << 8 | hash[i * 6 / 8 + 1]) >> (10 - i * 6 % 8) & 63];
    to[50] = 0;
}
