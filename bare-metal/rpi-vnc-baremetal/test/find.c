// find.c against answers of real computers, and against packets made by hand: at least one for each rule.
//
// The real ones are test/data/*.mdns: what came back to questions from a port that is not 5353, in containers without a network.
// avahi-*: avahi 0.8 of Debian 13. apple*: Apple's own mDNSResponder (1310.140.1), built for Linux, on a computer with three
// addresses. zeroconf: python-zeroconf 0.154.1. The names, ports and addresses wanted here are the ones they were started with.
// The questions wanted byte for byte were written by dnspython 2.6. It reads the packets made by hand as they are meant, but for
// those that are broken, and for the longest name: ordinary DNS allows one byte less.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

static void expect(const char *what, const char *got, const char *wanted)
{
    bool same = !strcmp(got, wanted);
    if (same) printf("ok %s\n", what);
    else printf("FAILED %s: got %s, wanted %s\n", what, got, wanted);
    failed |= !same;
}

static void expect_number(const char *what, long got, long wanted)
{
    char a[24], b[24];
    sprintf(a, "%ld", got);
    sprintf(b, "%ld", wanted);
    expect(what, a, b);
}

// ---- what a finder knows and what it asks, as text

static const char *found(const struct finder *f)               // "NAME 192.0.2.10:5900, NAME 192.0.2.10:5901"
{
    static char all[4096];
    static struct found list[40];
    int count = find_result(f, list, 40), n = sprintf(all, "%s", count ? "" : "nothing");
    for (int i = 0; i < count; i++) {
        const uint8_t *ip = list[i].address;
        n += sprintf(all + n, "%s%s %d.%d.%d.%d:%d", i ? ", " : "", list[i].name, ip[0], ip[1], ip[2], ip[3], list[i].port);
    }
    return all;
}

static const char *read_question(const uint8_t *p, size_t n)   // "PTR _rfb|_tcp|local, A mac|local", or what is wrong with it
{
    static char all[8192];
    size_t at = 12;
    int count = 0, k = 0;
    if (n < 12 || memcmp(p, "\0\0\0\0\0", 5) || memcmp(p + 6, "\0\0\0\0\0", 6)) return "a wrong head";
    while (at < n) {
        char name[300], *to = name;
        for (int label; at < n && (label = p[at++]);) {
            if (label > 63 || at + label > n) return "a wrong name";
            if (to > name) *to++ = '|';
            memcpy(to, p + at, label);
            to += label;
            at += label;
        }
        *to = 0;
        if (at + 4 > n || p[at] || p[at + 2] || p[at + 3] != 1) return "a wrong type or class";
        const char *type = p[at + 1] == 1 ? "A" : p[at + 1] == 12 ? "PTR" : p[at + 1] == 33 ? "SRV" : "?";
        k += sprintf(all + k, "%s%s %s", count++ ? ", " : "", type, name);
        at += 4;
    }
    return count == p[5] ? all : "a wrong count";
}

static const char *question(const struct finder *f, size_t room)
{
    uint8_t *p = malloc(room);                                 // a block of its own, so that one byte too far is noticed
    size_t n = find_question(f, p, room);
    const char *all = !n ? "nothing" : n > room ? "more than there is room for" : read_question(p, n);
    free(p);
    return all;
}

static const char *hex(const struct finder *f)
{
    static char all[1201];
    static uint8_t p[600];
    size_t n = find_question(f, p, sizeof p);
    *all = 0;
    for (size_t i = 0; i < n; i++) sprintf(all + 2 * i, "%02x", p[i]);
    return all;
}

// ---- packets

static uint8_t packet[9000];
static size_t size, last;                                      // last: where the type of the last record is, 8 before its length
static const uint8_t zeros[100];

static void begin(void)                                        // an answer with nothing in it
{
    memset(packet, 0, 12);
    packet[2] = 0x84;
    size = 12;
}

static size_t put_name(uint8_t *to, const char *name)          // "Anna's Mac v1.2|_rfb|_tcp|local"; \1 stands for a byte 0
{
    size_t n = 0;
    while (*name) {
        size_t label = strcspn(name, "|");
        to[n++] = label;
        for (; label; label--, name++) to[n++] = *name == 1 ? 0 : *name;
        name += *name == '|';
    }
    to[n++] = 0;
    return n;
}

static void record(const char *name, int type, unsigned ttl, const uint8_t *data, size_t n)
{
    size += put_name(packet + size, name);
    last = size;
    const uint8_t head[] = { 0, (uint8_t)type, 0, 1, ttl >> 24, ttl >> 16, ttl >> 8, ttl, n >> 8, n };
    memcpy(packet + size, head, 10);
    memcpy(packet + size + 10, data, n);
    size += 10 + n;
    packet[7]++;
}

static void ptr(unsigned ttl, const char *service, const char *server)
{
    uint8_t data[300];
    record(service, 12, ttl, data, put_name(data, server));
}

static void srv(unsigned ttl, const char *server, const char *host, int port)
{
    uint8_t data[300] = { 0, 0, 0, 0, port >> 8, port };
    record(server, 33, ttl, data, 6 + put_name(data + 6, host));
}

static void read_address(uint8_t ip[4], const char *text)
{
    if (sscanf(text, "%hhu.%hhu.%hhu.%hhu", ip, ip + 1, ip + 2, ip + 3) != 4) abort();
}

static void a(unsigned ttl, const char *host, const char *address)
{
    uint8_t ip[4];
    read_address(ip, address);
    record(host, 1, ttl, ip, 4);
}

// ---- finders, and what they hear

static const char *seeds;                                      // a directory for fuzz-find.c: what each finder hears goes there
static FILE *seed;

static const char *wanted_server;                              // for the next finder

static struct finder *start(const char *host)
{
    static int count;
    struct finder *f = find_new(host, wanted_server);
    if (!f) abort();
    if (seeds) {
        char path[300];
        snprintf(path, sizeof path, "%s/%03d", seeds, count++);
        if (seed) fclose(seed);
        if (!(seed = fopen(path, "wb"))) abort();
        if (wanted_server) fprintf(seed, "=%s", wanted_server);
        fwrite(host ? host : "", 1, host ? strlen(host) + 1 : 1, seed);
    }
    return f;
}

static void hear(struct finder *f, const uint8_t *p, size_t n, const uint8_t from[4])
{
    uint8_t *copy = malloc(n);                                 // a block of its own here, too
    memcpy(copy, p, n);
    find_answer(f, copy, n, from);
    free(copy);
}

static void send_from(struct finder *f, const char *from)      // the packet made above
{
    uint8_t head[8] = { [4] = size >> 8, size, 255, 16 };
    read_address(head, from);
    hear(f, packet, size, head);
    if (!seed) return;
    fwrite(head, 1, sizeof head, seed);
    fwrite(packet, 1, size, seed);
}

static void load(const char *name)                             // test/data/NAME.mdns, next to this file: it is the packet now
{
    char path[500];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof path, "%.*sdata/%s.mdns", slash ? (int)(slash + 1 - __FILE__) : 0, __FILE__, name);
    FILE *file = fopen(path, "rb");
    size = file ? fread(packet, 1, sizeof packet, file) : 0;
    if (file) fclose(file);
    if (!size) expect(path, "nothing", "a recorded packet");
}

static void play(struct finder *f, const char *name, const char *from)
{
    load(name);
    send_from(f, from);
}

#define RFB "_rfb|_tcp|local"
#define MAC "Mac|_rfb|_tcp|local"

static void complete(const char *server, const char *host, int port, const char *address)      // one server, all about it
{
    begin();
    ptr(120, RFB, server);
    srv(120, server, host, port);
    a(120, host, address);
}

// ---- the tests

static void questions(void)
{
    struct finder *g = start("test-computer.local"), *f = start(NULL);
    #define HEX_PTR "045f726662045f746370056c6f63616c00000c0001"
    #define HEX_SRV "0c546573742070696374757265045f726662045f746370056c6f63616c0000210001"
    #define HEX_A "0d746573742d636f6d7075746572056c6f63616c0000010001"
    expect("the first question, byte for byte", hex(f), "000000000001000000000000" HEX_PTR);
    expect("the question for a computer, byte for byte", hex(g), "000000000001000000000000" HEX_A);
    play(f, "avahi-early", "192.0.2.10");
    expect("avahi when it has just started: a name and no more", found(f), "nothing");
    expect("so we ask for its port, byte for byte", hex(f), "000000000002000000000000" HEX_PTR HEX_SRV);
    begin();
    srv(120, "Test picture|" RFB, "test-computer|local", 5900);
    send_from(f, "192.0.2.10");
    expect("then for its address, byte for byte", hex(f), "000000000002000000000000" HEX_PTR HEX_A);
    play(f, "avahi-srv", "192.0.2.10");
    expect("avahi says the rest", found(f), "Test picture 192.0.2.10:5900");
    expect("and we ask only whether there are more", question(f, 1500), "PTR " RFB);
    find_free(f);
    find_free(g);
}

static void recorded(void)
{
    struct finder *f = start(NULL);
    #define FIVE "Anna\u2019s Mac 192.0.2.10:5903, M\u00fcllers Rechner 192.0.2.10:5901, " \
        "Studio v1.2 \\ left 192.0.2.10:5904, Test picture 192.0.2.10:5900, " \
        "\u0e2b\u0e49\u0e2d\u0e07\u0e19\u0e31\u0e48\u0e07\u0e40\u0e25\u0e48\u0e19 192.0.2.10:5902"
    play(f, "avahi-five", "192.0.2.10");
    expect("avahi: five servers in one answer", found(f), FIVE);
    play(f, "avahi-five", "192.0.2.10");
    expect("the same answer again changes nothing", found(f), FIVE);
    play(f, "apple", "192.0.2.20");
    play(f, "avahi-goodbye", "192.0.2.10");
    expect("avahi says goodbye, five times; what only Apple has stays", found(f),
           "Anna\u2019s Mac v1.2 \\ M\u00fcller 192.0.2.20:5901");
    find_free(f);

    f = start(NULL);
    play(f, "apple", "192.0.2.20");
    expect("Apple: of three addresses the one that answers", found(f),
           "Anna\u2019s Mac 192.0.2.20:5900, Anna\u2019s Mac v1.2 \\ M\u00fcller 192.0.2.20:5901");
    find_free(f);
    f = start(NULL);
    play(f, "apple", "192.0.2.77");
    expect("when somebody else says it: not 169.254.7.7, though it is the first", found(f),
           "Anna\u2019s Mac 198.51.100.20:5900, Anna\u2019s Mac v1.2 \\ M\u00fcller 198.51.100.20:5901");
    find_free(f);

    f = start(NULL);
    #define WORKSHOP "Werkstatt \u00dcbersicht 192.0.2.30:5900, \u0e42\u0e23\u0e07\u0e23\u0e16 2 192.0.2.30:5902"
    play(f, "zeroconf", "192.0.2.30");
    expect("zeroconf", found(f), WORKSHOP);
    play(f, "avahi-broken", "192.0.2.10");
    expect("avahi's own nonsense, 9 questions in the head and 7 in the packet", found(f), WORKSHOP);
    find_free(f);

    f = start("ANNAS-mac.local");
    expect("a computer: we ask for its address", question(f, 1500), "A ANNAS-mac|local");
    play(f, "apple-host", "192.0.2.20");
    expect("Apple: the address of a computer", found(f), "ANNAS-mac.local 192.0.2.20:0");
    expect("then there is nothing more to ask", question(f, 1500), "nothing");
    play(f, "avahi-five", "192.0.2.10");
    expect("servers do not matter then", found(f), "ANNAS-mac.local 192.0.2.20:0");
    find_free(f);
}

static void part(int which)
{
    const unsigned day = 65536;                                // the lower half of it is 0, but this is no goodbye
    if (which == 0) ptr(day, RFB, MAC);
    if (which == 1) srv(day, MAC, "mac|local", 5900);
    if (which == 2) a(day, "mac|local", "192.0.2.20");
}

static void order(void)
{
    int one = 0, three = 0, early = 0;
    for (int i = 0; i < 27; i++) {
        const int turn[] = { i / 9, i / 3 % 3, i % 3 };
        if (turn[0] == turn[1] || turn[1] == turn[2] || turn[0] == turn[2]) continue;
        struct finder *f = start(NULL);
        begin();
        for (int k = 0; k < 3; k++) part(turn[k]);
        send_from(f, "192.0.2.20");
        one += !strcmp(found(f), "Mac 192.0.2.20:5900");
        find_free(f);

        f = start(NULL);
        for (int k = 0; k < 3; k++) {
            early += strcmp(found(f), "nothing") != 0;
            begin();
            part(turn[k]);
            send_from(f, "192.0.2.20");
        }
        three += !strcmp(found(f), "Mac 192.0.2.20:5900");
        find_free(f);
    }
    expect_number("PTR, SRV and A in one packet, in each of the 6 orders", one, 6);
    expect_number("... in three packets", three, 6);
    expect_number("... and never a server before all three are there", early, 0);
}

static void missing(void)
{
    struct finder *f = start(NULL);
    #define PORTS "PTR " RFB ", SRV " MAC ", SRV another|" RFB
    begin();
    ptr(120, RFB, MAC);
    ptr(120, RFB, "another|" RFB);
    send_from(f, "192.0.2.20");
    expect("two servers: we ask for both ports", question(f, 1500), PORTS);
    send_from(f, "192.0.2.20");
    expect("nothing new: the same question", question(f, 1500), PORTS);
    begin();
    srv(120, MAC, "mac|local", 5900);
    srv(120, "another|" RFB, "MAC|local", 5901);
    send_from(f, "192.0.2.20");
    expect("both on one computer: we ask for its address once", question(f, 1500), "PTR " RFB ", A mac|local");
    begin();
    a(120, "Mac|Local", "192.0.2.20");
    send_from(f, "192.0.2.20");
    expect("capital letters make no difference, also in the list", found(f), "another 192.0.2.20:5901, Mac 192.0.2.20:5900");
    find_free(f);
}

static void turns(void)                                        // 16 servers of which we know no more than a very long name
{
    struct finder *f = start(NULL);
    char name[100];
    for (int i = 0; i < 16; i++) {
        begin();
        sprintf(name, "%02d%061d|" RFB, i, 0);
        ptr(120, RFB, name);
        send_from(f, "192.0.2.10");
    }
    int wrong = 0;
    size_t longest = 0;
    for (size_t room = 0; room <= 1500; room++) {
        size_t n = find_question(f, packet, room);
        int count = room < 33 ? 0 : room < 33 + 85 ? 1 : room < 33 + 2 * 85 ? 2 : 3;   // 33: head and PTR; 85: SRV
        wrong += n != (count ? 33 + (count - 1) * 85u : 0) || strncmp(question(f, room), count ? "PTR " : "nothing", 4);
        if (n > longest) longest = n;
    }
    expect_number("as many questions as fit, for any room from 0 to 1500 bytes", wrong, 0);
    expect_number("but no more than that: avahi repeats them in its answer of 512 bytes", longest, 33 + 2 * 85);

    unsigned asked = 0;
    for (int round = 0; round < 32; round++) {
        for (const char *q = question(f, 1500); (q = strstr(q, "SRV ")); q += 6) asked |= 1u << ((q[4] - '0') * 10 + q[5] - '0');
        begin();
        ptr(120, RFB, name);
        send_from(f, "192.0.2.10");
    }
    expect_number("they never say more, and still we ask each of them", asked, 0xffff);
    find_free(f);
}

static void addresses(void)
{
    struct finder *f = start(NULL);
    complete(MAC, "mac|local", 5900, "169.254.1.1");
    send_from(f, "192.0.2.99");
    expect("an address without DHCP is better than none", found(f), "Mac 169.254.1.1:5900");
    begin();
    a(120, "mac|local", "198.51.100.1");
    a(120, "mac|local", "198.51.100.2");
    send_from(f, "192.0.2.99");
    expect("others are better, and the first of these", found(f), "Mac 198.51.100.1:5900");
    begin();
    a(120, "mac|local", "198.51.100.1");
    send_from(f, "192.0.2.99");
    expect("... stays the first when it is said again", found(f), "Mac 198.51.100.1:5900");
    begin();
    a(120, "mac|local", "198.51.100.1");
    a(120, "mac|local", "192.0.2.20");
    a(120, "mac|local", "198.51.100.2");
    send_from(f, "192.0.2.20");
    expect("the one that the answer came from is the best", found(f), "Mac 192.0.2.20:5900");
    begin();
    a(120, "mac|local", "198.51.100.2");
    send_from(f, "198.51.100.2");
    expect("... and the first of these, too", found(f), "Mac 192.0.2.20:5900");
    begin();
    a(0, "mac|local", "192.0.2.20");
    send_from(f, "192.0.2.99");
    expect("goodbye to it: the next best", found(f), "Mac 198.51.100.2:5900");
    begin();
    a(0, "mac|local", "198.51.100.2");
    a(0, "mac|local", "198.51.100.1");
    a(0, "mac|local", "192.0.2.123");
    send_from(f, "192.0.2.99");
    expect("goodbye to more, also to one that we never heard of", found(f), "Mac 169.254.1.1:5900");
    begin();
    a(0, "mac|local", "169.254.1.1");
    send_from(f, "192.0.2.99");
    expect("goodbye to the last one", found(f), "nothing");
    expect("so we ask again", question(f, 1500), "PTR " RFB ", A mac|local");

    begin();
    for (int i = 1; i <= 40; i++) {
        char ip[20];
        sprintf(ip, "198.51.100.%d", i);
        a(120, "mac|local", ip);
    }
    send_from(f, "192.0.2.99");
    expect("forty addresses: the first", found(f), "Mac 198.51.100.1:5900");
    begin();
    a(120, "mac|local", "192.0.2.20");
    send_from(f, "192.0.2.20");
    expect("... and there is still room for a better one", found(f), "Mac 192.0.2.20:5900");
    find_free(f);

    f = start(NULL);
    static const uint8_t six[16] = { 0xfe, 0x80, [15] = 1 };
    begin();
    ptr(120, RFB, MAC);
    srv(120, MAC, "mac|local", 5900);
    record("mac|local", 28, 120, six, 16);
    record("mac|local", 1, 120, six, 16);
    record("mac|local", 1, 120, six, 5);
    record("mac|local", 1, 120, six, 3);
    record("mac|local", 1, 120, six, 0);
    send_from(f, "192.0.2.99");
    expect("IPv6, and addresses of a wrong length", found(f), "nothing");
    begin();
    a(120, "mac|local", "169.254.1.1");
    a(120, "mac|local", "169.255.1.1");
    send_from(f, "192.0.2.99");
    expect("only 169.254 is made up, 169.255 is not", found(f), "Mac 169.255.1.1:5900");
    begin();
    a(0, "mac|local", "169.255.1.1");
    a(120, "mac|local", "0.254.1.1");
    send_from(f, "192.0.2.99");
    expect("... and 0.254 neither", found(f), "Mac 0.254.1.1:5900");
    find_free(f);
}

static void changes(void)
{
    struct finder *f = start(NULL);
    complete(MAC, "mac|local", 5900, "192.0.2.20");
    send_from(f, "192.0.2.20");
    begin();
    srv(0, MAC, "mac|local", 5901);
    srv(0, MAC, "old|local", 5900);
    ptr(0, RFB, "Unknown|" RFB);
    srv(0, "Unknown|" RFB, "mac|local", 5900);
    a(0, "unknown|local", "192.0.2.20");
    send_from(f, "192.0.2.20");
    expect("goodbye to what we do not have", found(f), "Mac 192.0.2.20:5900");
    begin();
    srv(120, MAC, "mac|local", 5905);
    srv(0, MAC, "mac|local", 5900);
    send_from(f, "192.0.2.20");
    expect("a new port, and goodbye to the old one", found(f), "Mac 192.0.2.20:5905");
    begin();
    srv(0, MAC, "mac|local", 5905);
    send_from(f, "192.0.2.20");
    expect("goodbye to the port", found(f), "nothing");
    expect("so we ask for it", question(f, 1500), "PTR " RFB ", SRV " MAC);
    begin();
    srv(120, MAC, "new|local", 5900);
    send_from(f, "192.0.2.20");
    expect("it is on another computer now: we ask for the address of that one", question(f, 1500), "PTR " RFB ", A new|local");
    begin();
    srv(120, MAC, "mac|local", 5900);
    send_from(f, "192.0.2.20");
    expect("back again", found(f), "Mac 192.0.2.20:5900");
    begin();
    ptr(0, RFB, "MAC|_RFB|_TCP|LOCAL");
    send_from(f, "192.0.2.20");
    expect("goodbye to the server", found(f), "nothing");
    expect("then we do not ask for it", question(f, 1500), "PTR " RFB);
    begin();
    ptr(120, RFB, MAC);
    send_from(f, "192.0.2.20");
    expect("a new announcement: the old port does not count", question(f, 1500), "PTR " RFB ", SRV " MAC);
    find_free(f);
}

static void limits(void)
{
    struct finder *f = start(NULL);
    static char wanted[2000];
    char server[60], host[40], ip[20];
    int n = 0;
    for (int i = 0; i < 40; i++) {                             // other people's computers
        begin();
        sprintf(host, "printer%d|local", i);
        a(120, host, "192.0.2.200");
        sprintf(server, "Scanner %d|_scanner|_tcp|local", i);
        ptr(120, "_scanner|_tcp|local", server);
        srv(120, server, host, 80);
        send_from(f, "192.0.2.200");
    }
    expect("40 other computers do not matter", found(f), "nothing");
    expect("... and we do not ask for them", question(f, 1500), "PTR " RFB);
    for (int k = 2; k >= 0; k--) {                             // the address first and the name last
        begin();
        part(k);
        send_from(f, "192.0.2.20");
    }
    expect("after them there was no room for what came too early: we ask again", question(f, 1500), "PTR " RFB ", SRV " MAC);
    begin();
    ptr(0, RFB, MAC);
    send_from(f, "192.0.2.20");

    for (int i = 19; i >= 0; i--) {
        sprintf(server, "S%02d|" RFB, i);
        sprintf(host, "h%d|local", i);
        sprintf(ip, "192.0.2.%d", 10 + i);
        begin();
        a(120, host, ip);
        srv(120, server, host, 5900 + i);
        ptr(120, RFB, server);
        send_from(f, ip);
    }
    for (int i = 4; i < 20; i++) n += sprintf(wanted + n, "%sS%02d 192.0.2.%d:%d", i > 4 ? ", " : "", i, 10 + i, 5900 + i);
    expect("20 servers on 20 computers: the first 16 that came", found(f), wanted);
    expect("... and we do not ask for the others", question(f, 1500), "PTR " RFB);
    begin();
    ptr(0, RFB, "S04|" RFB);
    send_from(f, "192.0.2.14");
    complete("S01|" RFB, "h1|local", 5901, "192.0.2.11");
    send_from(f, "192.0.2.11");
    memcpy(wanted, "S01 192.0.2.11:5901", 19);
    expect("one leaves, so there is a place for another", found(f), wanted);

    struct found *list = malloc(3 * sizeof *list);
    expect_number("a list for three", find_result(f, list, 3), 3);
    sprintf(wanted, "%s %s %s", list[0].name, list[1].name, list[2].name);
    expect("... has the first three", wanted, "S01 S05 S06");
    expect_number("a list for none", find_result(f, NULL, 0), 0);
    free(list);
    find_free(f);
}

static void announce(struct finder *f, const char *name)       // no more than that there is a server
{
    char server[100];
    sprintf(server, "%s|" RFB, name);
    begin();
    ptr(120, RFB, server);
    send_from(f, "192.0.2.99");
}

static void the_wanted_one(void)                               // "find Anna's Mac": it gets a place, however many came before it
{
    #define ANNAS "Anna\u2019s Mac|" RFB
    #define ANNAS_IS_THERE "Anna\u2019s Mac 192.0.2.77:5900"
    char name[60], ip[20], host[40];
    wanted_server = "anna's mac";
    for (int whole = 0; whole < 2; whole++) {                  // the others: only their names, or all about them
        struct finder *f = start(NULL);
        for (int i = 0; i < 20; i++) {
            sprintf(name, whole ? "S%02d|" RFB : "S%02d", i);
            sprintf(host, "h%d|local", i);
            sprintf(ip, "192.0.2.%d", 10 + i);
            if (whole) complete(name, host, 5900, ip), send_from(f, ip);
            else announce(f, name);
        }
        struct found all[40];
        expect_number("20 others: 16 of them", find_result(f, all, 40), whole ? 16 : 0);
        begin();
        part(1);                                               // a port before its server changes nothing
        srv(120, ANNAS, "annas|local", 5900);
        a(120, "annas|local", "192.0.2.77");
        ptr(120, RFB, ANNAS);
        send_from(f, "192.0.2.77");
        expect_number("... and then the one that we want: no more than before", find_result(f, all, 40), whole ? 16 : 1);
        expect("... it is there", strstr(found(f), ANNAS_IS_THERE) ? "yes" : found(f), "yes");
        for (int i = 20; i < 40; i++) sprintf(name, "S%02d", i), announce(f, name);
        send_from(f, "192.0.2.99");
        expect("... and stays", strstr(found(f), ANNAS_IS_THERE) ? "yes" : found(f), "yes");
        find_free(f);
    }
    struct finder *f = start(NULL);
    for (int i = 0; i < 20; i++) {                             // the same name, written in other ways
        strcpy(name, "ANNA'S MAC");
        for (int k = 0; k < 5; k++) if (i >> k & 1) name[k > 3 ? 7 : k] += 'a' - 'A';
        strcat(name, "|" RFB);
        for (int k = 0; k < i; k++) announce(f, "S");
        complete(name, "h|local", 5900, "192.0.2.1");
        send_from(f, "192.0.2.1");
    }
    expect("in capitals it is the same server", found(f), "ANNA'S MAC 192.0.2.1:5900");
    find_free(f);
    f = start(NULL);                                           // two that are written alike: neither takes the place of the other
    complete("Anna's Mac|" RFB, "b|local", 5900, "192.0.2.2");
    send_from(f, "192.0.2.2");
    for (int i = 0; i < 20; i++) sprintf(name, "S%02d", i), announce(f, name);
    complete(ANNAS, "annas|local", 5900, "192.0.2.77");
    send_from(f, "192.0.2.77");
    expect("two with this name, and 20 others", found(f), "Anna's Mac 192.0.2.2:5900, " ANNAS_IS_THERE);
    find_free(f);
    wanted_server = NULL;
}

static void one_computer(void)
{
    struct finder *f = start(NULL);
    static struct found all[40];
    for (int i = 0; i < 20; i++) {
        char server[60];
        sprintf(server, "S%02d|" RFB, i);
        complete(server, "mac|local", 5900 + i, "192.0.2.20");
        send_from(f, "192.0.2.20");
    }
    expect_number("20 servers on one computer: 16", find_result(f, all, 40), 16);
    find_free(f);
}

static void named(const char *what, const char *server, const char *wanted)     // a name in a packet, and for people
{
    struct finder *f = start(NULL);
    struct found one;
    complete(server, "a|local", 1, "192.0.2.1");
    send_from(f, "192.0.2.1");
    expect(what, find_result(f, &one, 1) ? one.name : "nothing", wanted);
    find_free(f);
}

static void names(void)
{
    #define HALF "\u0e2a\u0e27\u0e31\u0e2a\u0e14\u0e35\u0e0a\u0e32"      /* 8 letters of 3 bytes each */
    #define LONG HALF "\u0e27\u0e42\u0e25\u0e01"
    named("a name of 73 bytes ends before the letter that does not fit", LONG "|" LONG "|" RFB, LONG "." HALF);
    #define NINE "9 bytes, "
    named("a name of 63 bytes fits", NINE NINE NINE NINE NINE NINE NINE "|" RFB, NINE NINE NINE NINE NINE NINE NINE);
    named("control characters", "\t\x1b[2J\x7f \xc2\x80\xc2\x9f\xc2\xa0~|" RFB, "??[2J? ??\u00a0~");
    named("a 0 is one, too", "A\1B|" RFB, "A?B");
    named("Latin-1, and half a letter at the end", "M\xfcller \xe0\xb8|" RFB, "M?ller ??");
    named("a letter does not go on in the next label", "\xe0\xb8|\x99|" RFB, "??.?");
    named("letters written longer than they are", "\xc0\xaf \xe0\x80\x8a \xf0\x8f\xbf\xbf|" RFB, "?? ??? ????");
    named("half a pair of UTF-16, and more than Unicode has", "\xed\xa0\x80 \xf4\x90\x80\x80|" RFB, "??? ????");
    #define EDGES "\xc2\xa0 \xdf\xbf \xe0\xa0\x80 \xed\x9f\xbf \xee\x80\x80 \xf0\x90\x80\x80 \xf4\x8f\xbf\xbf"
    named("the first and the last letter of each length", EDGES "|" RFB, EDGES);

    static const char *const no[] = { "", ".", ".local", "mac..local", "mac.local..",
                                      "0123456789012345678901234567890123456789012345678901234567890123.local" };
    int asked = 0;
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) {
        struct finder *f = start(no[i]);
        asked += strcmp(question(f, 1500), "nothing") != 0;
        begin();
        a(120, "", "192.0.2.1");                               // the address of the name that is nothing
        send_from(f, "192.0.2.1");
        asked += strcmp(found(f), "nothing") != 0;
        find_free(f);
    }
    expect_number("what cannot be the name of a computer: we ask nothing and find nothing", asked, 0);
    struct finder *f = start("mac.local.");
    expect("a dot at the end is all right", question(f, 1500), "A mac|local");
    find_free(f);

    char text[300] = "", wire[310];
    for (int i = 0; i < 126; i++) strcat(text, "a.");
    strcat(text, "bb");                                        // with its lengths 255 bytes and a 0: no more (RFC 6762, C)
    f = start(text);
    sprintf(wire, "A %s", text);
    for (char *dot = wire; (dot = strchr(dot, '.'));) *dot = '|';
    expect("the longest name", question(f, 1500), wire);
    begin();
    a(120, wire + 2, "192.0.2.1");
    send_from(f, "192.0.2.1");
    expect("... is found, and cut", found(f), "a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a.a 192.0.2.1:0");
    find_free(f);
    f = start(strcat(text, "b"));
    expect("a longer one", question(f, 1500), "nothing");
    begin();
    a(120, strcat(wire, "b") + 2, "192.0.2.1");
    send_from(f, "192.0.2.1");
    expect("... in an answer", found(f), "nothing");
    find_free(f);
    find_free(NULL);
}

static void address_at(size_t name)                            // an address for the name that is there in the packet
{
    const uint8_t data[] = { 0xc0 | name >> 8, name, 0, 1, 0x80, 1, 0, 0, 0, 120, 0, 4, 192, 0, 2, 20 };
    memcpy(packet + size, data, sizeof data);
    size += sizeof data;
    packet[7]++;
}

static bool chain(int pointers)                                // the way to the name leads over so many pointers
{
    struct finder *f = start("a.local");
    begin();
    record("a|local", 200, 120, zeros, 2 * (pointers - 1));    // a type that nobody knows; its data are all of them but one
    size_t at = last + 10;
    for (int i = 0; i < pointers - 1; i++, at += 2) packet[at] = 0xc0, packet[at + 1] = i ? at - 2 : 12;
    address_at(pointers > 1 ? at - 2 : 12);
    send_from(f, "192.0.2.99");
    bool there = !strcmp(found(f), "a.local 192.0.2.20:0");
    find_free(f);
    return there;
}

static void compressed(void)                                   // RFC 1035, 4.1.4: a name may go on where it stood before
{
    struct finder *f = start(NULL);
    begin();
    ptr(120, RFB, MAC);
    size_t mac = last + 10;
    memcpy(packet + mac, "\3Mac\xc0\x0c", 6);                  // the service stands at 12, and ".local" at 22
    packet[last + 9] = 6;
    const uint8_t data[] = { 0xc0, mac, 0, 33, 0x80, 1, 0, 0, 0, 120, 0, 10, 0, 0, 0, 0, 23, 12, 1, 'h', 0xc0, 22 };
    memcpy(packet + mac + 6, data, sizeof data);
    size = mac + 6 + sizeof data;
    packet[7]++;
    address_at(size - 4);
    send_from(f, "192.0.2.99");
    expect("names that go on elsewhere", found(f), "Mac 192.0.2.20:5900");
    find_free(f);

    int through = 0, forward = 0;
    for (int pointers = 1; pointers <= 40; pointers++) through += chain(pointers) ? 1 : 1000 * (pointers <= 16);
    expect_number("a name may go on 16 times, and not more", through, 16);

    f = start("a.local");
    for (int to = 12; to < 80; to++) {                         // its own beginning, itself, "local" behind it, out of the packet
        begin();
        a(120, "a", "192.0.2.20");
        memmove(packet + 16, packet + 15, size - 15);
        packet[14] = 0xc0;
        packet[15] = to;
        memcpy(packet + size + 1, "\5local", 7);
        size += 1 + 7;
        send_from(f, "192.0.2.99");
        forward += strcmp(found(f), "nothing") != 0;
    }
    expect_number("it never goes on further down", forward, 0);
    find_free(f);
}

static void broken(void)                                       // recorded answers that are cut short, or have a wrong byte
{
    static const char *const file[] = { "avahi-early", "avahi-srv", "avahi-five", "avahi-goodbye", "avahi-broken", "apple",
                                        "apple-host", "zeroconf" };
    static const uint8_t from[] = { 192, 0, 2, 10 };
    static struct found list[16], all[16];
    int wrong = 0;
    for (size_t i = 0; i < sizeof file / sizeof *file; i++) {
        load(file[i]);
        struct finder *f = find_new(NULL, NULL);
        hear(f, packet, size, from);
        int count = find_result(f, all, 16);
        find_free(f);
        for (size_t n = 0; n < size; n++) {
            f = find_new(NULL, NULL);
            hear(f, packet, n, from);
            for (int k = find_result(f, list, 16) - 1; k >= 0; k--) {
                int there = 0;
                for (int j = 0; j < count; j++) there += !strcmp(list[k].name, all[j].name) && list[k].port == all[j].port;
                wrong += there != 1;
            }
            for (int value = 0; value < 256; value++) {        // here only the sanitizers say whether it is right
                uint8_t old = packet[n];
                packet[n] = value;
                hear(f, packet, size, from);
                packet[n] = old;
            }
            find_free(f);
        }
    }
    expect_number("an answer that ends too early says nothing that is not true", wrong, 0);
}

static void counts(void)
{
    static const struct { const char *what, *head, *wanted; } said[] = {
        { "fewer answers in the packet than its head says", "\0\0\xff\xff\xff\xff\xff\xff", "Mac 192.0.2.20:5900" },
        { "answers in all three sections", "\0\0\0\1\0\1\0\1", "Mac 192.0.2.20:5900" },
        { "more answers than its head says", "\0\0\0\1\0\1\0\0", "nothing" },
        { "more questions in its head than bytes", "\xff\xff\0\3\0\0\0\0", "nothing" } };
    for (size_t i = 0; i < sizeof said / sizeof *said; i++) {
        struct finder *f = start(NULL);
        complete(MAC, "mac|local", 5900, "192.0.2.20");
        memcpy(packet + 4, said[i].head, 8);
        send_from(f, "192.0.2.20");
        expect(said[i].what, found(f), said[i].wanted);
        find_free(f);
    }

    struct finder *f = start(NULL);
    begin();
    ptr(120, RFB, MAC);
    packet[last + 9]++;
    send_from(f, "192.0.2.20");
    expect("data longer than the packet", question(f, 1500), "PTR " RFB);
    begin();
    ptr(120, RFB, MAC);
    packet[last + 9]--;
    ptr(120, RFB, "Other|" RFB);
    send_from(f, "192.0.2.20");
    expect("a name longer than its data", question(f, 1500), "PTR " RFB);
    #define SIXTYFOUR "0123456789012345678901234567890123456789012345678901234567890123"   /* 64 is no length */
    begin();
    record(RFB, 12, 120, zeros, 0);
    ptr(120, RFB, SIXTYFOUR "|" RFB);
    ptr(120, RFB, "Other|" RFB);
    record("Other|" RFB, 33, 120, zeros, 0);
    record("Other|" RFB, 33, 120, zeros, 6);
    srv(120, "Other|" RFB, "mac|local", 5900);
    packet[last + 9]--;
    size--;
    record(RFB, 12, 120, (const uint8_t *)"\xc0", 1);
    send_from(f, "192.0.2.20");
    expect("records that make no sense do not disturb the others", question(f, 1500), "PTR " RFB ", SRV Other|" RFB);
    find_free(f);

    f = start(NULL);
    begin();
    a(120, SIXTYFOUR, "192.0.2.20");
    for (int k = 0; k < 3; k++) part(k);
    send_from(f, "192.0.2.20");
    expect("behind a name that makes no sense we cannot find anything", found(f), "nothing");
    find_free(f);
}

static void others(void)
{
    struct finder *f = start(NULL);
    static const struct { const char *what; int at, value; } head[] = {
        { "a question", 2, 0x04 }, { "another kind of packet", 2, 0x8c }, { "an error", 3, 0x03 } };
    for (size_t i = 0; i < sizeof head / sizeof *head; i++) {
        complete(MAC, "mac|local", 5900, "192.0.2.20");
        packet[head[i].at] = head[i].value;
        send_from(f, "192.0.2.20");
        expect(head[i].what, found(f), "nothing");
    }
    complete(MAC, "mac|local", 5900, "192.0.2.20");
    packet[2] = 0x87;
    packet[3] = 0xf0;
    send_from(f, "192.0.2.20");
    expect("the other bits of the head do not matter (RFC 6762, 18)", found(f), "Mac 192.0.2.20:5900");
    find_free(f);

    f = start(NULL);
    complete("Mac|_http|_tcp|local", "mac|local", 80, "192.0.2.20");
    ptr(120, "_http|_tcp|local", "Mac|_http|_tcp|local");
    ptr(120, RFB, "Mac|_rfb|_tcp|example|com");
    ptr(120, RFB, RFB);
    ptr(120, RFB, "");
    ptr(120, "_services|_dns-sd|_udp|local", RFB);
    ptr(120, "_universal|_sub|" RFB, MAC);
    send_from(f, "192.0.2.20");
    expect("other services, and names that no server has", question(f, 1500), "PTR " RFB);
    begin();
    part(1);
    part(2);
    send_from(f, "192.0.2.20");
    expect("a port of a server that is not announced (RFC 6763, 8)", found(f), "nothing");
    find_free(f);

    f = start(NULL);
    complete(MAC, "mac|local", 5900, "192.0.2.20");
    packet[last + 3] = 3;
    send_from(f, "192.0.2.20");
    expect("an address of another class", found(f), "nothing");
    begin();
    srv(120, MAC, "mac|local", 0);
    a(120, "mac|local", "192.0.2.20");
    send_from(f, "192.0.2.20");
    expect("port 0: there is no server", found(f), "nothing");
    begin();
    srv(120, MAC, "", 5900);
    a(120, "", "192.0.2.20");
    send_from(f, "192.0.2.20");
    expect("on no computer: there is no server (RFC 2782)", found(f), "nothing");
    find_free(f);
}

static int same(const char *a, const char *b)                  // 3: yes, 0: no; 1 or 2: it depends on which one is first
{
    char *one = strdup(a), *two = strdup(b);
    int is = find_same_name(one, two) + 2 * find_same_name(two, one);
    free(one);
    free(two);
    return is;
}

static void same_names(void)
{
    static const struct { const char *a, *b; bool same; } pair[] = {
        { "Anna\u2019s Mac", "anna's mac", true }, { "anna's mac", "ANNA\u2019S MAC", true }, { "A-Z", "a-z", true },
        { "M\u00fcller", "m\u00fcLLER", true }, { "\u2019", "'", true }, { "", "", true },
        { "Anna's Mac", "Annas Mac", false }, { "Mac", "Mac ", false }, { "Mac\u2019", "Mac", false }, { "Mac", "", false },
        { "M\u00fcller", "M\u00dcLLER", false }, { "\u2018", "'", false }, { "\u2019", "\u2018", false },
        { "[", "{", false }, { "@", "`", false } };
    for (size_t i = 0; i < sizeof pair / sizeof *pair; i++) {
        char what[100];
        sprintf(what, "\"%s\" and \"%s\": %s", pair[i].a, pair[i].b, pair[i].same ? "the same name" : "two names");
        expect_number(what, same(pair[i].a, pair[i].b), pair[i].same ? 3 : 0);
    }
    int part = same("\xe2", "'") + same("\xe2\x80", "'") + same("\xe2\x80", "\u2019");
    expect_number("a part of the curly apostrophe is none", part, 0);
}

int main(int argc, char **argv)
{
    if (argc > 1) seeds = argv[1];
    questions();
    recorded();
    order();
    missing();
    turns();
    addresses();
    changes();
    limits();
    the_wanted_one();
    one_computer();
    names();
    compressed();
    broken();
    counts();
    others();
    same_names();
    if (seed) fclose(seed);
    return failed;
}
