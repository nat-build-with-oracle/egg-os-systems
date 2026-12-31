// Packets from anybody, any number of them, with questions and results in between. The input is the name of a computer, or
// nothing when we look for servers, or "=NAME" when we look for them and need that one; a 0; and for each packet 8 bytes (from
// whom, its length, room for a question, room for results) and the packet. Seeds: "find DIRECTORY", the program made of
// test/find.c, writes what the tests say in this form.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static bool tail(uint8_t c) { return c >= 0x80 && c <= 0xbf; }

static int letter(const uint8_t *s)                            // how many bytes it has (RFC 3629, 4); 0: none that can be shown
{
    if (*s >= ' ' && *s <= '~') return 1;
    if (*s >= 0xc2 && *s <= 0xdf) return tail(s[1]) && (*s > 0xc2 || s[1] >= 0xa0) ? 2 : 0;
    if (*s >= 0xe0 && *s <= 0xef)
        return tail(s[1]) && (*s != 0xe0 || s[1] >= 0xa0) && (*s != 0xed || s[1] <= 0x9f) && tail(s[2]) ? 3 : 0;
    if (*s >= 0xf0 && *s <= 0xf4)
        return tail(s[1]) && (*s != 0xf0 || s[1] >= 0x90) && (*s != 0xf4 || s[1] <= 0x8f) && tail(s[2]) && tail(s[3]) ? 4 : 0;
    return 0;
}

static void check_result(const struct finder *f, bool all, int max)
{
    struct found list[20], *some = malloc(max * sizeof *some);
    int count = find_result(f, list, 20), n = find_result(f, some, max);
    MUST(count <= (all ? 16 : 1) && n == (count < max ? count : max) && !memcmp(some, list, n * sizeof *some));
    for (int i = 0; i < count; i++) {
        MUST(*list[i].name && memchr(list[i].name, 0, sizeof list[i].name));
        for (const uint8_t *s = (const uint8_t *)list[i].name; *s; s += letter(s)) MUST(letter(s));
        MUST(all ? list[i].port > 0 && list[i].port < 65536 : list[i].port == 0);
        MUST(find_same_name(list[i].name, list[i].name));
        MUST(!i || strcasecmp(list[i - 1].name, list[i].name) <= 0);
    }
    free(some);
}

static size_t check_question(const struct finder *f, bool all, size_t room, uint8_t packet[272])
{
    uint8_t *p = malloc(room);
    size_t n = find_question(f, p, room), at = 12;
    int count = 0;
    MUST(n <= room && n <= 272);
    if (n) MUST(n > 12 && !memcmp(p, "\0\0\0\0\0", 5) && p[5] && !memcmp(p + 6, "\0\0\0\0\0", 6));
    for (; at < n; at += 5, count++) {
        for (; at < n && p[at]; at += 1 + p[at]) MUST(p[at] < 64);
        MUST(at + 5 <= n && !p[at + 1] && !p[at + 3] && p[at + 4] == 1);
        MUST(p[at + 2] == 1 || (all && (p[at + 2] == 33 || (p[at + 2] == 12 && !count))));       // PTR is the first, or not there
    }
    MUST(!n || (at == n && count == p[5]));
    memcpy(packet, p, n);
    free(p);
    return n;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const uint8_t *end = size ? memchr(data, 0, size) : NULL;
    if (!end) return 0;
    bool all = end == data || *data == '=';
    struct finder *f = find_new(all ? NULL : (const char *)data, end > data && all ? (const char *)data + 1 : NULL);
    MUST(f);
    size -= end + 1 - data;
    for (data = end + 1; size >= 8;) {
        size_t n = data[4] << 8 | data[5];
        if (n > size - 8) n = size - 8;
        uint8_t *packet = malloc(n), before[272], after[272];  // of exactly that size, so that one byte too far is noticed
        memcpy(packet, data + 8, n);
        find_answer(f, packet, n, data);
        free(packet);
        check_result(f, all, data[7] % 20);
        check_question(f, all, data[6], before);
        size_t asked = check_question(f, all, 1500, before);
        find_answer(f, before, asked, data);                   // our own question is no answer: nothing changes
        MUST(check_question(f, all, 1500, after) == asked && !memcmp(before, after, asked));
        data += 8 + n;
        size -= 8 + n;
    }
    find_free(f);
    return 0;
}
