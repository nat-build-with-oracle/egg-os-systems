// The request with a WAV file in it, and the way from an answer to a text: HTTP, then JSON, byte by byte. So it makes no difference in
// which pieces the answer comes, nothing of it has to be kept, and there is no place where somebody else's length could be believed.
#include "speech.h"
#include "core.h"
#include <string.h>

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "a WAV file has the samples as they lie in memory here");

// ---- the request

#define EDGE "flow-7c1f0e5a93d84b62"                           // between the fields. Sound does not have this in it
static const char fields[] = "--" EDGE "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
                             "--" EDGE "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"phrase.wav\"\r\n"
                             "Content-Type: audio/wav\r\n\r\n";
static const char tail[] = "\r\n--" EDGE "--\r\n";
enum { WAV = 44, RATE = 16000 };

static bool plain(const char *s, char first)                   // nothing that would end a line or a field
{
    for (; *s; s++)
        if (*s < first || *s > '~') return false;
    return true;
}

bool speech_ask(struct speech_request *r, const char *host, int port, const char *path, const char *model,
                const int16_t *sound, int samples)
{
    const int room = sizeof r->head - WAV;
    r->n = 0;
    if (samples < 0 || port < 1 || port > 65535 || *path != '/' || !*host) return false;
    if (!plain(host, '!') || !plain(path, '!') || !plain(model, ' ')) return false;
    r->sound = sound;
    r->sound_n = (size_t)samples * sizeof *sound;
    size_t form = sizeof fields - 1 - 2 + strlen(model) + WAV + r->sound_n + sizeof tail - 1;
    int n = text(r->head, (size_t)room,
                 "POST %s HTTP/1.1\r\nHost: %s:%d\r\nUser-Agent: rpi-flow-baremetal\r\nAccept: application/json\r\nConnection: close\r\n"
                 "Content-Type: multipart/form-data; boundary=" EDGE "\r\nContent-Length: %zu\r\n\r\n", path, host, port, form);
    n += text(r->head + n, (size_t)(room - n), fields, model);
    if (n >= room - 1) return false;                           // it did not fit
    const uint32_t size = (uint32_t)r->sound_n, all = size + WAV - 8, rate = RATE, bytes = RATE * 2;
    char *wav = r->head + n;
    memcpy(wav, "RIFF....WAVEfmt \x10\0\0\0\1\0\1\0........\2\0\x10\0data....", WAV);                      // PCM, one channel, 16 bits
    memcpy(wav + 4, &all, 4);
    memcpy(wav + 24, &rate, 4);
    memcpy(wav + 28, &bytes, 4);
    memcpy(wav + 40, &size, 4);
    r->head_n = (size_t)n + WAV;
    r->n = r->head_n + r->sound_n + sizeof tail - 1;
    return true;
}

size_t speech_bytes(const struct speech_request *r, size_t sent, const void **from)
{
    if (sent >= r->n) return 0;
    if (sent < r->head_n) return *from = r->head + sent, r->head_n - sent;
    sent -= r->head_n;
    if (sent < r->sound_n) return *from = (const char *)r->sound + sent, r->sound_n - sent;
    sent -= r->sound_n;
    return *from = tail + sent, sizeof tail - 1 - sent;
}

// ---- the text that comes out

enum { MOST = 1 << 20 };                                       // bytes: no honest answer to one phrase is longer
enum { STATUS, HEADER, SIZE, BODY, GAP };                      // part: where in HTTP. SIZE: of a chunk, GAP: the end of the line behind it
// form: what comes next in JSON. FIRST: or the end of the list
enum { START, VALUE, FIRST, KEY, FIRST_KEY, COLON, AFTER, WORD, STRING };
enum { NOTHING, NAME, MESSAGE, TEXT };                         // what a string is good for

static void give_up(struct speech_answer *a, const char *why)
{
    bool refused = a->status >= 300;
    a->state = SPEECH_WRONG;
    a->wrong = refused ? "the server refuses" : why;
    if (a->taken != MESSAGE) a->n = 0;                         // half a text is none
    if (a->size) a->text[a->n] = 0;
}

static bool mark(uint32_t c) { return c == 0xe31 || (c >= 0xe33 && c <= 0xe3a) || (c >= 0xe47 && c <= 0xe4e) || (c >= 0x300 && c < 0x370); }

static uint32_t last(const struct speech_answer *a, size_t *at)                        // the character before *at, which goes there
{
    uint32_t c = 0;
    int bits = 0;
    for (;;) {
        unsigned char b = (unsigned char)a->text[--*at];
        if (b < 0x80) return b;
        if (b >= 0xc0) return c | (uint32_t)(b & (b < 0xe0 ? 31 : b < 0xf0 ? 15 : 7)) << bits;
        c |= (uint32_t)(b & 63) << bits;
        bits += 6;
    }
}

static void put(struct speech_answer *a, uint32_t c)           // one character of the text
{
    if (a->full) return;
    // blanks of any width, new lines, and orders for a terminal
    if (c <= ' ' || (c >= 0x7f && c <= 0xa0) || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f ||
        c == 0x205f || c == 0x3000) {
        a->blank = a->n > 0;
        return;
    }
    // what nobody sees, and what turns the direction of the line around
    if (c == 0xad || c == 0x61c || c == 0x180e || (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) ||
        (c >= 0x2060 && c <= 0x206f) || c == 0xfeff || (c >= 0xfff9 && c <= 0xfffb) || (c & 0xfffe) == 0xfffe ||
        (c >= 0xfdd0 && c <= 0xfdef) || c >> 12 == 0xe0) return;
    const size_t bytes = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (a->n + a->blank + bytes >= a->size) {
        a->full = 1;
        if (mark(c) && !a->blank) {                            // it belongs to the last letter, which would be another one without it
            while (a->n && mark(last(a, &a->n))) { }
            if (a->n && a->text[a->n - 1] == ' ') a->n--;
        }
        return;
    }
    if (a->blank) a->text[a->n++] = ' ';
    a->blank = 0;
    if (bytes == 1) a->text[a->n++] = (char)c;
    else a->text[a->n++] = (char)(0xf00 >> bytes | c >> (6 * (bytes - 1)));
    for (size_t i = bytes - 1; i-- > 0;) a->text[a->n++] = (char)(0x80 | (c >> (6 * i) & 63));
}

// ---- JSON: an object with "text" in it. Of all the rest only the end has to be found, and what the server says if it refuses

static bool key(const struct speech_answer *a, const char *is) { return a->key_n == strlen(is) && !memcmp(a->key, is, a->key_n); }

static void letter(struct speech_answer *a, uint32_t c)        // of any string
{
    if (a->string == NAME) {
        if (a->key_n < sizeof a->key) a->key[a->key_n] = c < 0x80 ? (char)c : 0;
        if (a->key_n <= sizeof a->key) a->key_n++;
    } else if (a->string != NOTHING) {
        put(a, c);
    }
}

static void lone(struct speech_answer *a)                      // the first half of a pair stays without its second one
{
    if (a->high) letter(a, 0xfffd);
    a->high = 0;
}

static void escaped(struct speech_answer *a, uint32_t c)       // \uXXXX. What does not fit into 16 bits comes as a pair
{
    if (a->high && c >= 0xdc00 && c < 0xe000) {
        c += 0x10000 - 0xdc00 + ((a->high - 0xd800) << 10);
        a->high = 0;
    }
    lone(a);
    if (c >= 0xd800 && c < 0xdc00) a->high = c;
    else letter(a, c >= 0xdc00 && c < 0xe000 ? 0xfffd : c);
}

static void string(struct speech_answer *a, unsigned char c)
{
    static const char names[] = "\"\\/bfnrt", meant[] = "\"\\/\b\f\n\r\t";
    if (a->digits > 4) {                                       // after a backslash
        a->digits = 0;
        const char *at = c ? strchr(names, c) : NULL;
        if (c == 'u') a->digits = 4, a->code = 0;
        else if (at) lone(a), letter(a, (unsigned char)meant[at - names]);
        else give_up(a, "the answer is no JSON");
        return;
    }
    if (a->digits) {
        int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (v < 0) return give_up(a, "the answer is no JSON");
        a->code = a->code << 4 | (uint32_t)v;
        if (!--a->digits) escaped(a, a->code);
        return;
    }
    if (a->bytes) {                                            // in the middle of a character
        if (c >= a->low && c <= a->top) {
            a->code = a->code << 6 | (c & 63);
            a->low = 0x80, a->top = 0xbf;
            if (!--a->bytes) letter(a, a->code);
            return;
        }
        a->bytes = 0;
        letter(a, 0xfffd);                                     // it was none, and c begins something new
    }
    if (c == '\\') {
        a->digits = 5;
        return;
    }
    lone(a);
    if (c == '"') {
        a->form = a->string == NAME ? COLON : AFTER;
        if (a->string == TEXT) a->found = 1;
    } else if (c < ' ') {
        give_up(a, "the answer is no JSON");
    } else if (c < 0x80) {
        letter(a, c);
    } else if (c < 0xc2 || c > 0xf4) {
        letter(a, 0xfffd);
    } else {
        a->bytes = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        a->code = c & (0x3f >> a->bytes);
        a->low = c == 0xe0 ? 0xa0 : c == 0xf0 ? 0x90 : 0x80;
        a->top = c == 0xed ? 0x9f : c == 0xf4 ? 0x8f : 0xbf;
    }
}

static void open(struct speech_answer *a, bool list)
{
    if (a->depth == 64) return give_up(a, "the answer is no JSON");
    a->lists = a->lists << 1 | list;
    a->depth++;
    a->form = list ? FIRST : FIRST_KEY;
}

static void close(struct speech_answer *a, bool list)
{
    if ((a->lists & 1) != list) return give_up(a, "the answer is no JSON");
    a->lists >>= 1;
    a->form = AFTER;
    if (--a->depth) return;
    if (!a->found || a->status >= 300) return give_up(a, "the answer has no text");
    a->state = SPEECH_TEXT;
    if (a->size) a->text[a->n] = 0;
}

static void value(struct speech_answer *a, unsigned char c)    // its first character
{
    a->string = NOTHING;
    if (!(a->lists & 1)) {                                     // it has a name
        bool text = a->depth == 1 && key(a, "text");
        bool message = a->depth <= 3 && (key(a, "error") || key(a, "message") || key(a, "detail") || key(a, "msg"));
        if (text || (message && a->taken == NOTHING)) {
            a->string = a->taken = c != '"' ? NOTHING : text ? TEXT : MESSAGE;         // the same name twice: the last one counts
            a->n = a->full = a->blank = a->found = 0;
        }
    }
    if (c == '"') a->form = STRING;
    else if (c == '{' || c == '[') open(a, c == '[');
    else if (c == '-' || (c >= '0' && c <= '9') || c == 't' || c == 'f' || c == 'n') a->form = WORD;
    else give_up(a, "the answer is no JSON");
}

static void json(struct speech_answer *a, unsigned char c)
{
    if (a->form == STRING) return string(a, c);
    if (a->form == WORD) {                                     // a number, true, false, null: nobody wants to know
        if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '.' || c == '-' || c == '+') return;
        a->form = AFTER;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return;
    switch (a->form) {
    case START:
        if (c == '{') return open(a, false);
        break;
    case FIRST:
        if (c == ']') return close(a, true);
        return value(a, c);
    case VALUE:
        return value(a, c);
    case FIRST_KEY:
        if (c == '}') return close(a, false);
        // fall through
    case KEY:
        if (c != '"') break;
        a->form = STRING, a->string = NAME, a->key_n = 0;
        return;
    case COLON:
        if (c != ':') break;
        a->form = VALUE;
        return;
    case AFTER:
        if (c == '}' || c == ']') return close(a, c == ']');
        if (c != ',') break;
        a->form = a->lists & 1 ? VALUE : KEY;
        return;
    }
    give_up(a, "the answer is no JSON");
}

// ---- HTTP

// s behind this word, in whatever capitals, and behind the blanks. NULL: it is not there
static const char *after(const char *s, const char *word)
{
    for (; *word; s++, word++)
        if ((*s >= 'A' && *s <= 'Z' ? *s + 32 : *s) != *word) return NULL;
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

// Up to one of "ends" or the end. false: it is none, or too large
static bool number(const char *s, unsigned base, const char *ends, size_t *to)
{
    size_t v = 0;
    const char *start = s;
    for (; *s; s++) {
        const int small = *s | 32;
        unsigned d = *s >= '0' && *s <= '9' ? (unsigned)*s - '0' : small >= 'a' && small <= 'f' ? (unsigned)small - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
        if (v > MOST) return false;
    }
    *to = v;
    return s > start && (!*s || strchr(ends, *s));
}

static void line(struct speech_answer *a)                      // a whole one, without its end
{
    const bool cut = a->line_n == sizeof a->line;              // there was more of it
    if (cut) a->line_n--;
    if (a->line_n && !cut && a->line[a->line_n - 1] == '\r') a->line_n--;
    a->line[a->line_n] = 0;
    const bool empty = !a->line_n;
    a->line_n = 0;
    size_t v;
    const char *is;
    switch (a->part) {
    case STATUS:                                               // HTTP/1.1 200 OK
        if (memcmp(a->line, "HTTP/1.", 7) || a->line[7] < '0' || a->line[7] > '9' || a->line[8] != ' ' ||
            !number(a->line + 9, 10, " ", &v) || v < 100 || v > 999)
            return give_up(a, "the answer is no HTTP");
        a->status = (int)v;
        a->part = HEADER;
        a->chunked = a->sized = 0;
        return;
    case HEADER:
        if (empty) break;
        if ((is = after(a->line, "content-length:"))) {
            size_t before = a->left;
            if (cut || !number(is, 10, " \t", &a->left) || (a->sized && a->left != before))
                return give_up(a, "the answer has a wrong length");
            a->sized = 1;
        } else if ((is = after(a->line, "transfer-encoding:"))) {
            if (cut || a->chunked || !(is = after(is, "chunked")) || *is) return give_up(a, "the answer is packed");
            a->chunked = 1;
        }
        return;
    case SIZE:                                                 // of the next chunk: 1a2b;name=value
        if (!number(a->line, 16, "; \t", &a->left)) return give_up(a, "the answer has a wrong length");
        if (!a->left) return give_up(a, "the answer ends too early");
        a->part = BODY;
        return;
    case GAP:
        if (!empty) return give_up(a, "the answer has a wrong length");
        a->part = SIZE;
        return;
    }
    if (a->status < 200) {                                     // only "wait, there is more to come"
        a->part = STATUS;
        if (a->status == 101) give_up(a, "the answer is no HTTP");
        return;
    }
    if (!a->chunked && !a->sized) a->left = MOST;              // up to the end, whenever that is
    if (!a->left && !a->chunked) return give_up(a, "the answer is empty");
    a->part = a->chunked ? SIZE : BODY;
}

void speech_listen(struct speech_answer *a, char *text, size_t size)
{
    memset(a, 0, sizeof *a);
    a->text = text;
    a->size = size;
    if (size) *text = 0;
}

enum speech_state speech_read(struct speech_answer *a, const void *bytes, size_t n)
{
    for (const unsigned char *at = bytes; n && a->state == SPEECH_WAITS; at++, n--) {
        if (++a->total > MOST) {
            give_up(a, "the answer is too long");
        } else if (a->part == BODY) {
            json(a, *at);
            if (--a->left || a->state != SPEECH_WAITS) continue;
            if (a->chunked) a->part = GAP;
            else give_up(a, "the answer ends too early");
        } else if (*at == '\n') {
            line(a);
        } else if (a->line_n < sizeof a->line) {
            a->line[a->line_n++] = (char)*at;
        }
    }
    return a->state;
}

enum speech_state speech_end(struct speech_answer *a)
{
    if (a->state == SPEECH_WAITS) give_up(a, a->total ? "the answer ends too early" : "no answer");
    return a->state;
}
