// The loader as a system of its own that brings a newer loader onto the card (./build card-upgrade). main.cpp includes this, and goes in here behind boot.txt. An older loader has
// fetched it and started it from the memory, so the card can be written: nothing of it is in use. It does nothing without a signed order, and an order to write counts only for
// the list of writes that "look" has named
#pragma once
#include "card-work.h"
#include "note-start.h"
#include <circle/bcmwatchdog.h>

extern "C" const uint8_t new_loader[], new_loader_end[];

namespace upgrade {
enum { WAIT_FOR_ORDERS = 15 * 60 * 1000, CLAW_LONGEST = 8000 };
static struct card_order job;
static CIPAddress asks;                                        // who has said "look"
static CNetSubSystem *asked_over;
static volatile bool has_job, busy;                            // busy: from the order to the last word about it. Nobody restarts the Pi then
static volatile uint32_t last_order;
static char report[1100];
static uint8_t claw[CLAW_LONGEST + FRAME_BUFFER_SIZE + 1000];
static size_t claw_n, claw_at;
static bool by_new_loader;
static struct card_plan plan;

static void tell(const char *what)
{
    static char last[200];
    const bool is_last = !memcmp(what, "LOOK", 4) || !memcmp(what, "DONE", 4) || !memcmp(what, "STOP", 4);                   // for that there is always room
    say("card: %s", what);
    if (!*report || strcmp(what, last)) {
        const size_t at = strlen(report);
        if (at + strlen(what) + 8 < sizeof report - (is_last ? 0 : 300)) text(report + at, sizeof report - at, "card %s\n", what);
        text(last, sizeof last, "%s", what);
    }
    if (job.what != LOOK) show_big("DO NOT PULL", "THE PLUG", what);
}
static void wait_a_little(bool danger) { rest(danger ? 5000 : 500); }

// While it waits for the card, Circle gives the others their turn. So the watchdog gets its food from the guard, and here once more
static uint8_t *between;                                       // 128 sectors: the driver wants words
static bool read(void *with, uint32_t sector, void *to, uint32_t n)
{
    rest(0);
    if (n > 128 || !door_card_read(with, sector, between, n)) return false;
    memcpy(to, between, (size_t)n * SECTOR);
    return true;
}
static bool write(void *with, uint32_t sector, const void *from, uint32_t n)
{
    rest(0), start_fed();
    if (n > 128) return false;
    memcpy(between, from, (size_t)n * SECTOR);
    const bool good = door_card_write(with, sector, between, n);
    rest(30);                                                  // a real card goes on working for a while after its yes, and the driver resets one that it asks too early (EnsureDataMode)
    return good;
}
static void whose(void *, uint32_t id[4]) { memcpy(id, card_there->GetID(), 16); }
static bool flush(void *) { rest(300); return true; }          // a card may take 250 ms for what it has said yes to. Only then it gets read back

static const char *get_claw(void)                              // GET /claw.txt from the one who asks. The order is signed and names the SHA-256, so it does not matter who answers
{
    CSocket s(asked_over, IPPROTO_TCP);
    static const char ask[] = "GET /claw.txt HTTP/1.0\r\n\r\n";
    size_t got = 0;
    claw_n = 0;
    if (s.Connect(asks, (u16)job.port) < 0) return "claw.txt: nobody answers at that port";
    if (s.Send(ask, sizeof ask - 1, 0) != (int)sizeof ask - 1) return "claw.txt: nobody listens at that port";
    for (const uint32_t since = now(); now() - since < 20000; rest(0)) {
        const int n = s.Receive(claw + got, FRAME_BUFFER_SIZE, MSG_DONTWAIT);
        if (n < 0) break;
        got += (size_t)n;
        if (got > CLAW_LONGEST + 1000) return "claw.txt is too long";
    }
    struct sha256 h;
    uint8_t is[32];
    for (claw_at = 4; claw_at <= got && memcmp(claw + claw_at - 4, "\r\n\r\n", 4); claw_at++) { }
    if (claw_at >= got) return "claw.txt did not come";
    sha256_begin(&h), sha256_more(&h, claw + claw_at, got - claw_at), sha256_end(&h, is);
    if (memcmp(is, job.sum, 32)) return "claw.txt is not the one of the order (SHA-256)";
    claw_n = got - claw_at;
    return NULL;
}

static bool wish_for(struct card_wish *w, bool once)
{
    struct sha256 h;
    uint8_t is[32];
    memset(w, 0, sizeof *w);
    w->loader = new_loader, w->loader_n = (uint32_t)(new_loader_end - new_loader);
    w->sectors = (uint32_t)(card_there->GetSize() / SECTOR);
    w->once = once;
    if (claw_n && !once) w->claw = claw + claw_at, w->claw_n = (uint32_t)claw_n;
    hex_read(w->loader_sum, 32, NEW_LOADER, 64), hex_read(w->old_sum, 32, OLD_LOADER, 64);
    sha256_begin(&h), sha256_more(&h, w->loader, w->loader_n), sha256_end(&h, is);
    return !memcmp(is, w->loader_sum, 32);
}

static struct keep_card card;
static void hex(const uint8_t sum[32], char to[65]) { for (int i = 0; i < 32; i++) text(to + 2 * i, 3, "%02x", sum[i]); }

static bool look(bool once, char out[200])                     // out: the last line
{
    struct card_wish wish;
    char list[65], line[100];
    const char *const wrong = wish_for(&wish, once) ? card_plan(&plan, &card, &wish) : "the new loader in this system is damaged";
    if (wrong) return text(out, 200, "%s: %s", once ? "try" : "go", wrong), false;
    if (!plan.n) return text(out, 200, "%s: nothing to do, all of it is there", once ? "try" : "go"), true;
    for (int i = 0; i < plan.n; i++) tell(card_line(&plan, i, line, sizeof line));
    hex(plan.sum, list);
    text(out, 200, "%s%s list %s", once ? "try" : "go", wish.claw ? " with claw.txt" : "", list);
    return true;
}

// The firmware starts what tryboot.txt names, one time: it takes the flag away before that, so the next reset is an ordinary one
static const char *once_from_the_card(void)
{
    CBcmPropertyTags firmware;
    uint32_t set[] = { 0x00038064, 4, 0, 1 }, get[] = { 0x00030064, 4, 0, 0 };
    if (!firmware.GetTags(set, sizeof set) || !firmware.GetTags(get, sizeof get) ) get[3] = 0;
#ifdef FLAG_PLAYED
    get[3] = 1;                                                // for the emulator, which has no firmware: ./build card-upgrade --flag-played. Never for a board
#endif
    return get[3] & 1 ? NULL : "the firmware does not confirm the word for one start. So there is no restart. kernel8.new and tryboot.txt are on the card and do no harm";
}

static void work(void)
{
    char last[200], more[200];
    struct card_wish wish;
    const char *wrong = NULL;
    *report = 0;
    if (job.what == LOOK) {
        claw_n = 0;
        if (job.claw) wrong = get_claw();
        if (!wrong) {
            const bool a = look(true, more);
            tell(more);
            const bool b = look(false, last);
            if (b && !plan.has_loader && !(by_new_loader && plan.tried)) tell("go does not count yet: first the new loader has to start from this card, by try");
            text(more, sizeof more, a || b ? "LOOK: %s" : "STOP: %s. Nothing was written", last);
        } else text(more, sizeof more, "STOP: %s. Nothing was written", wrong);
        return tell(more);
    }
    const bool once = job.what == TRY;
    wrong = wish_for(&wish, once) ? card_plan(&plan, &card, &wish) : "the new loader in this system is damaged";
    if (!wrong && plan.n && memcmp(plan.sum, job.sum, 32)) wrong = "the list of writes is another one than that of the order. Say \"look\" again";
    // The firmware has never started the new loader from this card? Then the switch could leave a Pi that stays dark. The old loader leaves no note, and a kernel8.new that nobody tried
    // is no proof
    if (!once && !wrong && !plan.has_loader && !(by_new_loader && plan.tried)) wrong = "the new loader has not started from this card yet. First \"try\"";
    const bool all = !wrong && !plan.n;
    if (!wrong && plan.n) {
        const struct card_hands hands = { whose, flush, tell, wait_a_little };
        wrong = card_work(&plan, &wish, &hands);
    }
    const bool wrote = plan.wrote;
    if (!wrong && !all && ((wrong = card_plan(&plan, &card, &wish)) || plan.n)) wrong = wrong ? wrong : "not all of it is on the card. Say \"look\" again";
    if (wrong) return text(more, sizeof more, "STOP: %s%s", wrong, wrote ? ". The card starts" : ". Nothing was written"), tell(more);
    if (!once) return tell(all ? "DONE: all of it was there already. Nothing was written" : "DONE: the new loader is kernel8.img, and there is a place to keep a system. All was read back");
    if ((wrong = once_from_the_card())) return text(more, sizeof more, "STOP: %s", wrong), tell(more);
    tell("DONE: the new loader starts one time from the card, in 10 s. A reset or the plug brings the old one back");
    rest(10000);                                               // for the one who has asked, to hear it
    CBcmPropertyTags firmware;
    uint32_t goodbye[] = { 0x00030048, 0, 0, 0 };             // four words, with the end of the list: Circle wants 16 bytes
    firmware.GetTags(goodbye, sizeof goodbye);
    static CBcmWatchdog dog;
    dog.Restart(0);
}

static void stop_waiting(void)
{
    say("restart");
    net_boot_arrived();                                        // the loader shall not take this for a failure
    reboot();
}

static int state(char *to, size_t size)
{
    return text(to, size, "state upgrade\nsystem %s\nloader %s\nstarted-by the %s loader\nbusy %s\n%s", settings.system, VERSION, by_new_loader ? "new" : "old", busy ? "yes" : "no", report);
}

class Orders : public CTask
{
public:
    Orders(CNetSubSystem *n) : CTask(0x10000), net(n) { SetName("orders"); }
    void Run(void) override
    {
        while (!net->IsRunning()) CScheduler::Get()->MsSleep(200);
        CSocket s(net, IPPROTO_UDP);
        if (s.Bind(DOOR_PORT) < 0) return say("orders: port %u is taken", DOOR_PORT);
        say("orders: listens at UDP port %u", DOOR_PORT);
        for (;;) {
            static u8 in[FRAME_BUFFER_SIZE];
            CIPAddress from;
            u16 port = 0;
            const int n = s.ReceiveFrom(in, sizeof in, 0, &from, &port);
            if (n <= 0) { CScheduler::Get()->MsSleep(100); continue; }
            bool restart = false;
            const char *const wrong = (size_t)n > ORDER_LONGEST ? "this is too long" : answer((const char *)in, (size_t)n, from, &restart);
            if (wrong) text(out, sizeof out, "net-boot-pi answer 1\nrefused: %s\n", wrong), say("orders: refused, %s", wrong);
            for (int i = 0; i < (restart ? 3 : 1); i++) {
                s.SendTo(out, (unsigned)strlen(out), 0, from, port);
                if (restart) CScheduler::Get()->MsSleep(100);
            }
            if (restart) stop_waiting();
        }
    }

private:
    const char *answer(const char *in, size_t n, const CIPAddress &from, bool *restart)
    {
        static struct numbers numbers;
        struct order o;
        struct card_order c;
        const bool mine = card_is_order(in, n);
        const char *const wrong = mine ? card_order_read(&o, &c, in, n) : order_read(&o, in, n);
        if (wrong) return wrong;
        if (!mine && o.what == STATUS) {
            uint8_t number[NUMBER];
            if (!door_random(number, sizeof number)) return "the chip gives no random numbers yet";
            number_out(&numbers, number, now());
            size_t at = (size_t)text(out, sizeof out, "net-boot-pi answer 1\n");
            at += (size_t)state(out + at, sizeof out - at - 100);
            at += (size_t)text(out + at, sizeof out - at, "up %u\norders %s\nnumber ", now() / 1000, settings.has_key ? "signed" : "none");
            for (const uint8_t b : number) at += (size_t)text(out + at, sizeof out - at, "%02x", b);
            text(out + at, sizeof out - at, "\n");
            return NULL;
        }
        if (!settings.has_key) return "there is no key in boot.txt, so nobody can give orders";
        if (memcmp(o.to, net->GetConfig()->GetIPAddress()->Get(), sizeof o.to)) return "it is for another address";
        if (!number_known(&numbers, o.number, now())) return "its number is old, was used, or is not from here";
        if (crypto_ed25519_check(o.signature, settings.key, (const uint8_t *)in, o.is_signed)) return "the signature is wrong";
        number_used(&numbers, o.number);
        if (busy) return "it works on the card just now";
        last_order = now();
#ifdef LOOK_ONLY
        if (mine && c.what != LOOK) return "this one only looks";
#endif
        if (!mine && o.what != REBOOT) return "this system only knows look, try, go and reboot";
        busy = true;                                           // also for the moment before a restart
        text(out, sizeof out, "net-boot-pi answer 1\n%s\n", mine ? "begun" : "restarting");
        if (mine) job = c, asks.Set(from), asked_over = net, *report = 0, has_job = true;
        else *restart = true;
        return NULL;
    }
    CNetSubSystem *net;
    char out[1400];
};

class Patience : public CTask                                  // nobody says anything: back to the loader, and to what the server has now
{
public:
    Patience(void) { SetName("patience"); }
    void Run(void) override
    {
        for (;; CScheduler::Get()->MsSleep(500))
            if ((!busy || has_job) && now() - last_order > WAIT_FOR_ORDERS) busy = true, stop_waiting();
    }
};

[[noreturn]] static void run(void)
{
    static CNetSubSystem *has[2];
    by_new_loader = note_from_loader();
    between = new uint8_t[128 * SECTOR];
    card = { card_there, read, write, 0 };
    last_order = now();
    new Patience;
    for (;;) {
        show_again();
        show_name(SERVER, "UPGRADE");
        show(CARD, WORKS, "started by the %s loader", by_new_loader ? "new" : "old");
        const char *const wrong = get_connected();
        if (wrong) { show_note(FAILED, "%s", wrong); rest(2000); continue; }
        if (!has[air]) new Orders(has[air] = net);
        while (cable()) {
            if (!has_job) {
                show(SERVER, WORKS, "%s", "waits for a signed order");
                show_note(WORKS, "CARD UPGRADE. Nothing gets written without an order. Without one it restarts in %u min.", (WAIT_FOR_ORDERS - (now() - last_order)) / 60000 + 1);
                rest(200);
                continue;
            }
            has_job = false;
            work();
            show_big(NULL, NULL, NULL);
            show(CARD, DONE, "%s", "nothing is being written");
            last_order = now(), busy = false;
        }
    }
}
}
