// What a station says and hears in the air: looks for networks, introduces itself to one, and carries the frames. For everybody else the stick looks like the chip
// on the board: wpa_supplicant tells it what to do with the same lines of text, and gets the same answers. So the keys and all of wifi.cpp stay as they are.
// One network, WPA2 with CCMP or open, 2.4 GHz, no 802.11n.
#include "ralink.h"
#include "ralink-reg.h"
#include <circle/net/netqueue.h>
#include <circle/sched/task.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <wlan/bcm4343.h>

namespace {                                                    // these names are ours alone: another class Watch lives in main.cpp

enum { MOST = 32, HEAD = 24 };                                 // networks; bytes of a header of 802.11
enum { DWELL = 110 };                                          // ms at each channel: access points call every 102
enum { SILENT = 10000 };                                       // ms without a call: it is gone
enum { PAUSE = 10000 };                                        // ms at least from one start of the chip to the next
enum { TO_IT = 1, FROM_IT = 2, PROTECTED = 0x40 };             // the second byte of a header
enum { ASSOC = 0x00, ASSOC_ANSWER = 0x10, PROBE = 0x40, PROBE_ANSWER = 0x50, BEACON = 0x80, LEAVES = 0xa0, AUTH = 0xb0, THROWN_OUT = 0xc0, DATA = 0x08 };     // the first one
static const u8 everybody[6] = { 255, 255, 255, 255, 255, 255 };

static unsigned two(const u8 *p) { return p[0] | p[1] << 8; }
static u8 *put_two(u8 *p, unsigned v) { p[0] = (u8)v, p[1] = (u8)(v >> 8); return p + 2; }

struct network { u8 bssid[6]; int channel, dbm, interval, can; char name[33]; int name_n, n; bool told; u8 list[600]; };                   // list: what it says about itself

// One of the pieces in such a list. NULL: it is not there
static const u8 *piece(const u8 *p, int n, int kind)
{
    for (; n >= 2 && n >= 2 + p[1]; n -= 2 + p[1], p += 2 + p[1])
        if (p[0] == kind) return p;
    return NULL;
}

// What wpa_supplicant reads about a network. The form is that of the chip on the board: struct brcmf_escan_result_le in its driver_circle.cpp
struct result {
    u32 all, version;
    u16 id, count;
    struct about {
        u32 version, length;
        u8 bssid[6];
        u16 interval, can;
        u8 name_n, name[32];
        struct { u32 n; u8 rate[16]; } rates;
        u16 channel, atim;
        u8 dtim;
        u16 dbm;
        s8 noise;
        u8 n_cap;
        u32 nbss_cap;
        u8 ctl_ch;
        u32 reserved32;
        u8 flags, reserved[3], basic_mcs[16];
        u16 list_at;
        u32 list_n;
        u16 snr;
    } about;
};

class Stick : public CBcm4343Device
{
public:
    Stick(void) : CBcm4343Device("") { }
    bool begin(void);
    void watch(void);                                          // its own task, all the time
    void heard(const u8 *f, unsigned n, u32 flags, int dbm);

    const CMACAddress *GetMACAddress(void) const override { return &address; }
    boolean IsSendFrameAdvisable(void) override { return !stick_chip || !stick_chip->ready || stick_chip->room(); }
    boolean SendFrame(const void *frame, unsigned n) override;
    boolean ReceiveFrame(void *to, unsigned *n) override;
    boolean IsLinkUp(void) override { return open ? joined : connected && connected(); }
    boolean SetMulticastFilter(const u8 [][MAC_ADDRESS_SIZE]) override { return TRUE; }    // it hears all of them
    void RegisterEventHandler(TBcm4343EventHandler *h, void *c) override { handler = h, context = c; }
    void RegisterConnectedProvider(TBcm4343ConnectedProvider *p) override { connected = p; }
    boolean Control(const char *format, ...) override;
    boolean ReceiveScanResult(void *to, unsigned *n) override;
    const CMACAddress *GetBSSID(void) override { return &its_address; }
    boolean JoinOpenNet(const char *name) override;

private:
    bool order(char *line);
    void scan(const char *name);
    void look_around(Ralink *c);
    bool join(const char *name, const u8 *whom, const u8 *rsn, unsigned rsn_n);
    bool key(int which, const char *text);
    void leave(int reason);
    void lost(ether_event_type_t how);
    bool speak(Ralink *c, int kind, const u8 *to, const u8 *body, unsigned n);
    bool ask(Ralink *c, int kind, int answer, const u8 *body, unsigned n);
    void remember(const u8 *f, unsigned n, int dbm);

    CMACAddress address, its_address;
    CNetQueue came;
    TBcm4343EventHandler *handler = NULL;
    void *context = NULL;
    TBcm4343ConnectedProvider *connected = NULL;

    CMutex air;                                                // whoever has it may change the channel
    struct network seen[MOST] = { };
    volatile bool scanning = false;
    char wanted[33] = { };                                     // called by its name, because some networks hide that
    int channels = 13, here = 1;                               // so many may be used in this country; where it listens now

    bool open = false, joined = false, paired = false;         // paired: the key for this access point is there
    u8 bssid[6] = { };
    int channel = 1;
    uint32_t called = 0;                                       // when the access point has called the last time, in ms
    int got = -1;                                              // which answer has come, and what it says: 0 is yes
    unsigned status = 0;
    int busy = 0;                                              // orders that somebody waits for
    bool tell = false;                                         // it was thrown out, and wpa_supplicant does not know yet
    ether_event_type_t how = ether_event_disassoc;
    unsigned unreadable = 0;
};

Stick *stick;
void heard(const u8 *f, unsigned n, u32 flags, int dbm) { stick->heard(f, n, flags, dbm); }

class Watch : public CTask
{
public:
    Watch(void) { SetName("stick"); }
    void Run(void) override { for (;; let_others(20)) stick->watch(); }
};

}

bool stick_too_late;
void stick_make(void) { stick = new Stick; }

CBcm4343Device *stick_look(void)
{
    if (stick_chip && stick->begin()) return stick;            // later it stays, whoever pulls out the chip: the net subsystem asks it for ever
    stick_too_late = true;
    return NULL;
}

bool Stick::begin(void)
{
    holds c;
    if (!c || !c->start(NULL)) return false;
    address.Set(c->mac);
    its_address.Set(bssid);
    AddNetDevice();
    new Watch;
    return true;
}

void Stick::watch(void)
{
    holds c;
    if (c && c->ready && c->stuck()) {
        if (joined) lost(ether_event_disassoc);
        c->ready = false, c->tries = 5;
    }
    if (c && !c->ready && c->tries && ago(c->tried) > PAUSE) { // plugged in again, or stuck. The other computers go on knowing us by the first address
        c->tried = now();
        c->tries = c->start(address.Get()) ? 0 : c->tries - 1;
    }
    if (c && c->ready) {
        c->hear(::heard);
        if (scanning) look_around(c.c);
        if (joined && ago(called) > SILENT) lost(ether_event_disassoc);
    } else if (joined) lost(ether_event_disassoc);
    if (!tell || busy) return;
    tell = false;
    {
        its turn(air);
        if (c && !joined) c->leave();
    }
    if (handler && !joined) handler(how, NULL, context);
}

void Stick::lost(ether_event_type_t reason)                    // also while frames come in: must not wait
{
    joined = paired = false;
    how = reason;
    tell = true;
}

// ---- orders

boolean Stick::Control(const char *format, ...)
{
    va_list v;
    va_start(v, format);
    CString line;
    line.FormatV(format, v);
    va_end(v);
    char *copy = new char[line.GetLength() + 1];
    strcpy(copy, line);
    busy++;
    const bool ok = order(copy);
    busy--;
    memset(copy, 0, line.GetLength());                         // there may be a key in it
    delete[] copy;
    return ok;
}

static unsigned bytes(u8 *to, unsigned most, const char *hex)  // how many there are. It ends at the first sign that is no digit
{
    unsigned n = 0;
    for (; n < most; n++, hex += 2) {
        char two_digits[3] = { hex[0], hex[0] ? hex[1] : (char)0, 0 }, *end;
        to[n] = (u8)strtoul(two_digits, &end, 16);
        if (end != two_digits + 2) break;
    }
    return n;
}

bool Stick::order(char *line)
{
    char *word[6] = { };
    int n = 0;
    for (char *p = line; n < 6 && *p; n++) {
        word[n] = p;
        char *to = p;
        for (; *p && *p != ' '; to++) {
            if (!strncmp(p, "\\x20", 4)) *to = ' ', p += 4;    // a blank within a name
            else *to = *p++;
        }
        while (*p == ' ') p++;
        *to = 0;
    }
    if (n < 2) return false;
    u8 a[6], ie[64];
    if (!strcmp(word[0], "escan")) {
        if (atoi(word[1])) scan(n > 2 ? word[2] : "");
        else scanning = false;
        return true;
    }
    if (!strcmp(word[0], "join") && n == 5) {
        const unsigned rsn = bytes(ie, sizeof ie, word[4]);    // nothing: "off"
        if (bytes(a, 6, word[2]) != 6) return false;
        return join(word[1], memcmp(a, everybody, 6) ? a : NULL, rsn ? ie : NULL, rsn);
    }
    if (!strcmp(word[0], "txkey") && n == 3) return key(-1, word[2]);
    if (!strncmp(word[0], "rxkey", 5) && n == 3) return key(word[0][5] & 3, word[2]);
    if (!strcmp(word[0], "disassoc")) {
        leave(atoi(word[1]));
        return true;
    }
    if (!strcmp(word[0], "country")) {                         // where 12 and 13 are not free, or nobody has said where we are
        static const char eleven[] = "US CA MX TW CO DO GT PA PR XX";
        channels = strstr(eleven, word[1]) ? 11 : 13;
        return true;
    }
    return false;
}

bool Stick::key(int which, const char *text)                   // -1: the one between the two of us. "ccmp:", 32 digits, "@" and the number of the last packet
{
    u8 k[16];
    if (strncmp(text, "ccmp:", 5) || bytes(k, 16, text + 5) != 16) {
        say("wifi stick: only WPA2 with AES (CCMP)");
        return false;
    }
    bool ok = false;
    holds c;
    if (c && c->ready && joined) {
        if (which < 0) {
            paired = false;                                    // it may be a new one while there is traffic: no packet may get between the key and its first number
            c->all_sent(200);                                  // our last word of the handshake still goes out without the key
            ok = paired = c->key_ours(k, 1);
        } else ok = c->key_all(which, k);
    }
    memset(k, 0, sizeof k);
    return ok;
}

// ---- looking around

void Stick::scan(const char *name)
{
    scanning = false;
    text(wanted, sizeof wanted, "%s", name);
    for (auto &s : seen) s.n = 0;
    scanning = true;
}

void Stick::look_around(Ralink *c)
{
    static const u8 rates[] = { 1, 4, 0x02, 0x04, 0x0b, 0x16 };
    static const u8 order[] = { 1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13 };       // most of them are at the first three
    its turn(air);
    for (unsigned i = 0; i < sizeof order && scanning && !c->gone; i++) {
        if (order[i] > channels) continue;
        if (!c->tune(here = order[i])) break;
        for (int named = 0; named <= (*wanted != 0); named++) {
            u8 body[48], *p = body;
            const size_t n = named ? strlen(wanted) : 0;
            *p++ = 0, *p++ = (u8)n;
            memcpy(p, wanted, n);
            memcpy(p + n, rates, sizeof rates);
            speak(c, PROBE, everybody, body, 2 + n + sizeof rates);
        }
        for (const uint32_t began = now(); scanning && !c->gone && ago(began) < DWELL; let_others(5)) c->hear(::heard);
    }
    scanning = false;
    if (!joined) return;
    c->tune(here = channel);
    called = now();
}

void Stick::remember(const u8 *f, unsigned n, int dbm)
{
    const u8 *list = f + HEAD + 12;
    const int all = (int)n - HEAD - 12;
    if (all < 2) return;
    const u8 *name = piece(list, all, 0), *at = piece(list, all, 3);
    if (!name || name[1] > 32) return;
    struct network *to = NULL;
    for (auto &s : seen)
        if (s.n && !memcmp(s.bssid, f + 16, 6)) to = &s;
    const bool known = to, named = name[1] && name[2];
    if (known && !named && to->name[0]) {                      // it tells its name only to those who know it
        if (dbm > to->dbm) to->dbm = dbm;
        return;
    }
    const auto ours = [this](const struct network &s) { return *wanted && !strcmp(s.name, wanted); };
    const bool this_one = *wanted && name[1] == strlen(wanted) && !memcmp(name + 2, wanted, name[1]);
    for (auto &s : seen)                                       // a free place, or that of the weakest. The network that we look for keeps its own
        if (!known && (!to || (to->n && (!s.n || ours(*to) || (!ours(s) && s.dbm < to->dbm))))) to = &s;
    if (!known && to->n && to->dbm >= dbm && !this_one) return;
    if (known && to->dbm > dbm) dbm = to->dbm;
    int size = 0;                                              // only whole pieces
    while (size + 2 <= all && size + 2 + list[size + 1] <= (int)least(all, sizeof to->list)) size += 2 + list[size + 1];
    memcpy(to->bssid, f + 16, 6);
    to->channel = at && at[1] == 1 ? at[2] : here;
    to->dbm = dbm;
    to->interval = (int)two(f + HEAD + 8);
    to->can = (int)two(f + HEAD + 10);
    memset(to->name, 0, sizeof to->name);
    memcpy(to->name, name + 2, name[1]);
    to->name_n = name[1];
    memcpy(to->list, list, size);
    to->n = size;
    to->told = false;
}

boolean Stick::ReceiveScanResult(void *to, unsigned *n)
{
    for (auto &s : seen) {
        if (!s.n || s.told) continue;
        s.told = true;
        auto r = (struct result *)to;
        memset(r, 0, sizeof *r);
        r->version = r->about.version = 109;
        r->count = 1;
        r->about.length = sizeof r->about + s.n;
        r->all = *n = offsetof(struct result, about) + r->about.length;
        memcpy(r->about.bssid, s.bssid, 6);
        r->about.interval = (u16)s.interval;
        r->about.can = (u16)s.can;
        r->about.name_n = (u8)s.name_n;
        memcpy(r->about.name, s.name, s.name_n);
        r->about.channel = (u16)s.channel;
        r->about.dbm = (u16)s.dbm;
        r->about.noise = -95;
        r->about.list_at = sizeof r->about;
        r->about.list_n = s.n;
        memcpy(&r->about + 1, s.list, s.n);
        return TRUE;
    }
    return FALSE;
}

// ---- joining

bool Stick::speak(Ralink *c, int kind, const u8 *to, const u8 *body, unsigned n)
{
    u8 h[HEAD] = { (u8)kind };
    memcpy(h + 4, to, 6);
    memcpy(h + 10, address.Get(), 6);
    memcpy(h + 16, to, 6);
    return c->send(h, HEAD, body, n, Ralink::SLOW);
}

bool Stick::ask(Ralink *c, int kind, int answer, const u8 *body, unsigned n)   // three times, if need be. False: no answer, or no
{
    got = -1;
    c->confirmed();                                            // what was before does not count
    for (int tries = 0; tries < 3 && got < 0; tries++) {
        if (!speak(c, kind, bssid, body, n)) return false;
        for (const uint32_t began = now(); got < 0 && !c->gone && ago(began) < 200; let_others(2)) c->hear(::heard);
    }
    if (got == answer && status) say("wifi stick: the access point says no, for reason %u", status);
    else if (got >= 0 && got != answer) say("wifi stick: the access point sends us away");
    else if (got < 0) {
        const int yes = c->confirmed();
        say("wifi stick: the access point does not answer%s", yes > 0 ? ", but confirms what we send" : yes < 0 ? ", and does not confirm what we send" : "");
    }
    return got == answer && !status;
}

bool Stick::join(const char *name, const u8 *whom, const u8 *rsn, unsigned rsn_n)
{
    scanning = false;
    its turn(air);
    holds c;
    if (!c || !c->ready) return false;
    const struct network *best = NULL;
    for (auto &s : seen)
        if (s.n && (whom ? !memcmp(s.bssid, whom, 6) : !strcmp(s.name, name)) && (!best || s.dbm > best->dbm)) best = &s;
    if (!best || (!rsn && best->can & 0x10)) return false;     // that one wants a key
    open = !rsn;
    joined = paired = tell = false;
    came.Flush();
    memcpy(bssid, best->bssid, 6);
    its_address.Set(bssid);
    channel = here = best->channel;
    if (!c->tune(channel) || !c->meet(bssid, best->interval, best->can & 0x400)) return false;
    static const u8 hello[] = { 0, 0, 1, 0, 0, 0 };            // anybody may do that: the keys come later
    if (!ask(c.c, AUTH, AUTH, hello, sizeof hello)) return false;
    static const u8 rates[] = { 1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24, 50, 4, 0x30, 0x48, 0x60, 0x6c };             // in 500 kbit/s; 0x80: everybody must know it
    u8 body[160], *p = body;
    const size_t n = strlen(name);
    if (n > 32 || rsn_n > 64) return false;
    p = put_two(p, 1 | (rsn ? 0x10 : 0) | (best->can & 0x400));
    p = put_two(p, 10);
    *p++ = 0, *p++ = (u8)n;
    memcpy(p, name, n), p += n;
    memcpy(p, rates, sizeof rates), p += sizeof rates;
    if (rsn) memcpy(p, rsn, rsn_n), p += rsn_n;
    joined = ask(c.c, ASSOC, ASSOC_ANSWER, body, p - body);
    called = now();
    return joined;
}

boolean Stick::JoinOpenNet(const char *name)                   // there is no wpa_supplicant: nobody has looked around for it
{
    busy++;
    joined = false;
    open = true;
    scan(name);
    for (const uint32_t began = now(); scanning && ago(began) < 4000; ) let_others(20);
    const bool ok = join(name, NULL, NULL, 0);
    busy--;
    return ok;
}

void Stick::leave(int reason)
{
    scanning = false;
    its turn(air);
    holds c;
    const bool was = joined;
    joined = paired = false;
    if (!c || !c->ready) return;
    u8 why[2];
    put_two(why, reason);
    if (was) speak(c.c, THROWN_OUT, bssid, why, 2);
    c->all_sent(50);
    c->leave();
}

// ---- frames

static const u8 snap[6] = { 0xaa, 0xaa, 3, 0, 0, 0 };          // stands before the kind of a packet
static bool handshake(const u8 *kind) { return kind[0] == 0x88 && kind[1] == 0x8e; }       // may go without a key: it is there to make one

boolean Stick::SendFrame(const void *frame, unsigned n)
{
    auto f = (const u8 *)frame;
    if (n < 14 || !joined || !stick_chip || (!open && !paired && !handshake(f + 12))) return TRUE;                 // as with a cable that is not there
    u8 h[HEAD + 6] = { DATA, (u8)(TO_IT | (paired ? PROTECTED : 0)) };
    memcpy(h + 4, bssid, 6);
    memcpy(h + 10, address.Get(), 6);
    memcpy(h + 16, f, 6);
    memcpy(h + HEAD, snap, 6);
    return stick_chip->send(h, sizeof h, f + 12, n - 12, handshake(f + 12) ? Ralink::SLOW : Ralink::NORMAL);
}

boolean Stick::ReceiveFrame(void *to, unsigned *n)
{
    if (came.IsEmpty() && stick_chip) stick_chip->hear(::heard);
    *n = came.Dequeue(to);
    return *n != 0;
}

void Stick::heard(const u8 *f, unsigned n, u32 flags, int dbm)
{
    if (n < HEAD || f[0] & 3) return;
    const bool its = !memcmp(f + 10, bssid, 6), ours = !memcmp(f + 4, address.Get(), 6);
    if ((f[0] & 0x0c) == 0) {
        const u8 *body = f + HEAD;
        if (f[0] == BEACON || f[0] == PROBE_ANSWER) {
            if (its) called = now();
            if (scanning) remember(f, n, dbm);
        } else if (!its || f[1] & PROTECTED) {
            return;
        } else if (f[0] == AUTH && ours && n >= HEAD + 6 && two(body + 2) == 2) {
            status = two(body + 4);
            got = AUTH;
        } else if (f[0] == ASSOC_ANSWER && ours && n >= HEAD + 6) {
            status = two(body + 2);
            got = ASSOC_ANSWER;
        } else if ((f[0] == LEAVES || f[0] == THROWN_OUT) && (ours || f[4] & 1)) {
            got = f[0];                                        // also an answer
            if (joined) lost(f[0] == LEAVES ? ether_event_disassoc : ether_event_deauth);
        }
        return;
    }
    if ((f[0] & 0x4c) != DATA || (f[1] & 7) != FROM_IT || f[22] & 15) return;             // no data in it, not from an access point, or a part of something
    if (!joined || !its || (!ours && !(f[4] & 1)) || !memcmp(f + 16, address.Get(), 6)) return;                    // our own words, passed on to all
    unsigned head = HEAD;
    if (f[0] & 0x80) {
        if (n < HEAD + 2 || f[HEAD] & 0x80) return;            // several packets in one: nobody has asked for that
        head += 2;
    }
    if (flags & ralink::RX_L2PAD) head += 2;
    if (n < head + 8 || memcmp(f + head, snap, 6)) return;
    const u8 *kind = f + head + 6;
    if (f[1] & PROTECTED) {                                    // the chip takes the lock off, and the 16 bytes that belong to it
        if (!paired || !(flags & ralink::RX_DEC)) {
            if (!unreadable++) say("wifi stick: a frame that no key fits");
            return;
        }
    } else if (!open && !handshake(kind)) return;
    n -= head + 6;
    u8 e[FRAME_BUFFER_SIZE];
    if (n + 12 > sizeof e) return;
    memcpy(e, f + 4, 6);
    memcpy(e + 6, f + 16, 6);
    memcpy(e + 12, kind, n);
    came.Enqueue(e, n + 12);
}
