// The shell for other computers: ssh, at port 22 of both networks. What ssh is made of stands in ../core/ssh.c. Here are the network, the key
// of this Pi, and everything that needs a clock: who has to go, and when.
//
// Without a line ssh_key or update_key in flow.txt none of this starts, and nothing listens at port 22.
#include "shell.h"
#include "../core/ssh.h"
#include <circle/bcm2711.h>
#include <circle/bcm2835.h>
#include <circle/bcmrandom.h>
#include <circle/memio.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/netdevice.h>
#include <circle/sched/scheduler.h>
#include <circle/util.h>
#include <monocypher.h>
#include <string.h>

enum { PLACES = 8 };                                           // connections at the same time, with those that are not logged in yet
enum { LOGIN = 120000, SILENCE = 30000, QUESTIONS = 4, PATIENCE = 120000 };         // ms: until the login, until we ask whether it is still there,
                                                               // how often we ask, and for how long somebody may take none of what we print

static struct ssh_host host;                                   // the key of this Pi
static bool ending;                                            // the Pi starts again

// ---- random numbers. The hardware makes them out of electrical noise, but it can stop doing so, and Circle would wait for the next one forever: the
// whole Pi would stand still. So it is asked once, at the start, for what ssh_random() needs

static unsigned random_ready(void)                             // so many numbers wait in the hardware
{
#if RASPPI >= 4
    return read32(ARM_HW_RNG200_BASE + 0x24) & 0xff;
#else
    return read32(ARM_HW_RNG_STATUS) >> 24;
#endif
}

static bool random_start(void)
{
    CBcmRandomNumberGenerator hardware;
    u32 raw[16];
    for (u32 &r : raw) {
        // The one of a Pi 3 throws 262,144 of its first numbers away, and no data sheet says how long that takes
        for (const uint32_t since = now(); !random_ready(); let_others(1)) if (now() - since > 30000) return false;
        r = hardware.GetNumber();
    }
    const bool good = ssh_random_start(raw);
    crypto_wipe(raw, sizeof raw);
    return good;
}

// ---- the key of this Pi. It stays the same for as long as the card does: by it the other computers know that this is still the same Pi

static const char key_file[] = "ssh.key";
struct saved { char what[8]; uint8_t seed[32], check[32]; };   // check: SHA-256 of what is before it

static bool key_read(const char *name, struct saved *k)
{
    size_t n = 0;
    uint8_t check[32];
    char *file = card_read(name, &n);
    if (!file) return false;
    if (n == sizeof *k) memcpy(k, file, n);
    crypto_wipe(file, n);
    delete[] file;
    if (n != sizeof *k) return false;
    ssh_sha256(check, k, offsetof(struct saved, check));
    return !memcmp(k->what, "FLOWKEY", 8) && !memcmp(k->check, check, sizeof check);
}

static void key_start(void)
{
    struct saved k;
    const size_t there = card_file(key_file);
    const char *trouble = "";
    if (!key_read(key_file, &k) && !key_read("ssh.key.new", &k)) {                 // new: the power went off while it was written, see card_write()
        memcpy(k.what, "FLOWKEY", 8);
        ssh_random(k.seed, sizeof k.seed);
        ssh_sha256(k.check, &k, offsetof(struct saved, check));
        if (there) say("ssh: the file %s on the card is broken, so this Pi gets a new key. Who was here before will be warned about that", key_file);
        if (!card_write(key_file, &k, sizeof k)) trouble = ". The card does not keep it: the next time it will be another one";
    }
    ssh_host_make(&host, k.seed);
    crypto_wipe(&k, sizeof k);
    char print[SSH_FINGERPRINT];
    ssh_fingerprint(print, host.open);
    say("ssh: on. The key of this Pi is %s%s", print, trouble);
}

// ---- what gets into the log: everybody, but somebody who comes a thousand times gets ten lines and not a thousand

static bool worth_a_line(int key, u32 address, const char *how_often, char *times, size_t size)
{
    static struct { int key; u32 address; unsigned times; uint32_t last; } seen[16];
    enum { FORGET = 3600000 };                                 // ms
    int at = 0;
    for (int i = 0; i < 16; i++) {
        if (seen[i].times && seen[i].key == key && seen[i].address == address) { at = i; break; }
        if (!seen[i].times || (seen[at].times && seen[i].last < seen[at].last)) at = i;                    // else a free place, or the oldest one
    }
    auto &s = seen[at];
    if (s.key != key || s.address != address || now() - s.last > FORGET) s = { key, address, 0, 0 };
    s.last = now();
    s.times++;
    text(times, size, s.times > 1 ? how_often : "", s.times);
    return !(s.times & (s.times - 1));                         // the 1st, 2nd, 4th, 8th ...
}

static const char *dotted(const CIPAddress &a, char (&to)[16])
{
    const u8 *b = a.Get();
    text(to, sizeof to, "%d.%d.%d.%d", b[0], b[1], b[2], b[3]);
    return to;
}

// ---- one connection

class Remote : public Terminal
{
public:
    Remote(CSocket *s, const CIPAddress &from) : Terminal("ssh"), socket(s), address(from), began(now()), heard(began)
    {
        socket->SetOptionSendTimeout(PATIENCE * 1000);
        ssh_start(&c, &host, settings.ssh_key, settings.ssh_keys, ssh_random);
        c.takes = "try ";
    }
    void Run(void) override;
    bool inside(void) const { return c.state == ssh::SSH_INSIDE; }
    bool ended(void) const { return c.state == ssh::SSH_OVER; }
    const char *name(void) const { return settings.ssh_key[c.key].name; }
    u32 from(void) const { return address; }
    uint32_t age(void) const { return now() - began; }
    void make_room(void) { unwanted = true; }                  // for somebody else
    bool leaves(void) const { return unwanted && !inside(); }  // the other way round it has come in at the last moment, and stays

    bool gone(void) override { return turn(), ended(); }
    bool leave(void) override { return over = true; }
    bool updates(void) override { return c.key >= 0 && settings.ssh_key[c.key].update; }
    int input(char *to, int max) override { return turn(), c.wants == ssh::SSH_COMMAND ? ssh_typed(&c, to, max) : -1; }            // else it is what somebody types
    void goodbye(void) override { linger(0), delete socket, socket = NULL, lost = true; }         // after it nobody closes it any more

protected:
    int read(char *to, int max) override;
    enum edit edit(char c) override;
    void send(const char *s, size_t n) override;

private:
    void turn(void);
    void watch(void);
    void linger(int status);
    void tell(void);

    CSocket *socket;
    CIPAddress address;
    uint32_t began, heard;                                     // ms. heard: the last time that something good came from there
    unsigned packets = 0, asked = 0;
    bool unwanted = false, told_who = false, finished = false, lost = false;       // lost: the network says that nobody is there
    int came_n = 0, came_at = 0;
    uint8_t came[FRAME_BUFFER_SIZE];
    struct ssh c;
};

static Remote *places[PLACES];

// Moves what can be moved now: all that goes out, and at most one packet of the network that comes in. If it took them as long as they come, somebody
// who never stops sending would never meet the clock
void Remote::turn(void)
{
    const uint8_t *from;
    watch();
    for (size_t n; !lost && (n = ssh_give(&c, &from)); ) {
        lost = socket->Send(from, n, 0) < 0;                   // waits only if 64 KB are on their way already
        if (!lost) ssh_given(&c, n);
    }
    if (!lost && came_at == came_n) {
        came_at = 0, came_n = socket->Receive(came, sizeof came, MSG_DONTWAIT);
        if (came_n < 0) lost = true, came_n = 0;
    }
    while (came_at < came_n) {
        const size_t n = ssh_take(&c, came + came_at, (size_t)(came_n - came_at));
        came_at += (int)n;
        let_others();                                          // a signature or a step of a key exchange may have taken a millisecond
        if (!n && !ssh_work(&c)) break;                        // first the other side has to take what is there for it
    }
    while (ssh_work(&c)) let_others();
    if (lost) ssh_gone(&c);
    tell();
}

void Remote::watch(void)                                       // the clock
{
    if (c.packets != packets) packets = c.packets, heard = now(), asked = 0;
    if (unwanted && !inside()) ssh_hang_up(&c, "its place is needed for somebody else");
    if (ending && !finished) ssh_hang_up(&c, "this Pi starts again");
    if (!c.wants && now() - began > LOGIN) ssh_hang_up(&c, inside() ? "nothing was wanted for two minutes" : "it did not log in within two minutes");
    if (now() - heard > SILENCE * (asked + 1)) {
        if (asked++ < QUESTIONS) ssh_ask(&c);
        else ssh_hang_up(&c, "it does not answer any more");
    }
}

void Remote::tell(void)
{
    char ip[16], times[40];
    const bool in = c.key >= 0;                                // or it was, a moment ago: all of it can come in one piece, up to the goodbye
    if (told_who || (!in && !ended())) return;
    told_who = true;
    if (in && updates()) update_came();
    dotted(address, ip);
    if (in) {
        if (worth_a_line(c.key, address, " (%u times now)", times, sizeof times)) say("ssh: %s came in from %s%s", name(), ip, times);
    } else if (worth_a_line(-1, 0, " (with others: %u times now)", times, sizeof times)) {          // strangers have one count: they can have many addresses
        say("ssh: %s was sent away: %s%s", ip, c.why, times);
    }
}

int Remote::read(char *to, int max)
{
    turn();
    const int n = ssh_typed(&c, to, max);
    if (n >= 0) return n;
    if (quiet && keys.n && !ended()) return *to = '\n', 1;     // the last line of a file may have no end
    over = true;
    return 0;
}

enum edit Remote::edit(char key)
{
    if (key != 4 || quiet || keys.n) return Terminal::edit(key);
    send("\r\n", 2);
    over = true;                                               // Ctrl-D
    return EDIT_NOTHING;
}

void Remote::send(const char *s, size_t n)
{
    for (uint32_t since = now(); n; turn()) {
        const size_t some = ssh_print(&c, s, n);
        s += some, n -= some;
        if (some) since = now();
        else if (now() - since > PATIENCE) ssh_hang_up(&c, "it takes nothing any more");
        else let_others(5);
    }
}

// Everything that was said goes out, and the other side says goodbye as well. After that it is polite to wait a moment until it hangs up: only then
// is it sure that it has heard all. Whom we have sent away gets the reason, and nothing more
void Remote::linger(int status)
{
    finished = true;
    ssh_finish(&c, status);
    const uint32_t since = now();
    while (!ended() && now() - since < 5000) turn(), let_others(5);
    turn();
    for (const uint32_t end = now(); !lost && !c.why && now() - end < 1000; let_others(5)) turn();
}

void Remote::Run(void)
{
    while (!ended() && !c.wants) turn(), let_others(5);
    quiet = !c.terminal;
    told = log_count();                                        // only what happens from now on
    if (c.wants == ssh::SSH_COMMAND) {
        text(line, sizeof line, "%s", c.command);
        status = run();
    } else if (c.wants) {
        Shell::Run();
    }
    linger(status);
    delete socket;
    ssh_wipe(&c);
    for (Remote *&p : places)
        if (p == this) p = NULL;
}

// ---- the door

// A place for a new connection from there. If all are taken, somebody who is not logged in may have to go: from the address with the most of them, the
// oldest. But not for one more from an address that has as many of them itself. So a stranger who wants all places gets a part of them, whoever
// comes from somewhere else finds one, and sending the others away again takes no time in which the network would forget who else has knocked
static Remote **free_place(u32 from)
{
    enum { LONG = 5000 };                                      // ms: most who can log in have done it by then
    for (int tries = 0; tries < 100; tries++, let_others(10)) {                    // 100: it does not end, in a whole second
        Remote *oldest = NULL;
        int most = 0, own = 0, leaving = 0;
        for (Remote *&p : places) {
            if (!p) return &p;
            if (p->inside()) continue;
            leaving += p->leaves();
            own += p->from() == from;
            int same = 0;
            for (Remote *q : places) same += q && !q->inside() && q->from() == p->from();
            if (same > most || (same == most && p->age() > oldest->age())) oldest = p, most = same;
        }
        if (leaving) continue;
        if (!oldest || most < own + (oldest->age() > LONG ? 1 : 2)) return NULL;
        oldest->make_room();
    }
    return NULL;
}

class Door : public CTask
{
public:
    Door(CNetSubSystem *n) : net(n) { SetName("ssh door"); }
    void Run(void) override
    {
        CSocket listener(net, IPPROTO_TCP);
        if (listener.Bind(22) < 0 || listener.Listen(2 * PLACES) < 0) return say("ssh: port 22 does not work");
        for (;;) {
            CIPAddress from;
            u16 port;
            CSocket *socket = listener.Accept(&from, &port);
            if (!socket) continue;
            if (Remote **place = ending ? NULL : free_place(from)) {
                *place = new Remote(socket, from);
                continue;
            }
            delete socket;
            char ip[16], times[40];
            if (!ending && worth_a_line(-2, 0, " (with others: %u times now)", times, sizeof times))
                say("ssh: all %d places are taken, so %s had to go at once%s", PLACES, dotted(from, ip), times);
        }
    }

private:
    CNetSubSystem *net;
};

void remote_start(CNetSubSystem *net)
{
    static enum { NOT_YET, STARTS, READY } key;
    if (key == NOT_YET && settings.ssh_keys) {
        key = STARTS;
        if (random_start()) {
            key_start();
        } else {
            settings.ssh_keys = 0;
            say("ssh: off, because the hardware gives no random numbers");
        }
        key = READY;
    }
    while (key == STARTS) let_others(10);                      // the other network has come at the same moment
    if (settings.ssh_keys) new Door(net);
}

int remote_inside(char *who, size_t size)
{
    int n = 0;
    for (Remote *p : places) {
        if (!p || !p->inside()) continue;
        if (who && !n) text(who, size, "%s", p->name());
        n++;
    }
    if (who && n > 1) text(who + strlen(who), size - strlen(who), " AND %d MORE", n - 1);
    return n;
}

void remote_end(void)
{
    ending = true;
    bool busy = true;
    for (const uint32_t since = now(); busy && now() - since < 2000; let_others(10)) {
        busy = false;
        for (Remote *p : places) busy |= p && p != CScheduler::Get()->GetCurrentTask();             // it may be somebody's own command
    }
    if (settings.ssh_keys) let_others(300);                    // the last words are on their way
}
