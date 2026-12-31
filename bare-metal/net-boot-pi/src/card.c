// From ../../../small-linux/claw-linux/src/card.c (927b8672), where it is at home. Two things are new here: "once" (card.h), and the 2 MB of nothing come from the heap, because a
// program on Circle has 2 MB for itself. card-work.c includes this file
//
// See card.h. The order, after a review by the one who wrote the loader:
//   1 FILES    new files into free clusters           2 CHAINS   their entries in both tables, only in sectors of the tables that nobody has an entry in
//   3 EMPTY    2 MB of nothing where the kept system will be. Then all of it, and every old file, is read once more. Until here the card has not changed for anybody
//   4 MBR      one sector: the second partition. The old loader does not look at it
//   5 SWITCH   one sector, that of the root with the line of kernel8.img: it gets the new content, and kernel8.old, mbr.old and claw.txt appear, all at once
#include "card.h"
#include "sha256.h"
#include <stdlib.h>
#include <string.h>

enum { PER = SECTOR / 4, LOST = 0x0ffffff8, ONCE = 128 };
static struct { uint32_t fat, fat_n, data, per, root, end; } v;                 // sectors from the start of the card. end: the first cluster that is not there
static uint32_t *table, *twin, *mine;                          // the two tables; mine: what I add
static uint8_t *owned;                                         // clusters that a file has
static uint8_t mbr[SECTOR], root[SECTOR], new_mbr[SECTOR];
static uint32_t *chains, from;                                 // what goes into both tables; from: where the next free room is looked for
static uint8_t *none;                                           // CARD_EMPTY sectors of nothing

static uint32_t get(const uint8_t *p, int n) { uint32_t x = 0; while (n--) x = x << 8 | p[n]; return x; }
static void set(uint8_t *p, int n, uint32_t x) { for (; n--; x >>= 8) *p++ = (uint8_t)x; }
static uint32_t next(uint32_t c) { return table[c] & 0x0fffffff; }
static uint32_t place(uint32_t c) { return v.data + (c - 2) * v.per; }
static bool rd(const struct keep_card *c, uint32_t at, void *to, uint32_t n)
{
    for (uint32_t some; n; at += some, n -= some, to = (uint8_t *)to + some * SECTOR) if (!c->read(c->with, at, to, some = n < ONCE ? n : ONCE)) return false;
    return true;
}
#define NO(why) return why
#define READ(at, to, n) do { if (!rd(p->card, at, to, n)) NO("the card does not answer"); } while (0)

static const char *hash_file(struct card_plan *p, uint32_t first, uint32_t size, uint8_t sum[32])
{
    static uint8_t some[128 * SECTOR];
    struct sha256 s;
    sha256_begin(&s);
    for (uint32_t left = size, c = first; left; c = next(c)) {
        const uint32_t n = left < v.per * SECTOR ? left : v.per * SECTOR;
        READ(place(c), some, v.per);
        sha256_more(&s, some, n), left -= n;
    }
    sha256_end(&s, sum);
    return NULL;
}

static const char *own(uint32_t first, uint32_t *n)            // every cluster has one owner, and every chain an end
{
    *n = 0;
    for (uint32_t c = first; ; c = next(c)) {
        if (c < 2 || c >= v.end || owned[c]) NO("the FAT32 of the card is damaged: a broken chain");
        owned[c] = 1, ++*n;
        if (next(c) >= LOST) return NULL;
    }
}

static const char *folder(struct card_plan *p, uint32_t first, int depth, uint32_t *kernel)        // all files. kernel: the number of the sector with the line of kernel8.img
{
    uint32_t n;
    const char *wrong = own(first, &n);
    uint8_t s[SECTOR];
    if (wrong) return wrong;
    if (depth > 4) NO("the folders on the card are too deep");
    for (uint32_t c = first; ; c = next(c)) {
        for (uint32_t k = 0; k < v.per; k++) {
            READ(place(c) + k, s, 1);
            for (int i = 0; i < 16; i++) {
                const uint8_t *const l = s + 32 * i;
                if (!l[0]) return NULL;
                if (l[0] == 0xe5 || l[0] == '.' || l[11] & 8) continue;
                const uint32_t at = get(l + 20, 2) << 16 | get(l + 26, 2), size = get(l + 28, 4);
                if (l[11] & 16) { if ((wrong = folder(p, at, depth + 1, NULL))) return wrong; continue; }
                if (p->files == sizeof p->file / sizeof *p->file) NO("there are more files on the card than I know from it");
                p->file[p->files].line = (place(c) + k) * 16 + (uint32_t)i, p->file[p->files].first = at, p->file[p->files].size = size;
                const bool boot = !depth && !memcmp(l, "BOOT    TXT", 11), is_kernel = !depth && !memcmp(l, "KERNEL8 IMG", 11);
                p->file[p->files].closed = boot;
                if (size) {
                    if ((wrong = own(at, &n))) return wrong;
                    if (n != (size + v.per * SECTOR - 1) / (v.per * SECTOR)) NO("the FAT32 of the card is damaged: a chain of another length");
                    if (!boot && (wrong = hash_file(p, at, size, p->file[p->files].sum))) return wrong;
                } else if (at) NO("the FAT32 of the card is damaged: an empty file with a chain");
                if (is_kernel) { if (*kernel) NO("the card has kernel8.img twice"); *kernel = place(c) + k; }
                p->files++;
            }
        }
        if (next(c) >= LOST) return NULL;
    }
}

static const char *read_fat(struct card_plan *p)
{
    uint8_t b[SECTOR];
    READ(CARD_PART, b, 1);
    const uint32_t kept = get(b + 14, 2), all = get(b + 32, 4);
    v.per = b[13], v.fat_n = get(b + 36, 4), v.root = get(b + 44, 4), v.fat = CARD_PART + kept, v.data = v.fat + 2 * v.fat_n;
    if (get(b + 510, 2) != 0xaa55 || get(b + 11, 2) != SECTOR || !v.per || v.per & (v.per - 1) || v.per > 128 || !kept || b[16] != 2 || get(b + 22, 2) || get(b + 40, 2) & 0x8f || get(b + 42, 2) || !v.fat_n
        || v.fat_n > CARD_PART_N / 2 || all > CARD_PART_N || v.data >= CARD_PART + all) NO("its first partition is no FAT32 as net-boot-pi makes it");
    v.end = (CARD_PART + all - v.data) / v.per + 2;
    if (v.end > v.fat_n * PER) NO("the FAT32 of the card is damaged");
    free(table), free(twin), free(mine), free(owned);
    table = malloc(v.fat_n * SECTOR), twin = malloc(v.fat_n * SECTOR), mine = calloc(v.fat_n, SECTOR), owned = calloc(v.end, 1);
    if (!table || !twin || !mine || !owned) NO("no memory");
    READ(v.fat, table, v.fat_n);
    READ(v.fat + v.fat_n, twin, v.fat_n);
    for (uint32_t s = 0; s < v.fat_n; s++) {                   // a cut in step 2 leaves entries in the second table that the first one has not. Nothing hangs on those
        bool empty = true;
        for (int i = 0; i < PER; i++) empty &= !table[s * PER + (uint32_t)i];
        if (!empty && memcmp(table + s * PER, twin + s * PER, SECTOR)) NO("the FAT32 of the card is damaged: its two tables differ");
    }
    return NULL;
}

static const char *look(struct card_plan *p, const struct card_wish *wish, uint32_t *kernel)       // everything that has to be as expected
{
    READ(0, mbr, 1);
    const uint8_t *const e = mbr + 446;
    if (get(mbr + 510, 2) != 0xaa55) NO("this is another card: it has no MBR");
    if (get(mbr + 440, 4) != 0x4e455442) NO("this is another card: its id is not 4e455442");
    if (e[4] != 0x0c || get(e + 8, 4) != CARD_PART || get(e + 12, 4) != CARD_PART_N) NO("its first partition is another one");
    if (wish->sectors < CARD_KEEP + CARD_KEEP_N) NO("it is smaller than 332 MB");
    p->has_place = e[20] == KEEP_TYPE && get(e + 24, 4) == CARD_KEEP && get(e + 28, 4) == CARD_KEEP_N;
    for (int i = p->has_place ? 32 : 16; i < 64; i++) if (e[i]) NO("there are other partitions on it");
    const char *wrong = read_fat(p);
    p->files = 0, *kernel = 0;
    return wrong ? wrong : folder(p, v.root, 0, kernel);
}

static int file_of(const struct card_plan *p, uint32_t sector, const char *name)                   // in the sector that "root" holds
{
    for (int i = 0; i < p->files; i++) if (p->file[i].line / 16 == sector && !memcmp(root + 32 * (p->file[i].line % 16), name, 11)) return i;
    return -1;
}

static void add(struct card_plan *p, enum card_step step, uint32_t at, uint32_t n, const uint8_t *data) { p->write[p->n++] = (struct card_write){ step, at, n, data }; }

// A place for a file. The writes for its chain come later: CHAINS is behind all FILES
static uint32_t lay(struct card_plan *p, const uint8_t *data, uint32_t n, uint8_t **copy)
{
    const uint32_t clusters = (n + v.per * SECTOR - 1) / (v.per * SECTOR), needs = (clusters + PER - 1) / PER;
    for (uint32_t free = 0, s = from; (s + 1) * PER <= v.end; s++) {
        bool all = true;
        for (uint32_t i = 0; i < PER; i++) all &= !table[s * PER + i] && !mine[s * PER + i];
        if ((free = all ? free + 1 : 0) < needs) continue;
        const uint32_t first = (s + 1 - needs) * PER;
        from = s + 1;
        if (!(*copy = calloc(clusters, v.per * SECTOR))) return 0;
        memcpy(*copy, data, n);
        for (uint32_t i = 0; i < clusters; i++) mine[first + i] = i + 1 == clusters ? 0x0fffffff : first + i + 1;
        add(p, FILES, place(first), clusters * v.per, *copy);
        return first;
    }
    return 0;
}

static bool end_behind;                                        // the sector behind "root" begins with the end of the folder, or there is none
static bool line(const char *name, uint32_t first, uint32_t n)                  // in "root". A free one, if the name is new
{
    int at = -1;
    for (int i = 0; i < 16 && at < 0; i++) if (root[32 * i] && root[32 * i] != 0xe5 && !(root[32 * i + 11] & 0x18) && !memcmp(root + 32 * i, name, 11)) at = i;
    if (at < 0) {
        for (int i = 0; i < 16 && at < 0; i++) if (!root[32 * i] || root[32 * i] == 0xe5) at = i;
        if (at < 0 || (!root[32 * at] && (at == 15 ? !end_behind : root[32 * at + 32]))) return false;       // the end of the folder moves on by one: an end has to stand there, too
        memset(root + 32 * at, 0, 32), memcpy(root + 32 * at, name, 11);
        root[32 * at + 11] = 0x20, root[32 * at + 12] = 0x18;  // small letters
        set(root + 32 * at + 22, 2, 12 << 11), set(root + 32 * at + 24, 2, 46 << 9 | 12 << 5 | 29);
    }
    set(root + 32 * at + 20, 2, first >> 16), set(root + 32 * at + 26, 2, first), set(root + 32 * at + 28, 4, n);
    return true;
}

const char *card_plan(struct card_plan *p, struct keep_card *c, const struct card_wish *wish)
{
    static uint8_t *copy[3], old[SECTOR];
    uint32_t at;
    memset(p, 0, sizeof *p), p->card = c, from = 1;
    for (int i = 0; i < 3; i++) free(copy[i]), copy[i] = NULL;
    const char *const wrong = look(p, wish, &at);
    if (wrong) return wrong;
    if (!at) NO("it has no kernel8.img");
    READ(at, root, 1);
    memcpy(p->old_mbr, mbr, SECTOR), memcpy(p->old_root, root, SECTOR);
    // The same names further on in the root would be seen by nobody here, and by the firmware they might
    uint8_t s[SECTOR];
    bool boot = false, saved = false;
    end_behind = false;
    for (uint32_t k = v.root; k < LOST; k = next(k)) {
        if (at < place(k) || at >= place(k) + v.per) continue;
        const uint32_t behind = at + 1 < place(k) + v.per ? at + 1 : next(k) < LOST ? place(next(k)) : 0;
        if (behind) READ(behind, s, 1);
        end_behind = !behind || !*s;
    }
    for (uint32_t k = v.root; k < LOST; k = next(k))
        for (uint32_t i = 0; i < v.per * 16; i++) {
            if (!(i % 16)) READ(place(k) + i / 16, s, 1);
            const uint8_t *const l = s + 32 * (i % 16);
            if (!l[0]) goto end;
            if (l[0] == 0xe5 || l[11] & 8) continue;
            boot |= !memcmp(l, "BOOT    TXT", 11), saved |= !memcmp(l, "MBR     OLD", 11);
            if (!memcmp(l, "KERNEL8 OLD", 11) && file_of(p, at, "KERNEL8 IMG") >= 0 && memcmp(p->file[file_of(p, at, "KERNEL8 IMG")].sum, wish->loader_sum, 32)) NO("there is a kernel8.old already");
            if (!memcmp(l, "CLAW    TXT", 11) && wish->claw && place(k) + i / 16 != at) NO("claw.txt is there, in another sector than kernel8.img");
        }
end:
    if (!boot) NO("it has no boot.txt");
    const int kernel = file_of(p, at, "KERNEL8 IMG");
    if (kernel < 0) NO("the FAT32 of the card is damaged");
    p->has_loader = !memcmp(p->file[kernel].sum, wish->loader_sum, 32);
    if (!p->has_loader && memcmp(p->file[kernel].sum, wish->old_sum, 32)) NO("its kernel8.img is another loader than the one I know");

    uint32_t first;
    const int tried = file_of(p, at, "KERNEL8 NEW"), trial = file_of(p, at, "TRYBOOT TXT");
    const bool same_loader = tried >= 0 && !memcmp(p->file[tried].sum, wish->loader_sum, 32);
    p->tried = same_loader && trial >= 0;
    if (wish->once) {
        static uint8_t words[SECTOR];
        const int config = file_of(p, at, "CONFIG  TXT");
        static const char takes[] = "kernel=kernel8.img";
        uint32_t n = 0, k = 0, hits = 0;
        if (p->has_loader) NO("kernel8.img is the new loader already, there is nothing to try");
        if (config < 0 || !(n = p->file[config].size) || n > SECTOR) NO("its config.txt is another one than I know");
        READ(place(p->file[config].first), words, 1);
        memset(words + n, 0, SECTOR - n);
        for (uint32_t i = 0; i + sizeof takes - 1 <= n; i++) if (!memcmp(words + i, takes, sizeof takes - 1)) k = i, hits++;
        if (hits != 1) NO("its config.txt is another one than I know");
        memcpy(words + k + sizeof takes - 4, "new", 3);
        struct sha256 h;
        uint8_t sum[32];
        sha256_begin(&h), sha256_more(&h, words, n), sha256_end(&h, sum);
        const bool same_words = trial >= 0 && !memcmp(p->file[trial].sum, sum, 32);
        if ((tried >= 0 && !same_loader) || (trial >= 0 && !same_words)) NO("there is another kernel8.new or tryboot.txt already");
        if (!same_loader) {
            if (!(first = lay(p, wish->loader, wish->loader_n, &copy[0]))) NO("there is no room on the card");
            if (!line("KERNEL8 NEW", first, wish->loader_n)) NO("there is no free line for kernel8.new beside that of kernel8.img");
        }
        if (!same_words) {
            if (!(first = lay(p, words, n, &copy[1]))) NO("there is no room on the card");
            if (!line("TRYBOOT TXT", first, n)) NO("there is no free line for tryboot.txt beside that of kernel8.img");
        }
        p->has_place = true;                                   // the partition is not for now
        goto lines;
    }
    if (same_loader) root[32 * (p->file[tried].line % 16)] = 0xe5;             // their lines are free for the new names, all in the one write of the switch
    if (same_loader && trial >= 0) root[32 * (p->file[trial].line % 16)] = 0xe5;
    if (!p->has_loader) {
        if (same_loader) first = p->file[tried].first;         // the very file that has started once
        else if (!(first = lay(p, wish->loader, wish->loader_n, &copy[0]))) NO("there is no room on the card");
        if (!line("KERNEL8 OLD", p->file[kernel].first, p->file[kernel].size)) NO("there is no free line beside that of kernel8.img");
        line("KERNEL8 IMG", first, wish->loader_n);
    }
    if ((!p->has_loader || !p->has_place) && !saved) {         // as it was before the partition, also if a cut came right behind that
        memcpy(old, mbr, SECTOR), memset(old + 462, 0, 16);
        if (!(first = lay(p, old, SECTOR, &copy[1]))) NO("there is no room on the card");
        if (!line("MBR     OLD", first, SECTOR)) NO("there is no free line for mbr.old beside that of kernel8.img");
    }
    int claw;
    struct sha256 h;
    claw = file_of(p, at, "CLAW    TXT");
    uint8_t sum[32];
    if (wish->claw) sha256_begin(&h), sha256_more(&h, wish->claw, wish->claw_n), sha256_end(&h, sum);
    if (wish->claw && (claw < 0 || memcmp(sum, p->file[claw].sum, 32))) {
        if (!(first = lay(p, wish->claw, wish->claw_n, &copy[2]))) NO("there is no room on the card");
        if (!line("CLAW    TXT", first, wish->claw_n)) NO("there is no free line for claw.txt beside that of kernel8.img");
    }
lines:
    if (p->n) {                                                // what I have taken lies in one piece: each file has the first room that is large enough
        uint32_t low = v.fat_n, high = 0;
        for (uint32_t s_ = 0; s_ < v.fat_n; s_++) for (uint32_t i = 0; i < PER; i++) if (mine[s_ * PER + i]) { if (s_ < low) low = s_; high = s_; }
        for (uint32_t s_ = low; s_ <= high; s_++) for (uint32_t i = 0; i < PER; i++) if (table[s_ * PER + i]) NO("the free room on the card lies in pieces");
        const uint32_t n = high + 1 - low;                     // a copy: "mine" goes when the card is read again
        free(chains);
        if (!(chains = malloc(n * SECTOR))) NO("no memory");
        memcpy(chains, mine + low * PER, n * SECTOR);
        add(p, CHAINS, v.fat + v.fat_n + low, n, (const uint8_t *)chains);                      // the second table first
        add(p, CHAINS, v.fat + low, n, (const uint8_t *)chains);
    }
    if (!p->has_place) {
        const uint8_t head[8] = { 0, 0xfe, 0xff, 0xff, KEEP_TYPE, 0xfe, 0xff, 0xff };
        if (!none && !(none = calloc(CARD_EMPTY, SECTOR))) NO("no memory");
        add(p, EMPTY, CARD_KEEP, CARD_EMPTY, none);
        memcpy(new_mbr, mbr, SECTOR), memcpy(new_mbr + 462, head, 8), set(new_mbr + 470, 4, CARD_KEEP), set(new_mbr + 474, 4, CARD_KEEP_N);
        add(p, MBR, 0, 1, new_mbr);
    }
    if (memcmp(root, p->old_root, SECTOR)) add(p, SWITCH, at, 1, root);

    sha256_begin(&h);
    for (int i = 0; i < p->n; i++) {
        uint8_t is[12];
        set(is, 4, p->write[i].step), set(is + 4, 4, p->write[i].at), set(is + 8, 4, p->write[i].n);
        sha256_more(&h, is, sizeof is), sha256_more(&h, p->write[i].data, p->write[i].n * SECTOR);
    }
    sha256_end(&h, p->sum);
    return NULL;
}

static bool same(const struct card_plan *p, const struct card_write *w)
{
    static uint8_t back[ONCE * SECTOR];
    for (uint32_t i = 0; i < w->n; i += ONCE) {
        const uint32_t some = w->n - i < ONCE ? w->n - i : ONCE;
        if (!rd(p->card, w->at + i, back, some) || memcmp(back, w->data + i * SECTOR, some * SECTOR)) return false;
    }
    return true;
}

static const char *old_files(const struct card_plan *was, const struct card_wish *wish, const char *wrong)        // is every file what it was? kernel8.img and claw.txt may be the new ones
{
    static struct card_plan now;
    uint32_t at;
    memset(&now, 0, sizeof now), now.card = was->card;         // boot.txt has no sum: what the last round left in its place must not stand for one
    const char *const bad = look(&now, wish, &at);
    if (bad) return bad;
    for (int i = 0; i < was->files; i++) {
        bool there = false;
        for (int k = 0; k < now.files; k++) there |= now.file[k].first == was->file[i].first && now.file[k].size == was->file[i].size && !memcmp(now.file[k].sum, was->file[i].sum, 32);
        const char *const name = was->file[i].line / 16 == at ? (const char *)was->old_root + 32 * (was->file[i].line % 16) : "";
        if (!there && memcmp(name, "CLAW    TXT", 11) && memcmp(name, "KERNEL8 NEW", 11) && memcmp(name, "TRYBOOT TXT", 11)) return wrong;
    }
    return NULL;
}

static bool try_write(const struct card_plan *p, const struct card_write *w, bool (*flush)(void *with))             // what the card answers is no proof. What it gives back is
{
    struct keep_card *const c = p->card;
    for (uint32_t k = 0; k < w->n; k += ONCE) if (!c->write(c->with, w->at + k, w->data + k * SECTOR, w->n - k < ONCE ? w->n - k : ONCE) && w->step < MBR) return false;
    return (flush(c->with) || w->step >= MBR) && same(p, w);
}

bool card_mend(struct card_plan *p, bool (*flush)(void *with))
{
    const struct card_write old = { p->broken->step, p->broken->at, 1, p->broken->step == MBR ? p->old_mbr : p->old_root };
    for (int i = 0; i < 5; i++) if (try_write(p, &old, flush)) return p->broken = NULL, true;
    return false;
}

const char *card_do(struct card_plan *p, const struct card_wish *wish, bool (*flush)(void *with), void (*tell)(const char *done))
{
    static const char *const done[] = { "", "1 the new files lie on the card", "2 their chains", "3 the place to keep a system is empty", "4 the partition for it", "5 the switch: kernel8.img is the new loader" };
    bool checked = false;
    for (int i = 0; i < p->n; i++) {
        const struct card_write *const w = &p->write[i];
        if (w->step >= MBR && !checked) {                      // the last moment in which nothing has happened yet
            for (int k = 0; k < i; k++) if (!same(p, &p->write[k])) NO("what was written reads back as something else");
            const char *const wrong = old_files(p, wish, "an old file is not what it was");
            if (wrong) return wrong;
            checked = true;
        }
        p->wrote = true;
        bool good = try_write(p, w, flush);
        if (!good && w->step >= MBR) {                         // while this system runs, the sector can still be mended: the new one, a few times, then the old one
            for (int k = 0; k < 5 && !good; k++) good = try_write(p, w, flush);
            if (!good) { p->broken = w; if (!card_mend(p, flush)) NO("a sector that the start needs is damaged"); }
        }
        if (!good) NO("the card does not take what is written, or gives back something else. The old state is there, and the card starts");
        if (i + 1 == p->n || p->write[i + 1].step != w->step) tell(w->step == SWITCH && wish->once ? "5 kernel8.new and tryboot.txt are there. kernel8.img is as before" : w->step == SWITCH && p->has_loader ? "5 the new lines in the root" : done[w->step]);
    }
    return p->n ? old_files(p, wish, "an old file is not what it was") : NULL;
}
