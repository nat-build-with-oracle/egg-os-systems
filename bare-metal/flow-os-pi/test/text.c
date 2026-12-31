// From rpi-vnc-baremetal, with %f. text() against the real snprintf of this computer: what core.h promises must come out the same, also when the room is short.
// Every result stands in a block of its own that is as large as text() was told, so the sanitizer sees one byte too far.
#include "../src/core/core.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

static void check(const char *what, const char *got, int n, const char *wanted, int wanted_n)
{
    bool same = n == wanted_n && !strcmp(got, wanted);
    if (same) printf("ok %s\n", what);
    else printf("FAILED %s: got \"%s\" (%d), wanted \"%s\" (%d)\n", what, got, n, wanted, wanted_n);
    failed |= !same;
}

// ---- random formats and values

static const int ints[] = { 0, 1, -1, 7, -10, 42, 99, 100, 255, 256, 5900, 65535, 1000000, INT_MAX, INT_MIN, INT_MIN + 1 };
static const long longs[] = { 0, 1, -1, 9, 10, -99, 4096, 4294967295, 4294967296, -4294967296, 1000000000000000000,
                              LONG_MAX, LONG_MIN, LONG_MIN + 1 };
static const char *const strings[] = { "", "a", "mac.local", "%d%s", "192.0.2.20:5901", "Anna\xe2\x80\x99s Mac",
                                       "a sentence that is a little longer than the widths and precisions that are tried here" };
#define PICK(list) list[rand() % (sizeof list / sizeof *list)]

static int random_int(void) { return rand() % 2 ? PICK(ints) : (rand() - RAND_MAX / 2) >> rand() % 31; }
static long random_long(void)
{
    unsigned long bits = (unsigned long)rand() << 33 ^ (unsigned long)rand() << 8 ^ (unsigned long)rand();
    return rand() % 2 ? PICK(longs) : (long)bits >> rand() % 63;
}

static long tried, different;

static void both(const char *fmt, ...)
{
    static char wanted[400];
    size_t size = rand() % 3 ? (size_t)rand() % 40 : sizeof wanted;
    char *got = malloc(size);
    va_list a, b;
    va_start(a, fmt);
    va_copy(b, a);
    int n = text_list(got, size, fmt, a), full = vsnprintf(wanted, size, fmt, b);
    va_end(b);
    va_end(a);
    int wanted_n = !size ? 0 : full < (int)size ? full : (int)size - 1;
    bool same = n == wanted_n && (!size || !memcmp(got, wanted, n + 1));       // memcmp: %c may put a 0 into the middle
    if (!same && ++different <= 5)
        printf("FAILED \"%s\" with room for %zu: got \"%.*s\", wanted \"%.*s\"\n", fmt, size, n, got, wanted_n, wanted);
    tried++;
    free(got);
}

#define WITH_STARS(value) do {                                                  \
        int w = rand() % 60 - 30, p = rand() % 40 - 8;                          \
        if (star_w && star_p) both(fmt, w, p, value);                           \
        else if (star_w || star_p) both(fmt, star_w ? w : p, value);            \
        else both(fmt, value);                                                  \
    } while (0)

// "%", flags, width, precision, size and conversion, each of them there or not; and something before and behind it
static void one_conversion(void)
{
    const char *const sizes[] = { "", "", "l", "ll", "z" };
    char fmt[80], c = "duxcs"[rand() % 5];
    bool number = c != 's' && c != 'c', star_w = rand() % 5 == 0, star_p = c != 'c' && rand() % 5 == 0;
    const char *size = number ? PICK(sizes) : "";
    int n = sprintf(fmt, "%s%%%s%s", rand() % 2 ? "" : "a = ", rand() % 3 ? "" : "-", number && rand() % 2 ? "0" : "");
    if (star_w) n += sprintf(fmt + n, "*");
    else if (rand() % 2) n += sprintf(fmt + n, "%d", 1 + rand() % 30);
    if (star_p) n += sprintf(fmt + n, ".*");
    else if (c != 'c' && rand() % 3 == 0) n += rand() % 8 ? sprintf(fmt + n, ".%d", rand() % 30) : sprintf(fmt + n, ".");
    sprintf(fmt + n, "%s%c%s", size, c, rand() % 2 ? "" : " 100%%.");
    if (c == 's') WITH_STARS(PICK(strings));
    else if (c == 'c') WITH_STARS(rand() % 256);
    else if (*size) WITH_STARS(random_long());
    else WITH_STARS(random_int());
}

// Three in a row: each one has to leave the next argument where it is
static void three_conversions(void)
{
    const char *const kinds[3][5] = { { "%d", "%5u", "%-4x", "%c", "%08d" }, { "%ld", "%zu", "%lx", "%020ld", "%-22ld" },
                                      { "%s", "%.3s", "%12s", "%-9.4s", "%s" } };
    char fmt[80];
    int k[3] = { rand() % 3, rand() % 3, rand() % 3 };
    sprintf(fmt, "%s, %s%%%%%s", kinds[k[0]][rand() % 5], kinds[k[1]][rand() % 5], kinds[k[2]][rand() % 5]);
#define THIRD(a, b)                                                             \
    (k[2] == 0 ? both(fmt, a, b, random_int()) :                                \
     k[2] == 1 ? both(fmt, a, b, random_long()) : both(fmt, a, b, PICK(strings)))
#define SECOND(a)                                                               \
    (k[1] == 0 ? THIRD(a, random_int()) :                                       \
     k[1] == 1 ? THIRD(a, random_long()) : THIRD(a, PICK(strings)))
    k[0] == 0 ? SECOND(random_int()) : k[0] == 1 ? SECOND(random_long()) : SECOND(PICK(strings));
}

// As the picture and the state need it: up to a million million, up to 6 digits behind the point. The real one rounds what lies exactly in
// the middle to the even digit, ours away from zero, so nothing here lies there
static void fractions(void)
{
    int wrong = 0;
    for (int i = 0; i < 1000000; i++) {
        static const double most[] = { 1, 100, 70000, 1e9 };
        char fmt[20], got[60], wanted[60];
        int places = rand() % 7;
        double tens = 1;
        for (int n = 0; n < places; n++) tens *= 10;
        double v = ((double)rand() / RAND_MAX * 2 - 1) * most[rand() % 4], steps = (v < 0 ? -v : v) * tens, part = steps - (double)(long)steps;
        if (part > 0.499 && part < 0.501) continue;
        if (rand() % 4) sprintf(fmt, "%%%d.%df|", rand() % 12 + 1, places);
        else sprintf(fmt, "%%.%df|", places);
        int n = text(got, sizeof got, fmt, v), wanted_n = snprintf(wanted, sizeof wanted, fmt, v);
        if (!strncmp(wanted, "-0", 2) && !strpbrk(wanted, "123456789")) continue;      // the real one says "-0.0"
        char *minus_zero = strstr(wanted, "-0");
        if (minus_zero && !strpbrk(wanted, "123456789")) continue;
        if ((n != wanted_n || strcmp(got, wanted)) && ++wrong <= 5) printf("FAILED \"%s\" of %.9g: got \"%s\", wanted \"%s\"\n", fmt, v, got, wanted);
    }
    if (!wrong) printf("ok a million fractions\n");
    failed |= wrong;
}

// ---- what the real one does not do, or not in the same way

static void expect(const char *what, const char *wanted, const char *fmt, ...)
{
    static char to[100];
    va_list a;
    va_start(a, fmt);
    int n = text_list(to, sizeof to, fmt, a);
    va_end(a);
    check(what, to, n, wanted, (int)strlen(wanted));
}

static void short_room(void)
{
    char one[1] = { 'x' }, two[2] = { 'x', 'x' }, none = 'x', list[12];
    int n = text(&none, 0, "%s", "abc");
    check("room for nothing: not even the 0 at the end", none == 'x' ? "untouched" : "written", n, "untouched", 0);
    n = text(one, sizeof one, "%d", 12345);
    check("room for 1", one, n, "", 0);
    n = text(two, sizeof two, "%5d", 12345);
    check("room for 2", two, n, "1", 1);
    n = 0;
    for (int i = 1; i < 9; i++) n += text(list + n, sizeof list - n, "%d, ", i * 11);
    check("one text behind the other until the room is full", list, n, "11, 22, 33,", 11);
}

static void precision_of_a_string(void)
{
    char *three = malloc(3), to[20];                           // no 0 behind it
    memcpy(three, "abc", 3);
    int n = text(to, sizeof to, "%.3s|%.*s|%.0s|%.*s", three, 2, three, three, 0, three);
    check("a precision limits what is read, too", to, n, "abc|ab||", 8);
    free(three);
}

static void fold(const char *what, const char *line, int most, const char *gap, int lines, const char *want)
{
    char *to = strdup(line);                                   // just as much memory as it needs
    int n = text_fold(to, most, gap);
    bool right = n == lines && !strcmp(to, want);
    if (!right) failed++;
    printf("%s %s%s%s\n", right ? "ok" : "FAILED", what, right ? "" : ": ", right ? "" : to);
    free(to);
}

static void folds(void)
{
    fold("a line that fits stays as it is", "ab   cd   ef", 12, "   ", 1, "ab   cd   ef");
    fold("one letter too long: the last gap becomes a new line", "ab   cd   ef", 11, "   ", 2, "ab   cd\nef");
    fold("each part in its own line", "ab   cd   ef", 5, "   ", 3, "ab\ncd\nef");
    fold("a part that is too long by itself", "abcdefgh   ij   k", 6, "   ", 2, "abcdefgh\nij   k");
    fold("no gap at all", "abcdefgh", 3, " ", 1, "abcdefgh");
    fold("a gap just at the end of the line", "abc def", 3, " ", 2, "abc\ndef");
    fold("nothing", "", 0, " ", 1, "");
    fold("a gap and nothing else", "   ", 0, "   ", 2, "\n");
    bool whole = true, narrow = true;
    for (int i = 0; i < 200000; i++) {                         // the same text comes out, and no line is longer than it has to be
        char line[60], was[60], *c = line;
        int n = rand() % 59, most = rand() % 30, lines = 1;
        for (int k = 0; k < n; k++) *c++ = " abc"[rand() % 4];
        *c = 0;
        strcpy(was, line);
        int said = text_fold(line, most, " ");
        for (c = line; (c = strchr(c, '\n')); c++) lines++;
        for (c = line; *c;) {
            size_t length = strcspn(c, "\n");
            narrow &= length <= (size_t)most || !memchr(c, ' ', length);
            c += length + !!c[length];
        }
        for (c = line; (c = strchr(c, '\n'));) *c = ' ';
        whole &= !strcmp(line, was) && said == lines;
    }
    if (!whole || !narrow) failed++;
    printf("%s 200000 random lines: %s\n", whole && narrow ? "ok" : "FAILED", !whole ? "something is lost" : !narrow ? "one is too long" : "all whole, none too long");
}

int main(void)
{
    static char blanks[100];
    memset(blanks, ' ', 99);
    expect("numbers at both ends: 64 bits", "-9223372036854775808 9223372036854775807 18446744073709551615 ffffffffffffffff",
           "%ld %ld %lu %lx", LONG_MIN, LONG_MAX, ULONG_MAX, ULONG_MAX);
    expect("numbers at both ends: 32 bits", "-2147483648 2147483647 4294967295 ffffffff",
           "%d %d %u %x", INT_MIN, INT_MAX, UINT_MAX, UINT_MAX);
    expect("the examples in core.h", "00042|us      |192.0", "%05d|%-8s|%.*s", 42, "us", 5, "192.0.2.20");
    expect("no string at all", "(null) and on", "%s and on", (char *)NULL);
    expect("nothing to convert", "100% of it", "100%% of it");
    expect("a conversion that it does not know, and all that follows", "1 %5.1e %s", "%d %5.1e %s", 1, 2.0, "x");
    expect("a % at the end", "7 100%", "%d 100%", 7);
    expect("an end in the middle of a conversion", "7 %-08.3l", "%d %-08.3l", 7);
    expect("the widest one there is, in little room", blanks, "%*d", INT_MAX, 1);
    blanks[0] = '1';
    expect("... and to the left", blanks, "%*d", INT_MIN, 1);
    memset(blanks, '0', 99);
    expect("the most digits there are", blanks, "%.*d", INT_MAX, 1);
    short_room();
    precision_of_a_string();
    folds();
    expect("nothing below zero", "0.0 0.00 1.0", "%.1f %.2f %.1f", -0.04, -0.0, 0.96);
    expect("fractions that are none", "nan inf -inf|  nan", "%.1f %.1f %.1f|%5.1f", 0.0 / 0.0, 1 / 0.0, -1 / 0.0, 0.0 / 0.0);

    srand(1);
    fractions();
    for (int i = 0; i < 1000000; i++) one_conversion();
    for (int i = 0; i < 500000; i++) three_conversions();
    if (!different) printf("ok %ld random formats and values: the same as snprintf\n", tried);
    return failed || different;
}
