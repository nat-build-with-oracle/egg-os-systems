// The upgrade of a card (src/card-work.c) on an image in the memory: the power goes off at every sector, the card spoils, loses or refuses what it is told, and damaged cards come in.
// What stands on the card afterwards is judged by a reader of its own, which shares nothing with card.c.   card IMAGE NEW-LOADER OLD-LOADER PART [all]
// PART: 0 to 4, so that they can run at the same time
#include "../src/card-work.h"
#include "../src/sha256.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ALL = 84 << 20, NONE = -1 };
static uint8_t *card, *orig, mbr_old[512];
static uint8_t *new_loader, *old_loader;
static uint32_t new_n, old_n;
static int bad;

// ---- the reader
static struct { uint32_t reserved, fat_n, per, root, fat, data, end; } m;
static uint32_t get(const uint8_t *p, int n) { uint32_t x = 0; while (n--) x = x << 8 | p[n]; return x; }
static void layout(const uint8_t *c)
{
    const uint8_t *b = c + 8192 * 512;
    m.reserved = get(b + 14, 2), m.per = b[13], m.fat_n = get(b + 36, 4), m.root = get(b + 44, 4), m.fat = 8192 + m.reserved, m.data = m.fat + 2 * m.fat_n;
    m.end = m.per ? (8192 + 122880 - m.data) / m.per + 2 : 0;
}
static uint32_t entry(const uint8_t *c, uint32_t k) { return get(c + (size_t)m.fat * 512 + 4 * (size_t)k, 4) & 0xfffffff; }
static uint8_t *cluster(uint8_t *c, uint32_t k) { return c + (size_t)(m.data + (k - 2) * m.per) * 512; }

static int file_is(const char *name, const uint8_t *want, uint32_t n)           // in the root: 0 not there, 1 exactly these bytes, -1 anything else
{
    int hits = 0, good = 0;
    for (uint32_t c = m.root, t = 0; t < 4096 && c < 0xffffff8; c = entry(card, c), t++) {
        if (c < 2 || c >= m.end) return -1;
        for (uint32_t i = 0; i < 16 * m.per; i++) {
            const uint8_t *l = cluster(card, c) + 32 * i;
            if (!l[0]) goto end;
            if (l[0] == 0xe5 || l[11] & 8 || memcmp(l, name, 11)) continue;
            hits++;
            if (get(l + 28, 4) != n) continue;
            uint32_t k = get(l + 20, 2) << 16 | get(l + 26, 2), done = 0;
            bool ok = true;
            for (; done < n && ok; k = entry(card, k)) {
                const uint32_t some = n - done < 512 * m.per ? n - done : 512 * m.per;
                ok = k >= 2 && k < m.end && !memcmp(cluster(card, k), want + done, some), done += some;
            }
            good += ok && k >= 0xffffff8;
        }
    }
end:
    return !hits ? 0 : hits == 1 && good == 1 ? 1 : -1;
}

static char why[100];
static const uint8_t claw[] = "door = http://192.0.2.1:1/v1\r\ntoken = x\r\nmodel = m\r\n";
enum { BROKEN, OLD, OLD_PLACE, NEW, NEW_PLACE };
static int state(void)
{
    *why = 0;
    if (memcmp(card, orig, 462) || memcmp(card + 478, orig + 478, 34)) return strcpy(why, "MBR"), BROKEN;
    if (memcmp(card + 8192 * 512, orig + 8192 * 512, m.reserved * 512)) return strcpy(why, "boot sector"), BROKEN;
    for (uint32_t c = 2; c < m.end; c++) if (entry(orig, c) && c != m.root) {
        if (entry(card, c) != entry(orig, c)) return sprintf(why, "chain of cluster %u", c), BROKEN;
        if (memcmp(cluster(card, c), cluster(orig, c), 512 * m.per)) return sprintf(why, "content of cluster %u", c), BROKEN;
    }
    const uint8_t *a = cluster(orig, m.root), *b = cluster(card, m.root);
    static const char *const may[] = { "KERNEL8 IMG", "CLAW    TXT", "KERNEL8 NEW", "TRYBOOT TXT" };
    for (int i = 0; i < 16; i++) {
        bool ours = !a[32 * i] || a[32 * i] == 0xe5;
        for (int k = 0; k < 4; k++) ours |= !memcmp(a + 32 * i, may[k], 11);
        if (!ours && memcmp(a + 32 * i, b + 32 * i, 32)) return sprintf(why, "line %d of the root", i), BROKEN;
    }
    const bool new = file_is("KERNEL8 IMG", new_loader, new_n) == 1, old = file_is("KERNEL8 IMG", old_loader, old_n) == 1;
    if (!new && !old) return strcpy(why, "kernel8.img"), BROKEN;
    const int saved = file_is("KERNEL8 OLD", old_loader, old_n), mbr = file_is("MBR     OLD", mbr_old, 512), c = file_is("CLAW    TXT", claw, sizeof claw - 1), n = file_is("KERNEL8 NEW", new_loader, new_n);
    if (saved < 0 || mbr < 0 || c < 0 || n < 0 || (new && saved != 1)) return sprintf(why, "kernel8.old %d, mbr.old %d, claw.txt %d, kernel8.new %d", saved, mbr, c, n), BROKEN;
    return (new ? NEW : OLD) + (card[466] == 0xda);
}

// ---- the card, with its faults
enum { LOW = 16 << 20, PLACE = 64 << 20, PLACE_N = 2 << 20 }; // what a run can touch: wr() minds that it is no more
enum fault { GOOD, SPOILED, REFUSED, LOST, SPOILED_REFUSED, BESIDE, STAYS };
static jmp_buf off;
static long sectors, calls, cut, faulty;                       // cut: the power goes off when so many sectors are written. faulty: the number of the write that goes wrong
static enum fault fault;
static int times, waits, reads_bad;
static uint32_t victim, beside, wrong_place;
static bool guard, torn;
static unsigned seed = 1;
static unsigned dice(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }

static bool allowed(uint32_t s, const uint8_t *new)
{
    if (s == 0) return !memcmp(new, orig, 462) && !memcmp(new + 478, orig + 478, 34);
    if (s >= 131072 && s < 131072 + 4096) return true;
    if (s >= m.fat && s < m.data) {
        const uint8_t *o = orig + (size_t)(m.fat + (s - m.fat) % m.fat_n) * 512;
        for (int i = 0; i < 512; i++) if (o[i]) return false;
        return true;
    }
    if (s < m.data || s >= 131072) return false;
    const uint32_t c = (s - m.data) / m.per + 2;
    return !entry(orig, c) || c == m.root || m.root == 0 || entry(orig, m.root) < 0xffffff8;              // a longer root: state() looks at its lines
}
static bool swapped;                                           // somebody else's card is in the slot
static long swap_at;
static uint8_t *mine_, *other;
static uint32_t in_slot = 1, known = 1;
static void other_card(void) { uint8_t *const c = card; card = swapped ? mine_ : other, mine_ = swapped ? mine_ : c, swapped = !swapped, in_slot++; }
static void whose(void *with, uint32_t id[4]) { memset(id, 0, 16), id[0] = swapped ? 2 : 1; }
static bool rd(void *with, uint32_t at, void *to, uint32_t n)
{
    if (known != in_slot) return known = in_slot, false;       // the first question to a card that has just come gets no answer: it does not know this number of a card
    if (reads_bad && dice() % 100 < (unsigned)reads_bad) return false;
    if ((uint64_t)(at + n) * 512 > ALL) return memset(to, 0, n * 512), true;
    memcpy(to, card + (size_t)at * 512, n * 512);
    return true;
}
static bool wr(void *with, uint32_t at, const void *from, uint32_t n)
{
    uint8_t *const to = card + (size_t)at * 512;
    if ((uint64_t)(at + n) * 512 > LOW && ((uint64_t)at * 512 < PLACE || (uint64_t)(at + n) * 512 > PLACE + PLACE_N)) return wrong_place = at, true;
    if (known != in_slot) return known = in_slot, false;
    if (swapped) return wrong_place = at, true;                // it wrote on it
    calls++;
    if (calls == swap_at) { swap_at = 0, other_card(); return false; }
    if (calls == faulty || (times && victim >= at && victim < at + n)) {
        if (calls == faulty) victim = at;
        else times--;
        if (fault == BESIDE) memcpy(to, from, n * 512), memset(card + (size_t)beside * 512, 0xa5, 512);
        else if (fault != REFUSED && fault != LOST) memset(to, 0xa5, (calls == faulty ? n : 1) * 512);
        return fault != REFUSED && fault != SPOILED_REFUSED;
    }
    if (cut != NONE && sectors + n > cut) {
        if (torn) { for (uint32_t i = 0; i < n; i++) if (dice() & 1) memcpy(to + i * 512, (const uint8_t *)from + i * 512, 512); }
        else memcpy(to, from, (size_t)(cut - sectors) * 512);
        longjmp(off, 1);
    }
    for (uint32_t i = 0; i < n && guard; i++) if (!allowed(at + i, (const uint8_t *)from + i * 512)) wrong_place = at + i;
    memcpy(to, from, n * 512), sectors += n;
    return true;
}
static bool flush(void *with) { return true; }
static void tell(const char *what) { }
static void wait(bool danger) { if (swapped && waits == 3) other_card(); if (++waits > 40) longjmp(off, 2); }

static struct card_plan p;
static struct card_wish wish;
static struct keep_card c = { 0, rd, wr, 0 };
static const char *go(bool once)
{
    static const struct card_hands hands = { whose, flush, tell, wait };
    wish.once = once;
    const char *const wrong = card_plan(&p, &c, &wish);
    return wrong ? wrong : card_work(&p, &wish, &hands);
}
static void fresh(const uint8_t *from) { memcpy(card, from, LOW), memcpy(card + PLACE, from + PLACE, PLACE_N), sectors = calls = times = waits = reads_bad = 0, cut = faulty = NONE, fault = GOOD, swap_at = 0, victim = wrong_place = ~0u, guard = torn = false; }
static void tells(bool good, const char *what) { bad += !good; printf("%s card: %s\n", good ? "ok  " : "BAD ", what); fflush(stdout); }
#define TELL(good, ...) do { char s[600]; snprintf(s, sizeof s, __VA_ARGS__); tells(good, s); } while (0)

static void all_of(const char *name, bool once, bool every)
{
    const int end = once ? OLD : NEW_PLACE;
    fresh(orig), guard = true;
    const char *wrong = go(once);
    const long all = sectors, writes = calls;
    char what[200];
    snprintf(what, sizeof what, "%s", once ? "try" : "go");
    const int is = state();
    TELL(!wrong && is == end && wrong_place == ~0u, "%s, %s: %ld sectors in %ld writes, %s%s", name, what, all, writes, wrong ? wrong : "done", *why ? why : "");
    if (once) TELL(file_is("KERNEL8 NEW", new_loader, new_n) == 1, "%s, try: kernel8.new is the new loader, kernel8.img the old one", name);
    calls = 0, wrong = go(once);
    TELL(!wrong && !p.n && !calls, "%s, %s: once more, nothing to do", name, what);
    if (wrong_place != ~0u) printf("     sector %u\n", wrong_place);

    int seen[5] = { 0 }, stuck = 0, again = 0;
    for (int way = 0; way < 2; way++)
        for (long k = 0; k <= all; k += every || k > all - 40 || k < 40 ? 1 : 7) {
            fresh(orig), cut = k, torn = way, seed = (unsigned)k + 1;
            if (!setjmp(off)) go(once);
            seen[state()]++;
            if (k % 11 && k < all - 12) continue;
            cut = NONE, sectors = calls = 0;
            wrong = go(once), again++, stuck += wrong || state() != end;
        }
    TELL(!seen[BROKEN] && !stuck, "%s, %s: the power off at %d places: %d times the card does not start (old %d, old with the place %d, new %d, new with the place %d); then once more, %d times, %d did not end well", name, what,
         seen[0] + seen[1] + seen[2] + seen[3] + seen[4], seen[0], seen[1], seen[2], seen[3], seen[4], again, stuck);

    uint32_t start = 0;                                        // start.elf
    for (int i = 0; i < 16; i++) { const uint8_t *l = cluster(orig, m.root) + 32 * i; if (!memcmp(l, "START   ELF", 11)) start = m.data + ((get(l + 20, 2) << 16 | get(l + 26, 2)) - 2) * m.per; }
    const uint32_t places[5] = { 0, 8192, m.fat + 1, m.data + (m.root - 2) * m.per, start + 100 };
    TELL(start, "%s: it has a start.elf", name);
    static const char *const names[] = { "", "spoiled, 1, 3, 8 or 21 times", "refused, as often", "lost, and it says yes, as often", "spoiled and refused, as often", "good, but the MBR, boot sector, FAT, root or start.elf is spoiled", "" };
    for (int f = SPOILED; f <= BESIDE; f++) {
        int broken = 0, lie = 0, never = 0, tried = 0;
        static const int more[] = { 0, 2, 7, 20, 0 };
        for (int t = 0; t < (f == BESIDE ? 5 : 4); t++)
            for (long k = 1; k <= writes; k++) {
                fresh(orig), fault = (enum fault)f, faulty = k, times = more[t], tried++;
                beside = places[(k + t) % 5];
                volatile int ended = setjmp(off);
                if (!ended) wrong = go(once);
                times = 0;
                const int s = state();
                never += ended != 0, broken += !s, lie += !ended && !wrong && s != end;
                if (!s) printf("     %s, write %ld: %s\n", names[f], k, why);
            }
        TELL(!broken && !lie && !never, "%s, %s: a write %s: %d tried, does not start %d, wrong \"done\" %d, never ends %d", name, what, names[f], tried, broken, lie, never);
    }
    int left = 0, held = 0;
    for (long k = 1; k <= writes; k++) {                       // for ever: it may not come back while the card is broken
        fresh(orig), fault = SPOILED, faulty = k, times = 1 << 30;
        volatile int ended = setjmp(off);
        if (!ended) go(once);
        if (!state()) ended ? held++ : left++;
    }
    TELL(!left, "%s, %s: a sector that never takes anything: %d times it stays and goes on trying, %d times it leaves a broken card", name, what, held, left);
    int broken = 0;
    for (int k = 0; k < 40; k++) {                             // the card answers some questions not at all
        fresh(orig), seed = (unsigned)k * 77 + 5, reads_bad = 1 + k % 3;
        volatile int ended = setjmp(off);
        if (!ended) go(once), broken += !state();
    }
    TELL(!broken, "%s, %s: 1 to 3 of 100 reads fail: it never leaves a broken card", name, what);
}

static void another_card(void)                                 // comes into the slot instead of ours, at each write, and stays for a while
{
    int wrote_on_it = 0, bad_end = 0, n = 0;
    other = malloc(ALL), memcpy(other, orig, ALL), memset(other + 131072 * 512, 0x77, 512);
    fresh(orig), go(false);
    for (const long writes = calls; n < writes; n++) {
        fresh(orig), swap_at = n + 1;
        volatile int ended = setjmp(off);
        const char *const wrong = ended ? "never ends" : go(false);
        wrote_on_it += wrong_place != ~0u;
        if (swapped) other_card();
        const int s = state();
        bad_end += ended || s == BROKEN || (!wrong && s != NEW_PLACE);
    }
    swap_at = 0, free(other);
    TELL(!wrote_on_it && !bad_end, "another card comes into the slot at each of %d writes: %d times it was written on, %d times ours did not end well when it came back", n, wrote_on_it, bad_end);
}

static void damaged(const uint8_t *from, int cards)
{
    int upgraded = 0, refused = 0, wrong_ones = 0;
    uint8_t *const mine = orig;
    orig = malloc(ALL);
    for (int t = 0; t < cards; t++) {
        memcpy(orig, from, ALL), layout(from), seed = (unsigned)t * 7919 + 1;
        const unsigned where = dice() % 5;
        const uint32_t root = (m.data + (m.root - 2) * m.per) * 512;
        for (unsigned k = 1 + (dice() % 4 == 0) * (dice() % 8); k; k--) {
            const uint32_t at = where == 0 ? 446 + dice() % 64 : where == 1 ? 8192 * 512 + dice() % 90 : where == 2 ? m.fat * 512 + dice() % 32000 : where == 3 ? (m.fat + m.fat_n) * 512 + dice() % 32000 : root + dice() % 512;
            orig[at] = dice() % 3 ? (uint8_t)dice() : dice() & 1 ? 0 : 255;
        }
        layout(orig);
        fresh(orig), guard = m.per && m.fat_n && m.fat_n < 61000 && m.data < 131000;
        if (setjmp(off)) { wrong_ones++, printf("     damaged card %d: it does not end\n", t); continue; }
        const char *const wrong = go(t & 1);
        calls ? upgraded++ : refused++;
        if (wrong_place != ~0u || (calls && wrong)) wrong_ones++, printf("     damaged card %d: sector %u, %s\n", t, wrong_place, wrong ? wrong : "done");
    }
    free(orig), orig = mine, layout(orig);
    TELL(!wrong_ones, "%d damaged cards: %d upgraded, %d refused before anything was written, %d wrong", cards, upgraded, refused, wrong_ones);
}

static uint8_t *file(const char *name, uint32_t *n, size_t room)
{
    FILE *const f = fopen(name, "rb");
    if (!f) exit(9);
    fseek(f, 0, SEEK_END), *n = (uint32_t)ftell(f), rewind(f);
    uint8_t *const b = calloc(1, room > *n ? room : *n);
    if (fread(b, 1, *n, f) != *n) exit(9);
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    uint32_t n;
    struct sha256 h;
    struct order o;
    struct card_order q;
    if (argc < 5) return 2;
    const int part = atoi(argv[4]);
    orig = file(argv[1], &n, ALL), card = malloc(ALL), memcpy(card, orig, ALL), new_loader = file(argv[2], &new_n, 0), old_loader = file(argv[3], &old_n, 0);
    memcpy(mbr_old, orig, 512), memset(mbr_old + 462, 0, 16);
    wish = (struct card_wish){ .loader = new_loader, .loader_n = new_n, .sectors = 1 << 20 };
    sha256_begin(&h), sha256_more(&h, new_loader, new_n), sha256_end(&h, wish.loader_sum), sha256_begin(&h), sha256_more(&h, old_loader, old_n), sha256_end(&h, wish.old_sum);
    layout(orig);
    const bool every = argc > 5;
    uint8_t *const first = orig;
    if (part == 0) all_of("the card", true, every);
    if (part == 1) all_of("the card", false, every);
    wish.claw = claw, wish.claw_n = sizeof claw - 1;
    if (part == 2) all_of("with claw.txt", false, every);
    if (part == 4) another_card(), damaged(first, every ? 1500 : 200);
    if (part < 3) return printf("%s\n", bad ? "BAD" : "all ok"), bad != 0;

    fresh(first), go(true);                                    // and from the card that has started the new loader once
    orig = malloc(ALL), memcpy(orig, card, ALL);
    const char *const wrong = go(false);
    TELL(!wrong && state() == NEW_PLACE && file_is("KERNEL8 NEW", new_loader, new_n) == 0 && file_is("TRYBOOT TXT", claw, 1) == 0, "try, then go: kernel8.img is the very file that was tried, kernel8.new and tryboot.txt are gone%s%s", wrong ? ": " : "", wrong ? wrong : why);
    // The two files of the try are no longer what they were, by design. state() must not mind the cluster of tryboot.txt, and it does not: that one stays as it is
    if (part == 3) return all_of("after a try, with claw.txt", false, every), printf("%s\n", bad ? "BAD" : "all ok"), bad != 0;

    static const char sum[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    char text[500];
    const char *const tail = "to 1.2.3.4\nnumber 00112233445566778899aabbccddeeff\n";
    static const struct { const char *what; int is; } orders[] = { { "look", LOOK }, { "go %s", GO }, { "try %s", TRY }, { "look 6482 %s", LOOK }, { "look 0 %s", -1 }, { "look 65536 %s", -1 }, { "look  %s", -1 }, { "go", -1 }, { "go %s1", -1 }, { "", -1 }, { "reboot", -1 }, { "look 1x %s", -1 } };
    int right = 0;
    for (size_t i = 0; i < sizeof orders / sizeof *orders; i++) {
        char what[120], sign[140];
        snprintf(what, sizeof what, orders[i].what, sum), memset(sign, 'a', 128), sign[128] = 0;
        const int body = snprintf(text, sizeof text, "net-boot-pi upgrade 1\ndo %s\n%s", what, tail), end = body + snprintf(text + body, sizeof text - (size_t)body, "signature %s\n", sign);
        const char *const w = card_order_read(&o, &q, text, (size_t)end);
        const bool good = orders[i].is < 0 ? w != NULL : !w && (int)q.what == orders[i].is && o.is_signed == (size_t)body && o.to[3] == 4 && (q.claw == (i == 3)) && (i != 3 || q.port == 6482);
        right += good && card_order_read(&o, &q, text, (size_t)body);                       // and not without a signature
        for (int k = 0; k < end; k++) card_order_read(&o, &q, text, (size_t)k);
    }
    TELL(right == sizeof orders / sizeof *orders, "%d of %d orders are read as they should", right, (int)(sizeof orders / sizeof *orders));
    printf("%s\n", bad ? "BAD" : "all ok");
    return bad != 0;
}
