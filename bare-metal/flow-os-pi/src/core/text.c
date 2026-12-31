// A small snprintf, for the screen, the log and the messages: below this program there is no C library that could do it.
// From rpi-vnc-baremetal, with %f.
// Whatever core.h does not promise comes out as it was written, so that the mistake can be seen.
#include "core.h"
#include <string.h>

_Static_assert(sizeof(long) == 8 && sizeof(long long) == 8 && sizeof(size_t) == 8, "l, ll and z all mean 64 bits");

struct job {
    const char *fmt;                                           // what is still to be done of it
    va_list a;
    char *to;
    size_t room, n;                                            // room: without the 0 at the end
    bool left, zero, wide;                                     // of one conversion: "-", "0", and "l" or "z"
    long width, precision;                                     // precision below 0: there is none
};

static void repeat(struct job *j, char c, long times)
{
    for (; times > 0 && j->n < j->room; times--) j->to[j->n++] = c;
}

static void put(struct job *j, const char *s, long n)
{
    for (; n > 0 && j->n < j->room; n--) j->to[j->n++] = *s++;
}

static void put_text(struct job *j, const char *s, long n)
{
    if (!j->left) repeat(j, ' ', j->width - n);
    put(j, s, n);
    if (j->left) repeat(j, ' ', j->width - n);
}

static void put_number(struct job *j, uint64_t v, unsigned base, bool negative)
{
    char digits[20];                                           // as many as 2^64 - 1 has
    long n = 0;
    for (; v; v /= base) digits[sizeof digits - ++n] = "0123456789abcdef"[v % base];
    long zeros = (j->precision < 0 ? 1 : j->precision) - n;    // the number 0 has no digit yet
    if (zeros < 0) zeros = 0;
    long blanks = j->width - negative - zeros - n;
    if (blanks > 0 && j->zero && !j->left && j->precision < 0) zeros += blanks, blanks = 0;
    if (!j->left) repeat(j, ' ', blanks);
    repeat(j, '-', negative);
    repeat(j, '0', zeros);
    put(j, digits + sizeof digits - n, n);
    if (j->left) repeat(j, ' ', blanks);
}

static void put_decimal(struct job *j, double v)
{
    static const uint32_t tens[] = { 1, 10, 100, 1000, 10000, 100000, 1000000 };
    int places = j->precision < 0 || j->precision > 6 ? 6 : (int)j->precision;
    double much = v < 0 ? -v : v;
    char digits[40];
    if (!(much < 1e12)) {
        put_text(j, v != v ? "nan" : v < 0 ? "-inf" : "inf", v < 0 ? 4 : 3);           // nobody here needs more
        return;
    }
    uint64_t all = (uint64_t)(much * tens[places] + 0.5);
    int n = text(digits, sizeof digits, "%s%lu", v < 0 && all ? "-" : "", all / tens[places]);
    if (places) n += text(digits + n, sizeof digits - (size_t)n, ".%0*lu", places, all % tens[places]);
    put_text(j, digits, n);
}

static long count(struct job *j)                               // digits, or * for the next argument
{
    long n = 0;
    if (*j->fmt == '*') return j->fmt++, va_arg(j->a, int);
    for (; *j->fmt >= '0' && *j->fmt <= '9'; j->fmt++) n = n * 10 + *j->fmt - '0';
    return n;
}

static bool convert(struct job *j)                             // fmt stands behind the %. false: this is none of ours
{
    j->left = j->zero = j->wide = false;
    for (; *j->fmt == '-' || *j->fmt == '0'; j->fmt++) {
        if (*j->fmt == '-') j->left = true;
        else j->zero = true;
    }
    j->width = count(j);
    if (j->width < 0) j->left = true, j->width = -j->width;    // that is how "*" says it
    j->precision = -1;
    if (*j->fmt == '.') j->fmt++, j->precision = count(j);
    for (; *j->fmt == 'l' || *j->fmt == 'z'; j->fmt++) j->wide = true;

    char c = *j->fmt++;
    if (c == '%') {
        repeat(j, '%', 1);
    } else if (c == 'c') {
        c = va_arg(j->a, int);
        put_text(j, &c, 1);
    } else if (c == 's') {
        const char *s = va_arg(j->a, const char *);
        long n = 0;
        if (!s) s = "(null)";
        while ((j->precision < 0 || n < j->precision) && s[n]) n++;     // in this order: there may be no 0 behind them
        put_text(j, s, n);
    } else if (c == 'd') {
        int64_t v = j->wide ? va_arg(j->a, long) : va_arg(j->a, int);
        put_number(j, v < 0 ? -(uint64_t)v : (uint64_t)v, 10, v < 0);
    } else if (c == 'u' || c == 'x') {
        put_number(j, j->wide ? va_arg(j->a, unsigned long) : va_arg(j->a, unsigned), c == 'u' ? 10 : 16, false);
    } else if (c == 'f') {
        put_decimal(j, va_arg(j->a, double));
    } else {
        return false;
    }
    return true;
}

int text_list(char *to, size_t size, const char *fmt, va_list a)
{
    if (!size) return 0;
    struct job j = { .fmt = fmt, .to = to, .room = size - 1 };
    va_copy(j.a, a);
    while (*j.fmt) {
        const char *start = j.fmt++;
        if (*start != '%') {
            put(&j, start, 1);
        } else if (!convert(&j)) {                             // and which argument is the next one, nobody can tell now
            put(&j, start, strlen(start));
            break;
        }
    }
    va_end(j.a);
    to[j.n] = 0;
    return (int)j.n;
}

int text(char *to, size_t size, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int n = text_list(to, size, fmt, a);
    va_end(a);
    return n;
}

int text_fold(char *line, int most, const char *gap)
{
    int lines = 1;
    for (const size_t g = strlen(gap); (int)strlen(line) > most; lines++) {
        char *here = NULL;                                     // the last gap that is early enough; if there is none, the first
        for (char *c = line; (c = strstr(c, gap)) && (!here || c - line <= most); c += g) here = c;
        if (!here) break;
        *here = '\n';
        memmove(here + 1, here + g, strlen(here + g) + 1);
        line = here + 1;
    }
    return lines;
}
