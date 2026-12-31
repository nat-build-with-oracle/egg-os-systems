// See card-work.h
#include "card-work.h"
#include "card.c"
#include "plan.h"
#include "text.h"

static uint8_t *was;                                           // the first partition, up to the end of the last cluster that somebody has, as it was before the first write
static uint32_t was_n;
static uint8_t *some_more;                                     // ONCE sectors. From the heap, like the rest: a program on Circle has 2 MB for itself, and the new loader is in it

// All writes go through here. Another card in the slot? The driver finds that out with the first thing it asks, and says no; then it makes friends with the new one. So a question goes
// before each write, and what is written is only ever for the card that was planned for
static struct { struct keep_card *card; const struct card_hands *hands; uint32_t id[4]; bool other; } to;
static bool its_read(void *with, uint32_t at, void *data, uint32_t n) { return to.card->read(to.card->with, at, data, n); }
static bool its_write(void *with, uint32_t at, const void *data, uint32_t n)
{
    static uint8_t one[SECTOR];
    uint32_t is[4];
    if (!to.card->read(to.card->with, 0, one, 1)) return false;
    to.hands->whose(to.card->with, is);
    if ((to.other = memcmp(is, to.id, sizeof is))) return false;
    return to.card->write(to.card->with, at, data, n);
}

static const char *remember(struct card_plan *p)
{
    uint32_t last = 1;
    for (uint32_t c = 2; c < v.end; c++) if (next(c)) last = c;
    was_n = place(last + 1) - CARD_PART;
    free(was);
    if (!(was = malloc(was_n * SECTOR)) || (!some_more && !(some_more = malloc(ONCE * SECTOR)))) NO("no memory");
    uint8_t *const again = some_more;
    READ(CARD_PART, was, was_n);
    for (uint32_t i = 0, n; i < was_n; i += n) {
        READ(CARD_PART + i, again, n = was_n - i < ONCE ? was_n - i : ONCE);
        if (memcmp(again, was + i * SECTOR, n * SECTOR)) NO("the card does not read the same twice");
    }
    const struct card_write *const sw = &p->write[p->n - 1];
    uint8_t *const one = some_more;
    READ(0, one, 1);
    if (memcmp(one, p->old_mbr, SECTOR) || (sw->step == SWITCH && memcmp(was + (sw->at - CARD_PART) * SECTOR, p->old_root, SECTOR))) NO("this is another card than the one of the list");
    return NULL;
}

static const uint8_t *planned(const struct card_plan *p, uint32_t at)           // what the plan has for this sector
{
    for (int i = 0; i < p->n; i++) if (at >= p->write[i].at && at - p->write[i].at < p->write[i].n) return p->write[i].data + (at - p->write[i].at) * SECTOR;
    return NULL;
}

// One round over all that the start needs, and what is wrong gets written. switched: the new lines stand in the root. true: nothing was wrong, all of it was read
static bool round_of(struct card_plan *p, bool (*flush)(void *with), bool *danger, bool *new_now)
{
    static uint8_t one[SECTOR];
    uint8_t *const is = some_more;
    const struct card_write *const last = &p->write[p->n - 1];                    // the switch. Every plan ends with it, but one that only makes the partition
    const uint8_t *const new_root = last->step == SWITCH ? last->data : NULL;
    bool good = true, switched = !new_root;
    *danger = true, *new_now = false;
    if (new_root) {                                            // without this answer nobody knows what belongs on the card, and nothing gets written
        if (!rd(p->card, last->at, one, 1)) return false;
        switched = !memcmp(one, new_root, SECTOR);
    }
    *danger = false, *new_now = switched;
    const uint8_t *const new_first = planned(p, 0);
    if (!rd(p->card, 0, one, 1) || (memcmp(one, p->old_mbr, SECTOR) && (!new_first || memcmp(one, new_first, SECTOR)))) good = false, *danger = true, p->card->write(p->card->with, 0, p->old_mbr, 1);
    for (uint32_t i = 0, n; i < was_n; i += n) {
        n = was_n - i < ONCE ? was_n - i : ONCE;
        const bool answers = rd(p->card, CARD_PART + i, is, n);
        for (uint32_t k = 0; k < n; k++) {
            const uint8_t *const plan = switched ? planned(p, CARD_PART + i + k) : NULL, *const want = plan ? plan : was + (i + k) * SECTOR;
            if ((answers || rd(p->card, CARD_PART + i + k, is + k * SECTOR, 1)) && !memcmp(is + k * SECTOR, want, SECTOR)) continue;
            // Free room, or a sector of a table that has nothing in it: it goes back as well, but nobody misses it at a start
            good = false, *danger |= !planned(p, CARD_PART + i + k) || CARD_PART + i + k == last->at || switched;
            p->card->write(p->card->with, CARD_PART + i + k, want, 1);
        }
    }
    // What the plan has put behind all of that. Without the switch nobody asks for it
    for (int w = 0; w < p->n && switched; w++)
        for (uint32_t k = 0; k < p->write[w].n; k++) {
            const uint32_t at = p->write[w].at + k;
            if (at < CARD_PART + was_n || p->write[w].step >= EMPTY) continue;
            if (rd(p->card, at, one, 1) && !memcmp(one, p->write[w].data + k * SECTOR, SECTOR)) continue;
            good = false, *danger = true, p->card->write(p->card->with, at, p->write[w].data + k * SECTOR, 1);
        }
    if (!good) flush(p->card->with);
    return good;
}

const char *card_work(struct card_plan *p, const struct card_wish *wish, const struct card_hands *hands)
{
    if (!p->n) return NULL;
    static struct keep_card its = { 0, its_read, its_write, 0 };
    to.card = p->card, to.hands = hands, to.other = false;
    hands->whose(p->card->with, to.id);
    const char *wrong = remember(p);
    if (wrong) return wrong;
    p->card = &its;
    wrong = card_do(p, wish, hands->flush, hands->tell);
    if (!p->wrote) return p->card = to.card, wrong;
    bool danger, new_now;
    for (int i = 0; !round_of(p, hands->flush, &danger, &new_now); i++) {
        if (to.other) hands->tell("THIS IS ANOTHER CARD. Nothing gets written on it. DO NOT RESTART: the first one has to come back");
        else if (!i || danger) hands->tell(danger ? "DO NOT RESTART AND DO NOT PULL THE PLUG: a sector that the start needs is damaged. It gets written until it holds" : "what was begun goes back");
        if (i) hands->wait(danger);
    }
    p->broken = NULL, p->card = to.card;
    memset(was, 0, was_n * SECTOR), free(was), was = NULL;     // boot.txt was in it
    return wrong ? wrong : new_now ? NULL : "the new state did not hold. The old one is there again";
}

const char *card_line(const struct card_plan *p, int i, char *to, size_t size)
{
    static const char *const what[] = { "", "new file", "chains", "empty", "MBR", "root, the switch" };
    text(to, size, "write %d: sector %u, %u long: %s", i + 1, (unsigned)p->write[i].at, (unsigned)p->write[i].n, what[p->write[i].step]);
    return to;
}

// ---- the orders

static const char head[] = "net-boot-pi upgrade 1\ndo ";
bool card_is_order(const char *in, size_t n) { return n >= sizeof head - 1 && !memcmp(in, head, sizeof head - 1); }

const char *card_order_read(struct order *o, struct card_order *c, const char *in, size_t n)
{
    static const char foreign[] = "this is no order for a card", known[] = "net-boot-pi order 1\ndo reboot";
    char same[ORDER_LONGEST + sizeof known];
    if (!card_is_order(in, n) || n > ORDER_LONGEST) return foreign;
    const char *at = in + sizeof head - 1, *line = at;
    while (line < in + n && *line != '\n') line++;
    if (line == in + n) return foreign;
    memset(c, 0, sizeof *c);
    const size_t l = (size_t)(line - at);
    if (l == 4 && !memcmp(at, "look", 4)) c->what = LOOK;
    else if (l == 67 && !memcmp(at, "go ", 3) && hex_read(c->sum, 32, at + 3, 64)) c->what = GO;
    else if (l == 68 && !memcmp(at, "try ", 4) && hex_read(c->sum, 32, at + 4, 64)) c->what = TRY;
    else if (l > 5 + 65 && l <= 5 + 5 + 65 && !memcmp(at, "look ", 5) && line[-65] == ' ' && hex_read(c->sum, 32, line - 64, 64)) {
        for (at += 5; at < line - 65; at++) { if (*at < '0' || *at > '9') return foreign; c->port = c->port * 10 + (unsigned)(*at - '0'); }
        if (!c->port || c->port > 65535) return foreign;
        c->what = LOOK, c->claw = true;
    } else return foreign;
    // All behind that line is as in the other orders, so there is one reader for it
    const size_t rest = n - (size_t)(line - in);
    memcpy(same, known, sizeof known - 1), memcpy(same + sizeof known - 1, line, rest);
    const char *const wrong = order_read(o, same, sizeof known - 1 + rest);
    if (!wrong) o->is_signed = o->is_signed + (size_t)(line - in) - (sizeof known - 1);           // the signature is for what came
    return wrong;
}
