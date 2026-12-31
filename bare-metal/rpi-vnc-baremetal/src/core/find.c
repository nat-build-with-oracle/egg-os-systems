// Names on the local network: multicast DNS (RFC 6762) and the services announced with it (RFC 6763). Three things are to ask:
// which VNC servers are there (PTR), on which computer and port is each (SRV), and what is the address of that computer (A)?
#include "core.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { A = 1, PTR = 12, SRV = 33 };
enum { NAME = 256, SERVERS = 16, ENTRIES = 2 * SERVERS, ADDRESSES = 8 };       // entries: for each server and for its computer

// All names here are as in a packet: each label (the part between two dots) after its length, and a 0 at the end. So a dot,
// a space or whatever else is in a label is nothing special.
static const uint8_t service[] = "\4_rfb\4_tcp\5local";

struct address { uint8_t ip[4]; int rank; };
struct entry {                                                 // what we know about one name; an empty name: the entry is free
    uint8_t name[NAME], host[NAME];                            // host, port: from its SRV record; an empty host: there was none
    int port, addresses;
    bool server;                                               // it was announced, or it is the one computer we look for
    struct address address[ADDRESSES];                         // the best one first
};
struct finder {
    bool all;                                                  // all servers, and not one computer
    unsigned heard;                                            // how many answers
    char wanted[128];                                          // the server that always gets a place, as people write it; or empty
    struct entry entry[ENTRIES];
};

// ---- names

static size_t length(const uint8_t *name)                      // with the 0 at the end
{
    size_t n = 0;
    while (name[n]) n += 1 + name[n];
    return n + 1;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c; }

static bool same(const uint8_t *a, const uint8_t *b)
{
    for (; *a == *b; a += 1 + *a, b += 1 + *b) {
        if (!*a) return true;
        for (int i = 1; i <= *a; i++)
            if (lower(a[i]) != lower(b[i])) return false;
    }
    return false;
}

static size_t service_at(const uint8_t *name)                  // where the service begins in the name of a server; 0: another one
{
    size_t at = 0, all = length(name);
    while (at + sizeof service < all) at += 1 + name[at];
    return at && same(name + at, service) ? at : 0;
}

static void write_name(uint8_t name[NAME], const char *text)   // empty when the text cannot be a name
{
    size_t n = 0;
    while (*text) {
        const char *dot = strchr(text, '.');
        size_t label = dot ? (size_t)(dot - text) : strlen(text);
        if (!label || label > 63 || n + 1 + label + 1 > NAME) {
            n = 0;
            break;
        }
        name[n] = label;
        memcpy(name + n + 1, text, label);
        n += 1 + label;
        text += label + (dot != NULL);
    }
    name[n] = 0;
}

static int character(const uint8_t *s, size_t left, size_t *bytes)     // the one of UTF-8 that begins here; -1, 1 byte: none does
{
    static const int least[] = { 0, 0, 0x80, 0x800, 0x10000 };
    size_t n = *s < 0x80 ? 1 : *s < 0xc2 ? 0 : *s < 0xe0 ? 2 : *s < 0xf0 ? 3 : *s < 0xf5 ? 4 : 0;
    int c = n == 1 ? *s : *s & (0x7f >> n);
    *bytes = 1;
    if (!n || n > left) return -1;
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) return -1;
        c = c << 6 | (s[i] & 0x3f);
    }
    if (c < least[n] || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) return -1;
    *bytes = n;
    return c;
}

// The first n bytes of a name for people: dots between the labels, "?" for control characters and for what is not UTF-8
static void readable(char *to, size_t size, const uint8_t *name, size_t n)
{
    uint8_t all[NAME];
    memcpy(all, name, n);
    for (size_t at = 0; at < n; at += 1 + name[at]) all[at] = '.';
    size_t k = 0;
    for (size_t at = 1, bytes; at < n; at += bytes) {
        int c = character(all + at, n - at, &bytes);
        bool good = c >= ' ' && (c < 0x7f || c > 0x9f);
        if (k + (good ? bytes : 1) >= size) break;
        if (good) memcpy(to + k, all + at, bytes);
        else to[k] = '?';
        k += good ? bytes : 1;
    }
    to[k] = 0;
}

static int letter(const char **s)                              // the next one of a text, as find_same_name() sees it; 0: the end
{
    if (!strncmp(*s, "\u2019", 3)) {
        *s += 3;
        return '\'';
    }
    int c = lower((unsigned char)**s);
    if (c) ++*s;
    return c;
}

bool find_same_name(const char *a, const char *b)
{
    for (;;) {
        int c = letter(&a);
        if (c != letter(&b)) return false;
        if (!c) return true;
    }
}

// ---- what we know

static int look(const struct finder *f, const uint8_t *name)   // which entry has this name, or -1. The empty name: a free one
{
    for (int i = 0; i < ENTRIES; i++)
        if (same(f->entry[i].name, name)) return i;
    return -1;
}

static bool needed(const struct finder *f, const uint8_t *name)         // it is a server, or the computer of one
{
    for (int i = 0; i < ENTRIES; i++)
        if (f->entry[i].server && (same(f->entry[i].name, name) || same(f->entry[i].host, name))) return true;
    return false;
}

// The entry of a name, or NULL. A new name gets a free one if there is ROOM, and when it is NEEDED also the one of a name that
// nobody needs. (Those are kept because an address may come before its server.) There are enough entries for all that are needed.
enum place { KNOWN, ROOM, NEEDED };
static struct entry *entry_for(struct finder *f, const uint8_t *name, enum place place)
{
    int i = look(f, name);
    if (i >= 0) return &f->entry[i];
    if (place == KNOWN) return NULL;
    i = look(f, (const uint8_t *)"");
    for (int k = 0; i < 0 && place == NEEDED && k < ENTRIES; k++)
        if (!needed(f, f->entry[k].name)) i = k;
    if (i < 0) return NULL;
    memset(&f->entry[i], 0, sizeof f->entry[i]);
    memcpy(f->entry[i].name, name, length(name));
    return &f->entry[i];
}

static const uint8_t *address_of(const struct finder *f, const struct entry *server)     // NULL: not known yet
{
    int i = *server->host ? look(f, server->host) : -1;
    return i >= 0 && f->entry[i].addresses ? f->entry[i].address[0].ip : NULL;
}

// ---- the three kinds of answers. A goodbye takes back what was said before

static bool is_wanted(const struct finder *f, const uint8_t *name)
{
    struct found one;                                          // its name is cut here as it will be in the result
    readable(one.name, sizeof one.name, name, service_at(name));
    return *f->wanted && find_same_name(one.name, f->wanted);
}

static bool make_room(struct finder *f)                        // for the server that is wanted: another one goes
{
    for (int i = 0; i < ENTRIES; i++) {
        struct entry *e = &f->entry[i];
        if (!e->server || is_wanted(f, e->name)) continue;
        memset(e, 0, sizeof *e);
        return true;
    }
    return false;
}

static void take_server(struct finder *f, const uint8_t *name, bool goodbye)
{
    struct entry *e = entry_for(f, name, KNOWN);
    int servers = 0;
    for (int i = 0; i < ENTRIES; i++) servers += f->entry[i].server;
    if (goodbye) {
        if (e) memset(e, 0, sizeof *e);
    } else if (!(e && e->server) && (servers < SERVERS || (is_wanted(f, name) && make_room(f)))) {
        e = entry_for(f, name, NEEDED);
        if (e) e->server = true;
    }
}

static void take_host(struct finder *f, const uint8_t *name, const uint8_t *host, int port, bool goodbye)
{
    struct entry *e = entry_for(f, name, goodbye ? KNOWN : ROOM);
    if (!e) return;
    if (!goodbye) {
        e->port = port;
        memcpy(e->host, host, length(host));
    } else if (e->port == port && same(e->host, host)) {       // and not one to an older port
        e->port = 0;
        *e->host = 0;
    }
}

static void take_address(struct entry *e, const uint8_t ip[4], int rank)       // of equals the first stays first; 0: a goodbye
{
    struct address *a = e->address, one = { .rank = rank };
    memcpy(one.ip, ip, 4);
    int i = 0;
    while (i < e->addresses && memcmp(a[i].ip, ip, 4)) i++;
    if (i < e->addresses) {
        if (rank && rank <= a[i].rank) return;
        e->addresses--;
        memmove(&a[i], &a[i + 1], (e->addresses - i) * sizeof *a);
    }
    for (i = e->addresses; i > 0 && a[i - 1].rank < rank; i--) {}
    if (!rank || i == ADDRESSES) return;
    if (e->addresses < ADDRESSES) e->addresses++;
    memmove(&a[i + 1], &a[i], (e->addresses - 1 - i) * sizeof *a);
    a[i] = one;
}

// ---- packets

static int word(const uint8_t *p) { return p[0] << 8 | p[1]; }

static size_t skip_name(const uint8_t *p, size_t size, size_t at)       // where it ends; behind the packet when it makes no sense
{
    for (; at < size && p[at] < 64; at += 1 + p[at])
        if (!p[at]) return at + 1;
    return at < size && p[at] >= 0xc0 ? at + 2 : size + 1;
}

// The rest of a name may stand further up in the packet, where it was used before. Never further down: so this comes to an end
static bool read_name(const uint8_t *p, size_t size, size_t at, uint8_t name[NAME])
{
    size_t n = 0, before = at;
    int jumps = 0;
    while (at < size) {
        size_t label = p[at];
        if (label >= 0xc0) {
            if (at + 1 >= size) return false;
            at = (label & 0x3f) << 8 | p[at + 1];
            if (at >= before || ++jumps > 16) return false;
            before = at;
            continue;
        }
        if (label > 63 || label >= size - at || n + 1 + label > NAME) return false;
        memcpy(name + n, p + at, 1 + label);
        n += 1 + label;
        at += 1 + label;
        if (!label) return true;
    }
    return false;
}

static void take_records(struct finder *f, int type, const uint8_t *p, size_t size, const uint8_t from[4])
{
    int questions = word(p + 4), records = word(p + 6) + word(p + 8) + word(p + 10);
    size_t at = 12, end;
    while (questions-- && at < size) at = skip_name(p, size, at) + 4;
    for (; records > 0; records--, at = end) {
        size_t head = skip_name(p, size, at), data = head + 10;         // type, class, time to live, length of the data
        if (data > size) return;
        end = data + word(p + head + 8);
        if (end > size) return;
        uint8_t name[NAME], other[NAME];
        if (word(p + head) != type || (word(p + head + 2) & 0x7fff) != 1 || !read_name(p, size, at, name) || !*name) continue;
        bool goodbye = !word(p + head + 4) && !word(p + head + 6);
        if (type == PTR) {
            if (same(name, service) && read_name(p, end, data, other) && service_at(other)) take_server(f, other, goodbye);
        } else if (type == SRV) {
            if (service_at(name) && end - data > 6 && read_name(p, end, data + 6, other))
                take_host(f, name, other, word(p + data + 4), goodbye);
        } else if (end - data == 4) {
            struct entry *e = entry_for(f, name, goodbye ? KNOWN : needed(f, name) ? NEEDED : ROOM);
            bool made_up = p[data] == 169 && p[data + 1] == 254;        // by the computer itself: there was no DHCP
            if (e) take_address(e, p + data, goodbye ? 0 : !memcmp(p + data, from, 4) ? 3 : made_up ? 1 : 2);
        }
    }
}

static bool ask(uint8_t *packet, size_t *end, size_t size, const uint8_t *name, int type)       // false: there is no room for it
{
    size_t n = length(name);
    for (size_t at = 12; at < *end; at += length(packet + at) + 4)
        if (same(packet + at, name)) return true;              // two servers on one computer
    if (*end + n + 4 > size) return false;
    memcpy(packet + *end, name, n);
    memcpy(packet + *end + n, (uint8_t[]){ 0, type, 0, 1 }, 4);
    *end += n + 4;
    packet[5]++;
    return true;
}

static bool ask_all(const struct finder *f, int first, uint8_t *packet, size_t *end, size_t size)       // false: not all fits
{
    memset(packet, 0, 12);
    *end = 12;
    bool fits = !f->all || ask(packet, end, size, service, PTR);
    for (int i = 0; i < ENTRIES; i++) {
        const struct entry *e = &f->entry[(first + i) % ENTRIES];
        if (!e->server) continue;
        if (!*e->host) fits &= ask(packet, end, size, e->name, SRV);
        else if (!address_of(f, e)) fits &= ask(packet, end, size, e->host, A);
    }
    return fits;
}

// ---- for the program around it

struct finder *find_new(const char *host, const char *name)
{
    struct finder *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->all = !host;
    if (name) text(f->wanted, sizeof f->wanted, "%s", name);
    if (host) {                                                // like a server that runs on the computer with its own name
        write_name(f->entry[0].name, host);
        write_name(f->entry[0].host, host);
        f->entry[0].server = *f->entry[0].name;
    }
    return f;
}

void find_free(struct finder *f)
{
    free(f);
}

size_t find_question(const struct finder *f, uint8_t *packet, size_t size)
{
    // Avahi repeats the questions in its answer of at most 512 bytes, and sends nonsense when they do not fit. So we ask for no
    // more at once than the longest name needs, and when that is not all, we begin somewhere else after each answer.
    size_t end;
    if (size > 12 + NAME + 4) size = 12 + NAME + 4;
    if (size < 12) return 0;
    if (!ask_all(f, 0, packet, &end, size)) ask_all(f, f->heard % ENTRIES, packet, &end, size);
    return packet[5] ? end : 0;
}

void find_answer(struct finder *f, const uint8_t *packet, size_t n, const uint8_t from[4])
{
    if (n < 12 || (packet[2] & 0xf8) != 0x80 || packet[3] & 0x0f) return;      // a question, another kind of packet, or an error
    f->heard++;
    if (f->all) {                                              // in our order, not in theirs: each kind names the next one
        take_records(f, PTR, packet, n, from);
        take_records(f, SRV, packet, n, from);
    }
    take_records(f, A, packet, n, from);
}

int find_result(const struct finder *f, struct found *list, int max)
{
    int count = 0;
    for (int i = 0; i < ENTRIES; i++) {
        const struct entry *e = &f->entry[i];
        const uint8_t *ip = address_of(f, e);
        if (!e->server || !ip || (f->all && !e->port)) continue;        // port 0: a name without a server (RFC 6763, 8)
        struct found one = { .port = e->port };
        memcpy(one.address, ip, 4);
        readable(one.name, sizeof one.name, e->name, f->all ? service_at(e->name) : length(e->name) - 1);
        int at = count;
        while (at > 0 && strcasecmp(one.name, list[at - 1].name) < 0) at--;
        if (at >= max) continue;
        if (count < max) count++;
        memmove(&list[at + 1], &list[at], (count - 1 - at) * sizeof *list);
        list[at] = one;
    }
    return count;
}
