#include "http.h"
#include <string.h>

size_t http_end(const char *from, size_t n)
{
    for (size_t i = 0; i + 4 <= n; i++)
        if (!memcmp(from + i, "\r\n\r\n", 4)) return i + 4;
    return 0;
}

static int64_t number(const char *s, size_t n)                 // -1: it is none
{
    int64_t v = 0;
    while (n && *s == ' ') s++, n--;
    while (n && s[n - 1] == ' ') n--;
    if (!n || n > 15) return -1;
    for (; n; s++, n--) {
        if (*s < '0' || *s > '9') return -1;
        v = v * 10 + *s - '0';
    }
    return v;
}

static uint64_t date(const char *s, size_t n)                  // "Mon, 28 Dec 2026 09:14:34 GMT": RFC 9110, 5.6.7
{
    static const char names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    while (n && *s == ' ') s++, n--;
    if (n < 29 || memcmp(s + 25, " GMT", 4)) return 0;
    const int64_t day = number(s + 5, 2), year = number(s + 12, 4), hour = number(s + 17, 2), minute = number(s + 20, 2), second = number(s + 23, 2);
    int month = 0;
    while (month < 12 && memcmp(names + 3 * month, s + 8, 3)) month++;
    if (month == 12 || day < 1 || day > 31 || year < 1970 || year > 2200 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return 0;
    // Days since 1 March of the year 0: then a leap day is the last one of a year
    const int64_t y = month < 2 ? year - 1 : year, m = (month + 10) % 12, days = y * 365 + y / 4 - y / 100 + y / 400 + (m * 306 + 5) / 10 + day - 1 - 719468;
    return (uint64_t)(((days * 24 + hour) * 60 + minute) * 60 + second);
}

static bool is(const char *s, size_t n, const char *name)      // capital letters or not
{
    if (n != strlen(name)) return false;
    for (size_t i = 0; i < n; i++) if ((s[i] | 32) != name[i]) return false;
    return true;
}

static const char *first(const char *s, const char *end, char c)               // NULL: it is not there
{
    while (s < end && *s != c) s++;
    return s < end ? s : NULL;
}

bool http_read(struct http *h, const char *head, size_t n)
{
    *h = (struct http){ .length = -1 };
    if (n < 14 || memcmp(head, "HTTP/1.", 7) || head[8] != ' ') return false;
    const int64_t status = number(head + 9, 3);
    if (status < 100) return false;
    h->status = (int)status;
    for (const char *line = head, *const end = head + n; line < end; ) {
        const char *stop = first(line, end, '\n');
        if (!stop) break;
        const size_t length = (size_t)(stop - line) - (stop > line && stop[-1] == '\r');
        const char *colon = first(line, line + length, ':');
        if (colon) {
            const size_t name = (size_t)(colon - line), rest = length - name - 1;
            if (is(line, name, "content-length")) h->length = number(colon + 1, rest);
            else if (is(line, name, "date")) h->date = date(colon + 1, rest);
        }
        line = stop + 1;
    }
    return true;
}
