// See door.h. It is C, and C++ as well: a system may include it in one of its own files
#include "door.h"
#include <string.h>

static uint32_t door_sum(const void *from, size_t n)           // FNV-1a: against damage, not against people
{
    uint32_t s = 2166136261u;
    for (size_t i = 0; i < n; i++) s = (s ^ ((const uint8_t *)from)[i]) * 16777619u;
    return s;
}

// ---- the card

static uint32_t little(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool keep_find(struct keep_card *c, uint64_t card_sectors)
{
    uint32_t aligned[SECTOR / 4];
    const uint8_t *mbr = (const uint8_t *)aligned;
    uint32_t found = 0;
    c->first = 0;
    if (!c->read(c->with, 0, aligned, 1) || mbr[510] != 0x55 || mbr[511] != 0xaa) return false;
    for (int i = 0; i < 4; i++) {
        const uint8_t *p = mbr + 446 + 16 * i;
        const uint32_t from = little(p + 8), n = little(p + 12);
        if (p[4] != KEEP_TYPE) continue;
        if (found || from < 2048 || n < KEEP_SECTORS || (uint64_t)from + n > card_sectors) return false;                // two of them, or a card that is too small
        found = from;
    }
    for (int i = 0; found && i < 4; i++) {                     // and no other one lies on it
        const uint8_t *p = mbr + 446 + 16 * i;
        const uint32_t from = little(p + 8), n = little(p + 12);
        if (p[4] && p[4] != KEEP_TYPE && from < (uint64_t)found + KEEP_SECTORS && (uint64_t)from + n > found) return false;
    }
    c->first = found;
    return found;
}

static bool inside(const struct keep_card *c, uint32_t sector, uint32_t n) { return c->first && n <= KEEP_SECTORS && sector <= KEEP_SECTORS - n; }
bool keep_read(const struct keep_card *c, uint32_t sector, void *to, uint32_t n) { return inside(c, sector, n) && c->read(c->with, c->first + sector, to, n); }
bool keep_write(const struct keep_card *c, uint32_t sector, const void *from, uint32_t n) { return inside(c, sector, n) && c->write(c->with, c->first + sector, from, n); }

union mark_sector {
    struct { char what[8]; struct keep_mark mark; uint32_t sum; } is;
    uint32_t all[SECTOR / 4];
};
static const uint32_t mark_place[2] = { MARK_AT, MARK_AGAIN };

static bool mark_get(const struct keep_card *c, int i, struct keep_mark *m)
{
    union mark_sector s;
    if (!keep_read(c, mark_place[i], &s, 1) || memcmp(s.is.what, "NETKEEP", 8) || s.is.sum != door_sum(&s, offsetof(union mark_sector, is.sum))) return false;
    *m = s.is.mark;
    return true;
}

static bool mark_put(const struct keep_card *c, int i, const struct keep_mark *m)
{
    union mark_sector s, back;
    memset(&s, 0, sizeof s);
    memcpy(s.is.what, "NETKEEP", 8);
    s.is.mark = *m;
    s.is.sum = door_sum(&s, offsetof(union mark_sector, is.sum));
    return keep_write(c, mark_place[i], &s, 1) && keep_read(c, mark_place[i], &back, 1) && !memcmp(&s, &back, sizeof s);
}

// The newer one of the two counts. older: where the next one belongs
static bool mark_both(const struct keep_card *c, struct keep_mark *m, int *older)
{
    struct keep_mark both[2];
    bool there[2];
    for (int i = 0; i < 2; i++) there[i] = mark_get(c, i, &both[i]);
    if (!there[0] && !there[1]) return false;
    const int newer = !there[0] || (there[1] && both[1].times > both[0].times);
    *m = both[newer];
    *older = !newer;
    return true;
}

bool keep_mark_read(const struct keep_card *c, struct keep_mark *m)
{
    int older;
    return mark_both(c, m, &older);
}

bool keep_mark_new(const struct keep_card *c, const uint8_t id[8])
{
    struct keep_mark m;
    memset(&m, 0, sizeof m);
    memcpy(m.id, id, sizeof m.id);
    m.times = 1;
    if (!mark_put(c, 0, &m)) return false;
    m.times = 2;
    return mark_put(c, 1, &m);
}

bool keep_forget(const struct keep_card *c, uint32_t number)
{
    struct keep_mark m;
    int older;
    if (!mark_both(c, &m, &older)) return false;
    if (m.forgotten >= number) return true;
    m.forgotten = number;
    m.times++;
    return mark_put(c, older, &m);
}

// ---- the note

void note_close(struct note *n)
{
    memcpy(n->what, "NETNOTE", 8);
    n->check = door_sum(n, offsetof(struct note, check));
}

bool note_good(const struct note *n)
{
    return !memcmp(n->what, "NETNOTE", 8) && n->check == door_sum(n, offsetof(struct note, check)) && !n->system[sizeof n->system - 1] && !n->version[sizeof n->version - 1];
}

// ---- the orders. One form only, to the byte:  net-boot-pi order 1 / do WHAT / to ADDRESS / number HEX / signature HEX, a line each

static bool skip(const char **at, const char *end, const char *what)
{
    const size_t n = strlen(what);
    if ((size_t)(end - *at) < n || memcmp(*at, what, n)) return false;
    *at += n;
    return true;
}

static bool hex_line(const char **at, const char *end, uint8_t *to, size_t n)       // small letters, then the end of the line
{
    if ((size_t)(end - *at) < 2 * n + 1) return false;
    for (size_t i = 0; i < 2 * n; i++) {
        const char c = *(*at)++;
        const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        to[i / 2] = (uint8_t)(to[i / 2] << 4 | v);
    }
    return *(*at)++ == '\n';
}

static bool address_line(const char **at, const char *end, uint8_t to[4])
{
    for (int i = 0; i < 4; i++) {
        unsigned v = 0, digits = 0;
        for (; *at < end && **at >= '0' && **at <= '9' && digits < 3; digits++) v = v * 10 + (unsigned)(*(*at)++ - '0');
        if (!digits || v > 255 || *at == end || *(*at)++ != (i < 3 ? '.' : '\n')) return false;
        to[i] = (uint8_t)v;
    }
    return true;
}

const char *order_read(struct order *o, const char *text, size_t n)
{
    static const char foreign[] = "this is no order for net-boot-pi";
    const char *at = text, *const end = text + n;
    memset(o, 0, sizeof *o);
    if (n > ORDER_LONGEST || !skip(&at, end, "net-boot-pi order 1\ndo ")) return foreign;
    if (skip(&at, end, "status\n")) return at == end ? NULL : foreign;
    if (skip(&at, end, "reboot\n")) o->what = REBOOT;
    else if (skip(&at, end, "factory-reset\n")) o->what = FACTORY_RESET;
    else return "nobody here knows this order";
    if (!skip(&at, end, "to ") || !address_line(&at, end, o->to) || !skip(&at, end, "number ") || !hex_line(&at, end, o->number, sizeof o->number)) return foreign;
    o->is_signed = (size_t)(at - text);
    if (at == end) return "it is not signed";
    return skip(&at, end, "signature ") && hex_line(&at, end, o->signature, sizeof o->signature) && at == end ? NULL : foreign;
}

enum { COUNTS = 30000 };                                       // ms

void number_out(struct numbers *all, const uint8_t number[NUMBER], uint32_t now)
{
    const unsigned i = all->next++ % (sizeof all->all / sizeof *all->all);
    memcpy(all->all[i].number, number, NUMBER);
    all->all[i].since = now;
    all->all[i].out = true;
}

bool number_known(const struct numbers *all, const uint8_t number[NUMBER], uint32_t now)
{
    for (size_t i = 0; i < sizeof all->all / sizeof *all->all; i++)
        if (all->all[i].out && !memcmp(all->all[i].number, number, NUMBER)) return now - all->all[i].since < COUNTS;
    return false;
}

void number_used(struct numbers *all, const uint8_t number[NUMBER])
{
    for (size_t i = 0; i < sizeof all->all / sizeof *all->all; i++)
        if (!memcmp(all->all[i].number, number, NUMBER)) all->all[i].out = false;
}
