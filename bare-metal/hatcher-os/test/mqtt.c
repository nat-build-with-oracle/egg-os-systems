// The packets of MQTT on this computer: ours against bytes written by hand from the standard (MQTT 3.1.1), theirs in every possible piece, wrong ones, and a fuzzer (-DFUZZ)
#include "../src/mqtt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "BAD  %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

// ---- everything that comes, as text: so two ways of cutting the same bytes can be compared

struct story { char words[20000]; size_t n; bool ended; };

static void tell(struct story *s, enum mqtt_what what, const struct mqtt_came *c)
{
    if (what == MQTT_NONSENSE) s->ended = true;
    if (s->n > sizeof s->words - 700) return;
    s->n += (size_t)sprintf(s->words + s->n, "%d:%u:%u", what, c->number, c->code);
    if (what == MQTT_MESSAGE) s->n += (size_t)sprintf(s->words + s->n, ":%s=%.300s(%zu of %zu)%s", c->topic, c->text, c->length, c->whole, c->old ? " old" : "");
    s->n += (size_t)sprintf(s->words + s->n, "\n");
}

static void feed(struct mqtt_reader *r, struct story *s, const uint8_t *bytes, size_t n)       // a copy that is no longer than it has to be: the sanitizer sees each byte too many
{
    uint8_t *copy = malloc(n ? n : 1);
    memcpy(copy, bytes, n);
    const uint8_t *from = copy;
    size_t left = n;
    struct mqtt_came c;
    for (enum mqtt_what what; !s->ended && (what = mqtt_read(r, &from, &left, &c)) != MQTT_MORE; ) {
        if (what == MQTT_MESSAGE) {
            CHECK(strlen(c.topic) && strlen(c.topic) < sizeof r->topic && c.length <= MQTT_KEEPS && c.length <= c.whole && !c.text[c.length]);
            CHECK(c.length == c.whole || r->length > MQTT_KEEPS);          // only what is too long comes cut
        }
        tell(s, what, &c);
    }
    CHECK(s->ended || !left);
    free(copy);
}

#ifdef FUZZ
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t n)
{
    static struct mqtt_reader a, b;
    static struct story one, two;
    if (n < 2) return 0;
    const size_t step = data[0] % 13 + 1;
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b), one.n = two.n = 0, one.ended = two.ended = false;
    feed(&a, &one, data + 1, n - 1);
    for (size_t at = 1; at < n && !two.ended; at += step) feed(&b, &two, data + at, n - at < step ? n - at : step);
    CHECK(one.n == two.n && !memcmp(one.words, two.words, one.n));           // it does not matter how the network has cut it
    return 0;
}
#else
static bool same(const uint8_t *b, size_t n, const char *hex)
{
    size_t at = 0;
    for (unsigned v; sscanf(hex, "%2x", &v) == 1; at++) {
        if (at >= n || b[at] != v) return false;
        for (hex += 2; *hex == ' '; hex++) { }
    }
    return at == n;
}

static const char *after(const char *hex)                      // what a reader says to these bytes
{
    static struct mqtt_reader r;
    static struct story s;
    uint8_t b[400];
    size_t n = 0;
    for (unsigned v; sscanf(hex, "%2x", &v) == 1; ) for (b[n++] = (uint8_t)v, hex += 2; *hex == ' '; hex++) { }
    memset(&r, 0, sizeof r), s.n = 0, s.ended = false, *s.words = 0;
    feed(&r, &s, b, n);
    return s.words;
}

int main(void)
{
    uint8_t b[70000];
    // Out. Written by hand from the standard
    CHECK(same(b, mqtt_hello(b, sizeof b, "pi-0a", 10, "pi/0a/online", "0"), "10 22 0004 4d515454 04 26 000a 0005 70692d3061 000c 70692f30612f6f6e6c696e65 0001 30"));
    CHECK(same(b, mqtt_hello(b, sizeof b, "x", 300, NULL, NULL), "10 0d 0004 4d515454 04 02 012c 0001 78"));
    CHECK(same(b, mqtt_publish(b, sizeof b, "a/b", "hi", 2, true, 0), "31 07 0003 612f62 6869"));            // no number with QoS 0
    CHECK(same(b, mqtt_publish(b, sizeof b, "a/b", "hi", 2, false, 0x1234), "32 09 0003 612f62 1234 6869"));
    CHECK(same(b, mqtt_publish(b, sizeof b, "a", NULL, 0, true, 0), "31 03 0001 61"));
    CHECK(same(b, mqtt_subscribe(b, sizeof b, "a/#", 7), "82 08 0007 0003 612f23 00"));
    CHECK(same(b, mqtt_confirm(b, sizeof b, 0x1234), "4002 1234") && !mqtt_confirm(b, 3, 1));
    CHECK(same(b, mqtt_ping(b, sizeof b), "c000") && same(b, mqtt_bye(b, sizeof b), "e000"));
    printf("ok   what goes out is what the standard says, byte by byte\n");

    // Lengths at each border of their own length, and a place that is one byte too small
    static uint8_t text[66000];
    memset(text, 'x', sizeof text);
    static struct mqtt_reader r;
    for (size_t i = 0; i < 8; i++) {
        static const size_t lengths[] = { 0, 1, 124, 125, 126, 16380, 16381, 65999 };
        const size_t n = mqtt_publish(b, sizeof b, "t", text, lengths[i], false, 0), whole = 3 + lengths[i];
        CHECK(n == whole + 1 + (whole > 16383 ? 3 : whole > 127 ? 2 : 1));
        CHECK(!mqtt_publish(b, n - 1, "t", text, lengths[i], false, 0) && mqtt_publish(b, n, "t", text, lengths[i], false, 0) == n);
        const uint8_t *from = b;
        size_t left = n;
        struct mqtt_came c;
        memset(&r, 0, sizeof r);
        CHECK(mqtt_read(&r, &from, &left, &c) == MQTT_MESSAGE && !left && c.whole == lengths[i] && c.length == (lengths[i] < MQTT_KEEPS - 3 ? lengths[i] : MQTT_KEEPS - 3) && !memcmp(c.text, text, c.length));
    }
    printf("ok   messages from 0 to 65999 bytes: what is too long comes cut, and says how long it was\n");

    // In: a whole conversation, cut into pieces of each size, and into two at each place
    size_t n = 0;
    memcpy(b, "\x20\x02\x00\x00\x90\x03\x00\x01\x00\x90\x03\x00\x02\x80", 14), n = 14;
    n += mqtt_publish(b + n, sizeof b - n, "pi/0a/say", "hello", 5, true, 0);
    n += mqtt_publish(b + n, sizeof b - n, "pi/0a/say", text, 9000, false, 0);
    n += mqtt_publish(b + n, sizeof b - n, "pi/0a/cmd/restart", "", 0, false, 513);
    memcpy(b + n, "\x40\x02\x12\x34\xd0\x00", 6), n += 6;
    static struct story want, got;
    memset(&r, 0, sizeof r);
    feed(&r, &want, b, n);
    CHECK(!strncmp(want.words, "1:0:0\n5:1:0\n6:2:0\n3:0:0:pi/0a/say=hello(5 of 5) old\n3:0:0:pi/0a/say=xxx", 70));
    CHECK(strstr(want.words, "(4085 of 9000)\n3:513:0:pi/0a/cmd/restart=(0 of 0)\n4:4660:0\n7:0:0\n") && !want.ended);
    for (size_t step = 1; step <= n; step = step < 40 ? step + 1 : step * 2) {
        memset(&r, 0, sizeof r), got.n = 0, got.ended = false;
        for (size_t at = 0; at < n; at += step) feed(&r, &got, b + at, n - at < step ? n - at : step);
        CHECK(got.n == want.n && !memcmp(got.words, want.words, want.n));
    }
    for (size_t at = 0; at <= n; at++) {
        memset(&r, 0, sizeof r), got.n = 0, got.ended = false;
        feed(&r, &got, b, at), feed(&r, &got, b + at, n - at);
        CHECK(got.n == want.n && !memcmp(got.words, want.words, want.n));
    }
    printf("ok   a conversation of %zu bytes is the same one however it is cut, and goes on behind a message that is too long\n", n);

    // What no broker sends
    static const char *const wrong[] = { "00", "0f00", "1000", "2001 00", "2003 000000", "2002 0200", "2102 0000", "3002 0000", "3003 000561", "3000", "3404 0001 6100", "3604 0001 6100", "3203 0001 61", "3005 0002 6100 78",
                                         "4001 00", "4003 000100", "4202 0001", "5002 0001", "6202 0001", "7002 0001", "8000", "9002 0001", "9003 000103", "9004 00010000", "a000", "b002 0001", "c000", "d001 00", "d100", "e000",
                                         "f000", "30ffffffff01" };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) if (strcmp(after(wrong[i]), "8:0:0\n") && strncmp(after(wrong[i]), "8:", 2)) printf("BAD  %s: %s", wrong[i], after(wrong[i])), exit(1);
    CHECK(!strcmp(after("2002 0005"), "2:0:5\n") && !strcmp(mqtt_refusal(5), "we are not allowed in") && *mqtt_refusal(77));
    printf("ok   %zu wrong packets are refused, and a refusal of the broker is understood\n", sizeof wrong / sizeof *wrong);

    CHECK(mqtt_fits("a/b", "a/b") && !mqtt_fits("a/b", "a") && !mqtt_fits("a", "a/b") && !mqtt_fits("a/b", "a/bc") && !mqtt_fits("a/bc", "a/b"));
    CHECK(mqtt_fits("a/+", "a/b") && !mqtt_fits("a/+", "a/b/c") && !mqtt_fits("a/+", "a") && mqtt_fits("+/b", "a/b") && !mqtt_fits("+/b", "a/c") && mqtt_fits("a/+/c", "a/b/c"));
    CHECK(mqtt_fits("a/#", "a/b/c") && mqtt_fits("a/#", "a") && mqtt_fits("#", "a/b") && !mqtt_fits("a/#", "b/a"));
    printf("ok   topics fit as at a broker\n");
}
#endif
