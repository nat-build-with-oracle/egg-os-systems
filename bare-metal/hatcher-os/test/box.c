// What is left in the memory, on this computer: whole, cut off in the middle, damaged, and from another run. And every way to put chip and note together
#include "../src/box.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "BAD  %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static const char *cleaned(const char *s) { static char b[300]; strcpy(b, s); box_clean(b); return b; }
static const char *because(enum left what, bool chip_says, uint32_t rsts)
{
    static char b[300];
    struct note n;
    note_write(&n, 1, what, 754, "hatcher-os", "v1", what == LEFT_ORDER ? "restart" : what == LEFT_BUTTON ? "held for 3 s" : what == LEFT_CRASH ? "assertion failed" : what == LEFT_STUCK ? "the broker's task" : "");
    CHECK(what == LEFT_NOTHING || note_good(&n));
    why(b, sizeof b, what == LEFT_NOTHING ? NULL : &n, chip_says, rsts);
    return b;
}
#define IS(want, ...) do { const char *got = because(__VA_ARGS__); if (strcmp(got, want)) { fprintf(stderr, "BAD  line %d: \"%s\", not \"%s\"\n", __LINE__, got, want); exit(1); } } while (0)

int main(void)
{
    static struct box b;
    srand(1);

    // Nothing, and anything
    CHECK(!note_good(&b.note) && !line_good(b.lines, 0) && !line_after(&b, 0, -1));
    for (int i = 0; i < 20000; i++) {
        for (size_t k = 0; k < sizeof b; k += 4) *(uint32_t *)((char *)&b + k) = (uint32_t)rand() * 2654435761u;
        CHECK(!note_good(&b.note) && !line_after(&b, (uint32_t)rand(), -1) && !line_after(&b, b.lines[i % BOX_LINES].run, -1));
    }
    printf("ok   a memory of zeros, and 20000 memories of anything: there is no note and no line in them\n");

    // One wrong bit anywhere, and a line of which only the first bytes got into the memory
    struct note n, m;
    note_write(&n, 7, LEFT_CRASH, 12, "hatcher-os", "v26.12.28-alpha.1", "Synchronous exception (PC 0x80000)");
    CHECK(note_good(&n));
    for (size_t bit = 0; bit < 8 * sizeof n; bit++) {
        m = n, ((uint8_t *)&m)[bit / 8] ^= (uint8_t)(1 << bit % 8);
        CHECK(!note_good(&m));
    }
    struct line l, old, half;
    line_write(&old, 6, 4, "of the run before", 17), line_write(&l, 7, 3, "[   1.2] the cable is there", 27);
    CHECK(line_good(&l, 7) && !line_good(&l, 6) && l.length == 27);
    for (size_t bit = 0; bit < 8 * sizeof l; bit++) {
        half = l, ((uint8_t *)&half)[bit / 8] ^= (uint8_t)(1 << bit % 8);
        CHECK(!line_good(&half, 7));
    }
    for (size_t cut = 0; cut < sizeof l; cut++) {
        half = old, memcpy(&half, &l, cut);
        CHECK(!line_good(&half, 7) || !memcmp(&half, &l, sizeof l));
        CHECK(cut == 0 || !line_good(&half, 6));
        memset(&half, 0, sizeof half), memcpy(&half, &l, cut);
        CHECK(!line_good(&half, 7) || !memcmp(&half, &l, sizeof l));
    }
    printf("ok   each single wrong bit, and each half written line, is seen\n");

    // More lines than there are places: the last ones, in their order. Then a new run, which has written three only
    memset(&b, 0, sizeof b);
    for (uint32_t i = 0; i < 100; i++) { char t[40]; sprintf(t, "line %u", i); line_write(&b.lines[i % BOX_LINES], 7, i, t, strlen(t)); }
    int64_t at = -1;
    uint32_t seen = 0;
    for (const struct line *x; (x = line_after(&b, 7, at)); at = x->number, seen++) { char t[40]; sprintf(t, "line %u", 100 - BOX_LINES + seen); CHECK(!strcmp(x->text, t)); }
    CHECK(seen == BOX_LINES && at == 99);
    for (uint32_t i = 0; i < 3; i++) line_write(&b.lines[i], 8, i, "new", 3);
    seen = 0, at = -1;
    for (const struct line *x; (x = line_after(&b, 8, at)); at = x->number, seen++) CHECK(!strcmp(x->text, "new"));
    CHECK(seen == 3);
    char much[300];
    memset(much, 'y', sizeof much), much[5] = '\n', much[6] = '\x1b', much[7] = (char)0xe0;
    line_write(&l, 1, 0, much, sizeof much);
    CHECK(line_good(&l, 1) && l.length == sizeof l.text - 1 && !strncmp(l.text, "yyyyy???y", 9));
    printf("ok   the last %d lines come in their order, and none of an older run\n", BOX_LINES);

    // What others in the home network need not know
    CHECK(!strcmp(cleaned("IP address is 192.0.2.15"), "IP address is x.x.x.x") && !strcmp(cleaned("192.0.2.1:1883, 198.51.100.200."), "x.x.x.x:1883, x.x.x.x."));
    CHECK(!strcmp(cleaned("MAC address is 00:00:5E:00:53:0a"), "MAC address is xx:xx") && !strcmp(cleaned("00-00-5e-00-53-0a up"), "xx:xx up"));
    CHECK(!strcmp(cleaned("v26.12.28-alpha.1900, Circle 51.1.1, 1.2.3.4.5, 0:12:34, 12:34:56:78"), "v26.12.28-alpha.1900, Circle 51.1.1, 1.2.3.4.5, 0:12:34, 12:34:56:78"));
    CHECK(!strcmp(cleaned("1.1.1.1"), "x.x.x.x") && !strcmp(cleaned(""), "") && !strcmp(cleaned("(1.1.1.1)"), "(x.x.x.x)") && !strcmp(cleaned("1.1.1."), "1.1.1."));
    line_write(&l, 1, 0, "dhcp: 192.0.2.77", 16);
    CHECK(!strcmp(l.text, "dhcp: x.x.x.x") && l.length == 13 && line_good(&l, 1));
    note_write(&n, 1, LEFT_CRASH, 0, "a", "b", "at 192.0.2.77");
    CHECK(!strcmp(n.words, "at x.x.x.x") && note_good(&n));
    printf("ok   addresses are taken out, and versions and times stay\n");

    // Why
    IS("power", LEFT_NOTHING, true, 0x1000);
    IS("power, gone for a moment only: hatcher-os had run for 754 s", LEFT_RUNNING, true, 0x1000);
    IS("order: restart, after 754 s of hatcher-os", LEFT_ORDER, true, 0x20);
    IS("button: held for 3 s, after 754 s of hatcher-os", LEFT_BUTTON, true, 0x20);
    IS("crash of hatcher-os after 754 s: assertion failed", LEFT_CRASH, true, 0x20);
    IS("stuck: the broker's task, after 754 s of hatcher-os", LEFT_STUCK, true, 0x20);
    IS("watchdog: hatcher-os hung after 754 s", LEFT_RUNNING, true, 0x20);
    IS("watchdog: hatcher-os hung after 754 s", LEFT_RUNNING, true, 0x1020);          // nobody has cleared "power" since the start before
    IS("watchdog: hatcher-os hung after 754 s", LEFT_RUNNING, true, 0x575);           // with the number of a partition in it
    IS("watchdog, or an order to another system: what ran before has left no note", LEFT_NOTHING, true, 0x20);
    IS("unknown: the chip says 555, and there is no note", LEFT_NOTHING, true, 0x555);
    IS("unknown, perhaps the power: there is no note, and the chip does not say", LEFT_NOTHING, false, 0);
    IS("unknown: hatcher-os had run for 754 s, and the chip does not say what ended it", LEFT_RUNNING, false, 0);
    IS("unknown: hatcher-os had run for 754 s, and the chip does not say what ended it", LEFT_RUNNING, true, 0);
    IS("order: restart, after 754 s of hatcher-os", LEFT_ORDER, false, 0);
    IS("order: restart, after 754 s of hatcher-os. But the chip says power", LEFT_ORDER, true, 0x1000);
    IS("order: restart, after 754 s of hatcher-os", LEFT_ORDER, true, 0x1020);
    IS("crash of hatcher-os after 754 s: assertion failed", LEFT_CRASH, true, 0);
    printf("ok   why it started: 18 ways to put the chip and the note together\n");
}
