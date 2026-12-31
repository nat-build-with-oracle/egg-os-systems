#include "kept.h"
#include "sha256.h"
#include <string.h>

struct head { char what[8]; uint8_t id[8]; uint32_t number, n; char paper[PLAN_LONGEST]; uint8_t sum[32]; };
_Static_assert(SLOT_FIRST + SLOTS * SLOT_ALL <= KEEP_SECTORS, "the slots fit into the partition");
enum { HEAD = (sizeof(struct head) + SECTOR - 1) / SECTOR };
static union { struct head is; uint32_t all[HEAD * SECTOR / 4]; } head;
static uint32_t part[AT_ONCE * SECTOR / 4];

static uint32_t slot_at(int slot) { return SLOT_FIRST + (uint32_t)slot * SLOT_ALL; }
static uint32_t sectors(uint32_t bytes) { return (bytes + SECTOR - 1) / SECTOR; }

static void head_sum(uint8_t sum[32])
{
    struct sha256 s;
    sha256_begin(&s);
    sha256_more(&s, &head.is, offsetof(struct head, sum));
    sha256_end(&s, sum);
}

void kept_look(struct keeper *k)
{
    uint8_t sum[32];
    k->marked = keep_mark_read(&k->card, &k->mark);
    k->newest = k->marked ? k->mark.forgotten : 0;
    for (int i = 0; i < SLOTS; i++) {
        struct slot *s = &k->slot[i];
        s->number = 0;
        if (!k->marked || !keep_read(&k->card, slot_at(i), &head, HEAD) || memcmp(head.is.what, "NETSLOT", 8) || memcmp(head.is.id, k->mark.id, sizeof head.is.id)) continue;
        head_sum(sum);
        if (memcmp(sum, head.is.sum, sizeof sum) || !head.is.number || head.is.n > sizeof head.is.paper) continue;
        if (head.is.number > k->newest) k->newest = head.is.number;
        if (head.is.number <= k->mark.forgotten || plan_read(&s->plan, head.is.paper, head.is.n) || !kept_fits(&s->plan)) continue;
        memcpy(s->paper, head.is.paper, sizeof s->paper);
        s->n = head.is.n;
        s->number = head.is.number;
    }
}

int kept_next(const struct keeper *k, int after)
{
    int best = -1;
    for (int i = 0; i < SLOTS; i++)
        if (k->slot[i].number && (after < 0 || k->slot[i].number < k->slot[after].number) && (best < 0 || k->slot[i].number > k->slot[best].number)) best = i;
    return best;
}

static uint32_t all_sectors(const struct plan *p)
{
    uint32_t all = 0;
    for (int i = 0; i < PIECES; i++) all += sectors(p->piece[i].size);        // plan.c lets none be longer than 200 MB
    return all;
}
bool kept_fits(const struct plan *p) { return all_sectors(p) <= SLOT_ROOM; }

const char *kept_read(const struct keeper *k, int slot, char *const to[PIECES], kept_tell *tell)
{
    const struct plan *p = &k->slot[slot].plan;
    const uint32_t all = all_sectors(p);
    uint32_t at = slot_at(slot) + SLOT_FIRST, done = 0;
    for (int i = 0; i < PIECES; i++) {
        struct sha256 s;
        uint8_t sum[32];
        sha256_begin(&s);
        for (uint32_t got = 0, size = p->piece[i].size; got < size; ) {
            const uint32_t some = sectors(size - got) < AT_ONCE ? sectors(size - got) : AT_ONCE, bytes = size - got < some * SECTOR ? size - got : some * SECTOR;
            if (!keep_read(&k->card, at, to[i] + got, some)) return "the card does not answer";
            sha256_more(&s, to[i] + got, bytes);
            got += bytes, at += some, done += some;
            tell((int)(100ull * done / all));
        }
        sha256_end(&s, sum);
        if (p->piece[i].size && memcmp(sum, p->piece[i].sum, sizeof sum)) return "it is damaged (SHA-256)";
    }
    return NULL;
}

static const char *same(const struct keeper *k, uint32_t at, const struct plan *p, const char *const from[PIECES], kept_tell *tell, int since, int until)
{
    const uint32_t all = all_sectors(p);
    uint32_t done = 0;
    for (int i = 0; i < PIECES; i++)
        for (uint32_t got = 0, size = p->piece[i].size; got < size; ) {
            const uint32_t some = sectors(size - got) < AT_ONCE ? sectors(size - got) : AT_ONCE, bytes = size - got < some * SECTOR ? size - got : some * SECTOR;
            if (!keep_read(&k->card, at, part, some)) return "the card does not answer";
            if (memcmp(part, from[i] + got, bytes)) return "the card gives back something else than what was written";
            got += bytes, at += some, done += some;
            tell(since + (int)((uint64_t)(until - since) * done / all));
        }
    return NULL;
}

// The order is what counts here: whatever moment the power goes off, the slot that was in use is whole, and the other one has no head, or a whole system
const char *kept_write(struct keeper *k, const char *paper, size_t n, const struct plan *p, const char *const from[PIECES], const uint8_t fresh_id[8], kept_tell *tell)
{
    static const char silent[] = "the card does not take it";
    if (!k->card.first) return "the card has no place for it";
    if (n > PLAN_LONGEST || !kept_fits(p)) return "it is larger than 128 MB";
    const int now = kept_next(k, -1);
    if (now >= 0 && k->slot[now].n == n && !memcmp(k->slot[now].paper, paper, n) && !same(k, slot_at(now) + SLOT_FIRST, p, from, tell, 0, 100)) return NULL;      // it is there already
    if (!k->marked) {
        if (!keep_mark_new(&k->card, fresh_id)) return silent;
        kept_look(k);
        if (!k->marked) return silent;
    }
    const int slot = now == 0;                                 // the other one
    const uint32_t place = slot_at(slot), all = all_sectors(p);
    k->slot[slot].number = 0;
    memset(&head, 0, sizeof head);
    if (!keep_write(&k->card, place, &head, HEAD)) return silent;
    uint32_t at = place + SLOT_FIRST, done = 0;
    for (int i = 0; i < PIECES; i++)
        for (uint32_t got = 0, size = p->piece[i].size; got < size; ) {
            const uint32_t some = sectors(size - got) < AT_ONCE ? sectors(size - got) : AT_ONCE, bytes = size - got < some * SECTOR ? size - got : some * SECTOR;
            memset(part, 0, sizeof part);
            memcpy(part, from[i] + got, bytes);
            if (!keep_write(&k->card, at, part, some)) return silent;
            got += bytes, at += some, done += some;
            tell((int)(60ull * done / all));
        }
    const char *wrong = same(k, place + SLOT_FIRST, p, from, tell, 60, 100);
    if (wrong) return wrong;
    memcpy(head.is.what, "NETSLOT", 8);
    memcpy(head.is.id, k->mark.id, sizeof head.is.id);
    head.is.number = k->newest + 1;
    head.is.n = (uint32_t)n;
    memcpy(head.is.paper, paper, n);
    head_sum(head.is.sum);
    if (!keep_write(&k->card, place, &head, HEAD)) return silent;
    kept_look(k);
    return kept_next(k, -1) == slot ? NULL : "the card gives back something else than what was written";
}
