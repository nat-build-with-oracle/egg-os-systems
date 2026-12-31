#include "json.h"
#include <string.h>

static const char *blank(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *past_string(const char *p, const char *end) // p at the first quote
{
    for (p++; p < end; p++) {
        if (*p == '\\') p++;
        else if (*p == '"') return p + 1;
    }
    return NULL;
}

static const char *past(const char *p, const char *end)        // a value that begins at p
{
    if (p >= end) return NULL;
    if (*p == '"') return past_string(p, end);
    if (*p != '{' && *p != '[') {
        const char *from = p;
        while (p < end && !strchr(",]} \t\r\n", *p)) p++;
        return p > from ? p : NULL;
    }
    for (int depth = 0; p < end;) {
        if (*p == '"') {
            if (!(p = past_string(p, end))) return NULL;
            continue;
        }
        if (*p == '{' || *p == '[') depth++;
        if ((*p == '}' || *p == ']') && !--depth) return p + 1;
        p++;
    }
    return NULL;
}

struct json json_whole(const char *text, size_t n)
{
    const char *end = text + n, *at = blank(text, end), *stop = past(at, end);
    return stop ? (struct json){ at, stop } : (struct json){ 0 };
}

static struct json search(struct json in, char kind, const char *name, int number)
{
    const struct json none = { 0 };
    if (!in.at || *in.at != kind) return none;
    const char *p = blank(in.at + 1, in.end);
    for (int i = 0; p < in.end && *p != '}' && *p != ']'; i++) {
        bool found = i == number;
        if (kind == '{') {
            const char *stop = *p == '"' ? past_string(p, in.end) : NULL;
            if (!stop) return none;
            found = json_is((struct json){ p, stop }, name);
            p = blank(stop, in.end);
            if (p >= in.end || *p != ':') return none;
            p = blank(p + 1, in.end);
        }
        const char *stop = past(p, in.end);
        if (!stop) return none;
        if (found) return (struct json){ p, stop };
        p = blank(stop, in.end);
        if (p < in.end && *p == ',') p = blank(p + 1, in.end);
    }
    return none;
}

struct json json_member(struct json object, const char *name) { return search(object, '{', name, -1); }
struct json json_item(struct json array, int i) { return search(array, '[', NULL, i); }

static unsigned hex(const char *p, const char *end)            // four digits
{
    unsigned v = 0;
    if (end - p < 4) return 0xfffd;
    for (int i = 0; i < 4; i++) {
        const char c = p[i], low = (char)(c | 32);
        if (c >= '0' && c <= '9') v = v << 4 | (unsigned)(c - '0');
        else if (low >= 'a' && low <= 'f') v = v << 4 | (unsigned)(low - 'a' + 10);
        else return 0xfffd;
    }
    return v;
}

size_t json_text(struct json s, char *to, size_t size)
{
    size_t n = 0;
    if (size) *to = 0;
    if (!s.at || !size || *s.at != '"') return 0;
    for (const char *p = s.at + 1, *end = s.end - 1; p < end;) {
        unsigned c = (unsigned char)*p++;
        char out[4];
        size_t m = 1;
        out[0] = (char)c;
        if (c == '\\' && p < end) {
            const char e = *p++;
            c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : (unsigned char)e;
            if (e == 'u') {
                c = hex(p, end), p += end - p < 4 ? end - p : 4;
                if (c >= 0xd800 && c < 0xdc00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    const unsigned low = hex(p + 2, end);
                    if (low >= 0xdc00 && low < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00), p += 6;
                }
                if ((c >= 0xd800 && c < 0xe000) || !c) c = 0xfffd;
            }
            if (c < 0x80) out[0] = (char)c;
            else if (c < 0x800) out[0] = (char)(0xc0 | c >> 6), out[1] = (char)(0x80 | (c & 63)), m = 2;
            else if (c < 0x10000) out[0] = (char)(0xe0 | c >> 12), out[1] = (char)(0x80 | (c >> 6 & 63)), out[2] = (char)(0x80 | (c & 63)), m = 3;
            else out[0] = (char)(0xf0 | c >> 18), out[1] = (char)(0x80 | (c >> 12 & 63)), out[2] = (char)(0x80 | (c >> 6 & 63)), out[3] = (char)(0x80 | (c & 63)), m = 4;
        }
        if (n + m >= size) break;
        memcpy(to + n, out, m);
        n += m;
    }
    to[n] = 0;
    return n;
}

bool json_is(struct json s, const char *text)
{
    char is[128];
    const size_t n = strlen(text);
    return n && n < sizeof is - 1 && json_text(s, is, sizeof is) == n && !memcmp(is, text, n);
}
