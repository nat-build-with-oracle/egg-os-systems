// The client's side of VNC: RFC 6143, and what servers do today (rfbproto.rst of the rfbproto project). Logs in, and puts the
// pictures that the server sends into px. Nothing the server says is believed before it was checked.
#include "core.h"
#include <stdlib.h>
#include <string.h>

#define STRANGE "It does not speak VNC with us: "
#define LARGEST 16384                                          // pixels of a screen in one direction
#define ROWS 64                                                // the host hears of so many at a time

enum { NONE = 1, PASSWORD = 2, APPLE = 30 };                   // the logins we know
enum { RAW = 0, COPY = 1, ZRLE = 16, NEW_SIZE = -223 };        // what a rectangle can be, of what we ask for

// Numbers are big-endian, only pixels are little-endian like this processor
static int get16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p) << 16 | (uint32_t)get16(p + 2); }
static void put16(uint8_t *p, unsigned v) { p[0] = v >> 8; p[1] = v; }

static bool get(struct rfb *r, void *to, size_t n) { return !n || r->host->read(r->host->ctx, to, n); }
static bool put(struct rfb *r, const void *from, size_t n) { return r->host->write(r->host->ctx, from, n); }

static __attribute__((format(printf, 2, 3))) bool fail(struct rfb *r, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    text_list(r->error, sizeof r->error, fmt, a);
    va_end(a);
    return false;
}

static bool skip(struct rfb *r, uint32_t n)
{
    uint8_t unused[512];
    for (uint32_t k; n; n -= k) {
        k = n < sizeof unused ? n : sizeof unused;
        if (!get(r, unused, k)) return false;
    }
    return true;
}

// ---- text from the server

static size_t character(const uint8_t *s, size_t n)            // the length of the UTF-8 character at s; 0: nothing to show
{
    static const uint32_t first[] = { 0, ' ', 0xa0, 0x800, 0x10000 };                   // the first one that needs so many bytes
    size_t length = *s < 0x80 ? 1 : *s < 0xc0 ? 0 : *s < 0xe0 ? 2 : *s < 0xf0 ? 3 : *s < 0xf8 ? 4 : 0;
    if (!length || n < length) return 0;
    uint32_t c = length == 1 ? *s : *s & (0x7f >> length);
    for (size_t i = 1; i < length; i++) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        c = c << 6 | (s[i] & 0x3f);
    }
    return c < first[length] || c == 0x7f || (c >= 0xd800 && c < 0xe000) || c > 0x10ffff ? 0 : length;
}

static void printable(char *to, size_t size, const uint8_t *from, size_t n)             // as much of it as fits
{
    size_t k = 0;
    while (n) {
        size_t length = character(from, n), used = length ? length : 1;
        if (k + used >= size) break;
        if (length) memcpy(to + k, from, length);
        else to[k] = *from < ' ' ? ' ' : '?';
        k += used;
        from += used;
        n -= used;
    }
    to[k] = 0;
}

static bool get_text(struct rfb *r, char *to, size_t size)     // size up to 128
{
    uint8_t head[4], start[160];                               // longer than "to": a character that its end cuts is not shown
    if (!get(r, head, 4)) return false;
    uint32_t n = get32(head), k = n < sizeof start ? n : sizeof start;
    if (!get(r, start, k)) return false;
    printable(to, size, start, k);
    return skip(r, n - k);
}

// ---- login

static bool refuse(struct rfb *r, const char *why)             // without the right password there is no use in trying again
{
    r->refused = true;
    return fail(r, "%s", why);
}

static bool explain(struct rfb *r)                             // the server says why it does not want us
{
    char why[128];
    return get_text(r, why, sizeof why) && fail(r, STRANGE "%s", *why ? why : "it does not say why");
}

static bool offers(const uint8_t *offer, int count, int login)
{
    for (int i = 0; i < count; i++)
        if (offer[i] == login) return true;
    return false;
}

static bool encrypts(int login)                                // TLS, VeNCrypt, SASL, two tunnels, and all of RealVNC's own
{
    return (login > 2 && login < 16) || (login > 17 && login < 21) || login == 23 || login == 24 || login > 127;
}

static int choose(struct rfb *r, const uint8_t *offer, int count, bool user, bool password)            // 0: none, see error
{
    if (offers(offer, count, APPLE) && user && password) return APPLE;
    if (offers(offer, count, PASSWORD) && password) return PASSWORD;
    if (offers(offer, count, NONE)) return NONE;
    if (offers(offer, count, PASSWORD) || (offers(offer, count, APPLE) && user))
        return refuse(r, "The server wants a password; put it into vnc.txt");
    if (offers(offer, count, APPLE)) return refuse(r, "The server wants a user name and a password; put both into vnc.txt");
    for (int i = 0; i < count; i++)
        if (encrypts(offer[i])) return fail(r, "The server insists on encryption, which this version cannot do");
    return fail(r, STRANGE "it wants a login of a kind that we do not know (%d)", offer[0]);
}

static bool send_password(struct rfb *r, const char *password)
{
    uint8_t challenge[16], response[16];
    if (!get(r, challenge, 16)) return false;
    vnc_response(password, challenge, response);
    return put(r, response, 16);
}

static bool send_account(struct rfb *r, const char *user, const char *password)
{
    uint8_t head[4];                                           // the generator, and the length of the other numbers
    if (!get(r, head, 4)) return false;
    size_t size = get16(head + 2);
    if (size < 64 || size > 256) return fail(r, STRANGE "its key has %zu bytes", size);            // a Mac: 128
    uint8_t *login = malloc(128 + 4 * size);
    if (!login) return fail(r, "There is not enough memory to log in");
    uint8_t *public_key = login + 128, *prime = public_key + size, *server_key = prime + size, *secret = server_key + size;
    bool ok = get(r, prime, 2 * size);
    if (ok) {
        r->host->random(r->host->ctx, secret, size);
        ok = apple_response(user, password, head, prime, server_key, size, secret, login, public_key)
           ? put(r, login, 128 + size) : fail(r, STRANGE "its key makes no sense");
    }
    free(login);
    return ok;
}

static bool log_in(struct rfb *r, const char *user, const char *password)
{
    char version[13] = "", ours[] = "RFB 003.003\n";
    if (!get(r, version, 12)) return false;
    for (int i = 0; i < 12; i++) {
        char like = "RFB 000.000\n"[i];
        if (like == '0' ? version[i] >= '0' && version[i] <= '9' : version[i] == like) continue;
        char seen[40];
        printable(seen, sizeof seen, (const uint8_t *)version, 12);
        return fail(r, STRANGE "it begins with \"%s\"", seen);
    }
    int order = strcmp(version, "RFB 003.007\n"), minor = order < 0 ? 3 : order > 0 ? 8 : 7;           // a Mac: 003.889
    ours[10] = '0' + minor;
    if (!put(r, ours, 12)) return false;

    uint8_t word[4], offer[255], count = 1;
    if (minor == 3) {                                          // the server alone decides
        if (!get(r, word, 4)) return false;
        count = get32(word) != 0;
        offer[0] = get32(word) < 256 ? word[3] : 0;
    } else if (!get(r, &count, 1) || !get(r, offer, count)) {
        return false;
    }
    if (!count) return explain(r);
    uint8_t login = choose(r, offer, count, *user, *password);
    if (!login || (minor > 3 && !put(r, &login, 1))) return false;

    if (login == PASSWORD && !send_password(r, password)) return false;
    if (login == APPLE && !send_account(r, user, password)) return false;
    if (login == NONE && minor < 8) return true;               // only then nobody says that all is well
    if (get(r, word, 4)) {
        if (!get32(word)) return true;
        if (login == NONE) return explain(r);
        r->answered = true;
    } else if (login == NONE) {
        return false;
    }
    char all[sizeof r->error] = "The server does not accept the password in vnc.txt", why[90];
    if (r->answered && minor == 8 && get_text(r, why, sizeof why) && *why)             // it may be for another reason
        text(all + strlen(all), sizeof all - strlen(all), ". It says: %s", why);
    return refuse(r, all);                                     // some just hang up instead of saying so
}

// ---- pictures

static bool new_size(struct rfb *r, int w, int h)
{
    if (!w || !h) return fail(r, "Its screen has no size (%dx%d)", w, h);
    r->px = w > LARGEST || h > LARGEST ? NULL : r->host->size(r->host->ctx, w, h);
    if (!r->px) return fail(r, "Its screen is too large (%dx%d)", w, h);
    r->w = w;
    r->h = h;
    return true;
}

static void drawn(struct rfb *r, struct rect a)
{
    for (int y = 0; a.w && y < a.h; y += ROWS)
        r->host->drawn(r->host->ctx, (struct rect){ a.x, a.y + y, a.w, a.h - y < ROWS ? a.h - y : ROWS });
}

static bool draw_raw(struct rfb *r, struct rect a)
{
    for (int y = 0; y < a.h; y++) {
        uint32_t *row = r->px + (size_t)(a.y + y) * r->w + a.x;
        if (!get(r, row, (size_t)a.w * sizeof *row)) return false;
        for (int x = 0; x < a.w; x++) row[x] &= 0xffffff;      // the fourth byte of a pixel may be anything
        int rows = y % ROWS + 1;
        if (rows == ROWS || y == a.h - 1) drawn(r, (struct rect){ a.x, a.y + y + 1 - rows, a.w, rows });
    }
    return true;
}

static bool draw_copy(struct rfb *r, struct rect a)
{
    uint8_t from[4];
    if (!get(r, from, 4)) return false;
    int x = get16(from), y = get16(from + 2);
    if (x + a.w > r->w || y + a.h > r->h) return fail(r, "It copies from outside of its screen (%dx%d)", r->w, r->h);
    for (int i = 0; i < a.h; i++) {
        size_t row = a.y > y ? a.h - 1 - i : i;                // downwards the last row goes first: the two places may overlap
        memmove(r->px + (a.y + row) * r->w + a.x, r->px + (y + row) * r->w + x, (size_t)a.w * sizeof *r->px);
    }
    drawn(r, a);
    return true;
}

static bool draw_zrle(struct rfb *r, struct rect a)
{
    const char *why = NULL;
    return zrle_draw(r->zrle, r->host, r->px, r->w, a, &why) || (why && fail(r, "%s", why));
}

static bool draw(struct rfb *r, struct rect a, int kind)
{
    if (a.x + a.w > r->w || a.y + a.h > r->h)
        return fail(r, "It draws outside of its screen (%dx%d at %d,%d of %dx%d)", a.w, a.h, a.x, a.y, r->w, r->h);
    if (kind == RAW) return draw_raw(r, a);
    if (kind == COPY) return draw_copy(r, a);
    if (kind == ZRLE) return draw_zrle(r, a);
    return fail(r, "It sends a kind of picture that we did not ask for (%d)", kind);
}

static bool update(struct rfb *r)
{
    uint8_t head[12];
    if (!get(r, head, 3)) return false;
    bool only_changes = true;
    for (int left = get16(head + 1); left; left--) {
        if (!get(r, head, 12)) return false;
        struct rect a = { get16(head), get16(head + 2), get16(head + 4), get16(head + 6) };
        int kind = (int32_t)get32(head + 8);
        if (kind != NEW_SIZE) {
            if (!draw(r, a, kind)) return false;
        } else if (a.w != r->w || a.h != r->h) {               // some repeat their size each time, and would be asked for ever
            if (!new_size(r, a.w, a.h)) return false;
            only_changes = false;
        }
    }
    if (!rfb_ask(r, only_changes, (struct rect){ 0, 0, r->w, r->h })) return false;
    r->host->updated(r->host->ctx);
    return true;
}

static bool message(struct rfb *r)
{
    uint8_t kind, head[7];
    if (!get(r, &kind, 1)) return false;
    if (kind == 0) return update(r);
    if (kind == 1) return get(r, head, 5) && skip(r, 6 * get16(head + 3));              // colours for pixels of 8 bits
    if (kind == 2) return true;                                // the bell
    if (kind == 3) return get(r, head, 7) && skip(r, get32(head + 3));                  // its clipboard
    return fail(r, "It sends a kind of message that we do not know (%d)", kind);
}

// ---- for the host

static bool begin(struct rfb *r)
{
    static const uint8_t shared[] = { 1 };                     // whoever else looks at this screen may go on
    static const uint8_t format[] = { 0, 0, 0, 0, 32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0 };         // 0x00RRGGBB
    static const uint8_t encodings[] = { 2, 0, 0, 5, 0, 0, 0, ZRLE, 0, 0, 0, COPY, 0, 0, 0, RAW,
                                         255, 255, 255, 256 + NEW_SIZE, 255, 255, 255, 1 };        // -255: compression level 1
    uint8_t head[20];                                          // the size of its screen, and the pixels it likes best
    if (!put(r, shared, sizeof shared) || !get(r, head, sizeof head) || !get_text(r, r->name, sizeof r->name)) return false;
    if (!new_size(r, get16(head), get16(head + 2))) return false;
    r->zrle = zrle_new();
    if (!r->zrle) return fail(r, "There is not enough memory for its pictures");
    r->ready = put(r, format, sizeof format) && put(r, encodings, sizeof encodings);
    return rfb_ask(r, false, (struct rect){ 0, 0, r->w, r->h });
}

bool rfb_start(struct rfb *r, const struct rfb_host *host, const char *user, const char *password)
{
    *r = (struct rfb){ .host = host };
    if (log_in(r, user, password) && begin(r)) return true;
    rfb_end(r);
    return false;
}

bool rfb_message(struct rfb *r)
{
    if (!r->ready || message(r)) return r->ready;
    return r->ready = false;
}

void rfb_end(struct rfb *r)
{
    zrle_free(r->zrle);
    r->zrle = NULL;
    r->ready = false;
}

static int within(int v, int most) { return v < 0 ? 0 : v > most ? most : v; }

bool rfb_ask(struct rfb *r, bool only_changes, struct rect area)
{
    uint8_t m[10] = { 3, only_changes };
    int x = within(area.x, r->w), y = within(area.y, r->h);
    put16(m + 2, x);
    put16(m + 4, y);
    put16(m + 6, within(area.w, r->w - x));
    put16(m + 8, within(area.h, r->h - y));
    return r->ready && put(r, m, sizeof m);                    // during the login it would be taken for a part of that
}

bool rfb_key(struct rfb *r, uint32_t keysym, bool down)
{
    uint8_t m[8] = { 4, down };
    if (keysym == 0xfe20) keysym = 0xff09;                     // Shift+Tab goes out as Tab, the server knows about Shift (RFC 6143, 7.5.4)
    if (keysym == 0xffe7 || keysym == 0xffe8) keysym += 2;     // Alt after Shift is Meta in X11, but another key to a Mac: always Alt
    put16(m + 4, keysym >> 16);
    put16(m + 6, keysym);
    return r->ready && put(r, m, sizeof m);
}

bool rfb_pointer(struct rfb *r, int x, int y, int buttons)
{
    uint8_t m[6] = { 5, buttons };
    put16(m + 2, within(x, r->w - 1));
    put16(m + 4, within(y, r->h - 1));
    return r->ready && put(r, m, sizeof m);
}
