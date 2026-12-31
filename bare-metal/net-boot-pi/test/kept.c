// The systems on the card, with the power cut at each single sector, and the orders over the network. Also a fuzzer, with -DFUZZ
#include "../src/kept.h"
#include "../src/sha256.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

enum { FIRST = 131072, CARD = 1 << 20 };                       // sectors: 512 MB
static uint8_t *card;
static long budget;                                            // so many sectors get written, then the power is off. -1: always on
static bool torn, lies;                                        // the last one becomes half new, half old; the card says yes and stores something else
static long written;

static bool get(void *with, uint32_t s, void *to, uint32_t n) { (void)with; assert(s + n <= CARD); memcpy(to, card + (size_t)s * SECTOR, (size_t)n * SECTOR); return true; }
static bool put(void *with, uint32_t s, const void *from, uint32_t n)
{
    (void)with;
    assert(s >= FIRST && s + n <= FIRST + KEEP_SECTORS);       // never outside
    for (uint32_t i = 0; i < n; i++, written++) {
        uint8_t *to = card + (size_t)(s + i) * SECTOR;
        if (!budget) {
            if (torn) memcpy(to, (const uint8_t *)from + (size_t)i * SECTOR, SECTOR / 2), torn = false;
            return false;
        }
        if (budget > 0) budget--;
        memcpy(to, (const uint8_t *)from + (size_t)i * SECTOR, SECTOR);
        if (lies && s > FIRST + SLOT_FIRST + 100) to[7] ^= 1;
    }
    return true;
}

#ifdef FUZZ
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n)
{
    char *exact = malloc(n ? n : 1);
    memcpy(exact, d, n);
    struct order o;
    if (!order_read(&o, exact, n)) assert(o.what == STATUS || (o.is_signed && o.is_signed + 139 == n));
    free(exact);
    if (!card) card = mmap(NULL, (size_t)CARD * SECTOR, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    memset(card, 0, SECTOR);
    memcpy(card + 446, d, n < 64 ? n : 64);
    card[510] = 0x55, card[511] = 0xaa;
    struct keep_card c = { NULL, get, put, 0 };
    if (keep_find(&c, CARD)) assert(c.first >= 2048 && (uint64_t)c.first + KEEP_SECTORS <= CARD);
    return 0;
}
#else
static void tell(int percent) { assert(percent >= 0 && percent <= 100); }
static void entry(int i, uint8_t type, uint32_t from, uint32_t n) { uint8_t *p = card + 446 + 16 * i; memset(p, 0, 16); p[4] = type; memcpy(p + 8, &from, 4); memcpy(p + 12, &n, 4); }
static char piece[4][PIECES][100000];
static char paper[4][PLAN_LONGEST];
static struct plan plan[4];

static void make(int i, uint32_t kernel, uint32_t tree, uint32_t root)            // system number i
{
    const uint32_t size[PIECES] = { kernel, tree, root };
    int n = sprintf(paper[i], "net-boot-pi 1\nsystem s%d\nkind %s\nwatchdog on\n", i, tree ? "linux" : "bare-metal");
    for (int p = 0; p < PIECES; p++) {
        struct sha256 h; uint8_t sum[32];
        if (!size[p]) continue;
        for (uint32_t b = 0; b < size[p]; b++) piece[i][p][b] = (char)(rand() >> 7);
        sha256_begin(&h); sha256_more(&h, piece[i][p], size[p]); sha256_end(&h, sum);
        n += sprintf(paper[i] + n, "%s %u ", piece_name[p], size[p]);
        for (int b = 0; b < 32; b++) n += sprintf(paper[i] + n, "%02x", sum[b]);
        n += sprintf(paper[i] + n, "\n");
    }
    if (tree) sprintf(paper[i] + n, "words a=b\n");
    assert(!plan_read(&plan[i], paper[i], strlen(paper[i])));
}

static struct keeper k;
static const uint8_t id[8] = "cardid!";
static void start(void) { memset(&k, 0, sizeof k); k.card = (struct keep_card){ NULL, get, put, 0 }; budget = -1; torn = lies = false; assert(keep_find(&k.card, CARD)); kept_look(&k); }
static const char *write_(int i) { const char *from[PIECES] = { piece[i][0], piece[i][1], piece[i][2] }; return kept_write(&k, paper[i], strlen(paper[i]), &plan[i], from, id, tell); }
static int comes(void)                                         // which system starts now? As the loader does it. -1: none
{
    static char room[PIECES][101000];
    char *to[PIECES] = { room[0], room[1], room[2] };
    start();
    for (int s; (s = kept_next(&k, -1)) >= 0; k.slot[s].number = 0) {
        if (kept_read(&k, s, to, tell)) continue;
        const int i = k.slot[s].plan.system[1] - '0';
        for (int p = 0; p < PIECES; p++) assert(!memcmp(room[p], piece[i][p], plan[i].piece[p].size));
        return i;
    }
    return -1;
}

int main(void)
{
    setbuf(stdout, NULL);
    card = mmap(NULL, (size_t)CARD * SECTOR, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    card[510] = 0x55, card[511] = 0xaa;
    struct keep_card c = { NULL, get, put, 0 };
    entry(0, 0x0c, 8192, 122880); assert(!keep_find(&c, CARD));                    // the card of version 1
    assert(!keep_write(&c, 0, card, 1));
    entry(1, KEEP_TYPE, FIRST, KEEP_SECTORS); assert(keep_find(&c, CARD) && c.first == FIRST);
    assert(!keep_find(&c, 131072));                            // the image alone, in a card of 64 MB
    entry(2, KEEP_TYPE, FIRST + KEEP_SECTORS, KEEP_SECTORS); assert(!keep_find(&c, CARD));
    entry(2, 0x83, FIRST + 5, 10); assert(!keep_find(&c, CARD)); entry(2, 0x83, FIRST - 5, 6); assert(!keep_find(&c, CARD)); entry(2, 0x83, FIRST - 5, 5); assert(keep_find(&c, CARD)); entry(2, 0, 0, 0);
    entry(1, KEEP_TYPE, FIRST, KEEP_SECTORS - 1); assert(!keep_find(&c, CARD)); entry(1, KEEP_TYPE, FIRST, KEEP_SECTORS); assert(keep_find(&c, CARD));
    assert(!keep_write(&c, KEEP_SECTORS, card, 1) && !keep_write(&c, KEEP_SECTORS - 1, card, 2) && !keep_write(&c, 0xffffffff, card, 2));
    puts("ok   writes only inside of its own partition, and only if that is a good one");

    make(0, 64, 0, 0); make(1, 70000, 0, 0); make(2, 66000, 513, 99999); make(3, 512, 0, 0);
    assert(comes() == -1); assert(!write_(0) && comes() == 0 && !write_(2) && comes() == 2 && !write_(1) && comes() == 1 && !write_(3) && comes() == 3);
    written = 0; assert(!write_(3) && !written);               // it is there already
    start(); lies = true; assert(write_(2)); assert(comes() == 3);
    puts("ok   the newest one starts; a card that stores something else is found out");

    // The power goes off after each number of sectors, with and without half of a sector: the old one or the new one starts, and the next try works
    uint8_t *const before = malloc((size_t)KEEP_SECTORS * SECTOR), *const area = card + (size_t)FIRST * SECTOR;
    for (int fresh = 0; fresh < 2; fresh++) {
        long cuts = 0, all, came = 0;
        memset(area, 0, (size_t)KEEP_SECTORS * SECTOR);
        if (!fresh) start(), assert(!write_(0) && !write_(1));
        // Only these places are ever written to
        #define PLACES 4
        const size_t at[PLACES] = { 0, 1 << 20, (size_t)SLOT_FIRST * SECTOR, (size_t)(SLOT_FIRST + SLOT_ALL) * SECTOR }, len[PLACES] = { 512, 512, (SLOT_FIRST * SECTOR) + 300000, (SLOT_FIRST * SECTOR) + 300000 };
        #define COPY(to, from) for (int p = 0; p < PLACES; p++) memcpy((to) + at[p], (from) + at[p], len[p])
        COPY(before, area);
        start(); written = 0; assert(!write_(2)); all = written;
        for (int half = 0; half < 2; half++)
            for (long cut = 0; cut < all; cut++, cuts++) {
                COPY(area, before);
                start(); budget = cut; torn = half;
                assert(write_(2));
                const int is = comes();
                came += is == 2;                               // half of the last sector is all of its head
                if (is != (fresh ? -1 : 1) && !(is == 2 && half && cut == all - 1)) return printf("BAD  cut after %ld of %ld sectors: %d starts\n", cut, all, is), 1;
                assert(!write_(2) && comes() == 2);
            }
        printf("ok   the power cut at each of %ld moments while %s is written: %s, and the next try works. Once all of the new one was there: %ld\n", cuts, fresh ? "the first system" : "a new system", fresh ? "nothing starts from the card" : "the old one starts", came);
        if (fresh) continue;
        // Factory reset, cut as well
        for (int half = 0; half < 2; half++) {
            COPY(area, before);
            start(); budget = 0; torn = half; assert(!keep_forget(&k.card, k.newest)); assert(comes() == (half ? -1 : 1));       // half of the sector is all of the mark
        }
        start(); assert(keep_forget(&k.card, k.newest)); assert(comes() == -1); assert(keep_forget(&k.card, 1) && comes() == -1);
        assert(!write_(3) && comes() == 3); start(); assert(keep_forget(&k.card, k.newest) && comes() == -1); assert(!write_(3) && comes() == 3);
        area[100] ^= 1; assert(comes() == 3 || comes() == -1); area[(1 << 20) + 100] ^= 1;
        puts("ok   a factory reset forgets all, at once or not at all; the next system counts again");
    }
    free(before);
    memset(area, 0, 4 << 20); assert(comes() == -1);           // the image is written anew: old heads do not count
    start(); assert(!kept_write(&k, paper[1], strlen(paper[1]), &plan[1], (const char *[]){ piece[1][0], NULL, NULL }, (const uint8_t *)"another", tell)); assert(comes() == 1 && kept_next(&k, kept_next(&k, -1)) == -1);
    assert(!write_(2) && comes() == 2);
    const int s = kept_next(&k, -1); area[(size_t)(SLOT_FIRST + s * SLOT_ALL + SLOT_FIRST) * SECTOR + 1000] ^= 1;
    assert(comes() == 1);                                      // the newest is broken
    assert(!write_(3) && comes() == 3);
    puts("ok   a card that was written anew has forgotten; a broken slot: the older one starts, and the next new one works");

    struct order o; struct numbers numbers = { 0 }; char t[600]; uint8_t a[NUMBER] = { 0xaa }, b[NUMBER] = { 0xbb };
    assert(!order_read(&o, "net-boot-pi order 1\ndo status\n", 30) && o.what == STATUS);
    int n = sprintf(t, "net-boot-pi order 1\ndo factory-reset\nto 10.0.5.255\nnumber "); for (int i = 0; i < NUMBER; i++) n += sprintf(t + n, "%02x", i); n += sprintf(t + n, "\n");
    assert(!strcmp(order_read(&o, t, (size_t)n), "it is not signed"));
    const int is_signed = n; n += sprintf(t + n, "signature "); for (int i = 0; i < 64; i++) n += sprintf(t + n, "%02x", 255 - i); n += sprintf(t + n, "\n");
    assert(!order_read(&o, t, (size_t)n) && o.what == FACTORY_RESET && o.to[3] == 255 && o.number[15] == 15 && o.is_signed == (size_t)is_signed && o.signature[63] == 192);
    assert(plan_read(&plan[0], t, (size_t)n));                 // an order is no plan, and a plan is no order
    assert(order_read(&o, paper[1], strlen(paper[1])));
    for (int i = 0; i < n; i++) assert(order_read(&o, t, (size_t)i));
    t[n] = '\n'; assert(order_read(&o, t, (size_t)n + 1));
    number_out(&numbers, a, 1000); assert(number_known(&numbers, a, 30999) && !number_known(&numbers, a, 31000) && !number_known(&numbers, b, 1000)); number_used(&numbers, a); assert(!number_known(&numbers, a, 1000));
    number_out(&numbers, a, 0); for (int i = 0; i < 8; i++) b[1] = (uint8_t)i, number_out(&numbers, b, 0);
    assert(!number_known(&numbers, a, 1) && number_known(&numbers, b, 1));
    puts("ok   orders: one form only, a number counts once and for 30 s");
    struct note note = { .first = 7, .system = "egg" }; note_close(&note); assert(note_good(&note)); note.kept ^= 1; assert(!note_good(&note));
    return 0;
}
#endif
