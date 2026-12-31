// The viewer. Two things take turns. The connection: it finds the server, logs in, puts what comes on the monitor, and when that ends,
// whatever the reason, it begins again; it never gives up. And the main loop: keyboard and mouse, the desktop, and once a second the
// network and the panel. Nobody else works while one of them draws.
//
// The monitor shows the desktop or the remote screen. The connection does not depend on that: while the desktop is there, the remote
// picture is kept up to date in memory, so that it is there at once.
#include "pi.h"
#include <circle/bcmrandom.h>
#include <circle/bcmwatchdog.h>
#include <circle/cputhrottle.h>
#include <circle/memory.h>
#include <circle/sched/scheduler.h>
#include <circle/timer.h>
#include <stdlib.h>
#include <string.h>

#define LARGEST (7680 * 4320)                                  // pixels of a remote screen
#define SERVERS 16                                             // that the desktop can list

static struct settings conf;
static struct network network;                                 // as it was a moment ago
static struct rfb vnc;                                         // vnc.ready: connected
static struct scale scale;
static uint32_t *picture;                                      // the server's screen as it sent it
static char server[160], reason[200], own[16];                 // whom we show, why we do not, and our address when we connected
static struct found chosen, last;                              // the server that we try; with "find", the one that we showed
static struct found home, pick;                                // the one in vnc.txt, if that names one; the one that somebody clicked on
static struct found seen[SERVERS];                             // that have announced themselves when we asked last time
static int seen_count;
static bool asking, look_again, nobody;                        // for them right now; somebody clicked on "Look again"; and nobody was there
static const char *stop;                                       // why the connection has to end
static char told[400];                                         // what the waiting screen said last
static uint64_t began, since, heard, asked, retry, resized;    // times: this program began, and the wait or the connection; the server's
static bool drawn, complete, stats;                            // ... last sign of life, our question for one; the next try; its new size
static int sizes;                                              // how many the server's screen has had within one update
static int64_t missing;                                        // pixels that a picture still lacks before it is complete
static uint64_t rested;                                        // us that nobody had anything to do

// drawn: the monitor shows the server's screen, and not the desktop. complete: what comes in can be drawn at once. After a start or a
// new size it waits until all of it is there: no blinking, no half pictures.

static struct keys keys;
static struct mouse mouse;
static int muted;                                              // buttons that were down when the monitor changed: they count for neither side ...
static uint64_t early;                                         // ... nor do those that go down until this time, see go_on_with()
static struct { int x, y, buttons; } told_server;              // of the mouse, the last time
static enum { STAY, COMES, ASKED } wish;                       // the remote screen: not now; as soon as it is ready; and somebody waits for it
static bool picked, another;                                   // somebody clicked on a server; and it is not the one that we were busy with
static bool news;                                              // the desktop should say something new, and not only in the next second

static uint64_t ms(void) { return CTimer::GetClockTicks64() / 1000; }           // now() turns over after 49 days
static bool after(uint64_t t) { return ms() >= t; }

// ---- the panel: how busy this Pi is

static struct load load;

static unsigned memory_used(void)                              // in KB
{
    CMemorySystem *m = CMemorySystem::Get();
    return (m->GetMemSize() - m->GetHeapFreeSpace(HEAP_LOW) - m->GetHeapFreeSpace(HEAP_HIGH)) >> 10;
}

static void measure(void)
{
    static uint64_t then, old_rested, old_bytes;
    const uint64_t past = ms() - then, rest = (rested - old_rested) / 1000;
    load.cpu = past > rest ? 100 - (unsigned)(rest * 100 / past) : 0;
    load.celsius = CCPUThrottle::Get()->GetTemperature();
    load.used = memory_used() >> 10;
    load.memory = CMemorySystem::Get()->GetMemSize() >> 20;
    load.rate = past ? (net_bytes() - old_bytes) / past : 0;   // KB/s
    then += past, old_rested = rested, old_bytes = net_bytes();
}

static struct rect panel(void)
{
    const struct rect r = desk_panel_place(&screen);
    if (drawn && complete) {                                   // it is made of glass: first what is behind it
        int x, y, right, end;
        scale_back(&scale, r.x, r.y, &x, &y);
        scale_back(&scale, r.x + r.w, r.y + r.h, &right, &end);
        for (int i = r.y; i < r.y + r.h; i++) memset(screen.px + (size_t)i * screen.w + r.x, 0, r.w * sizeof *screen.px);
        scale_draw(&scale, picture, screen.px, screen.w, { x, y, right - x + 1, end - y + 1 });
    }
    desk_panel(&screen, &load);
    return r;
}

// ---- the monitor

static void show(struct rect r)                                // the panel is in it before anybody sees it: no blinking
{
    static struct rect p;                                      // where the panel is, once it was there
    bool behind = !p.w || (r.x < p.x + p.w && p.x < r.x + r.w && r.y < p.y + p.h && p.y < r.y + r.h);
    if (stats && behind) p = panel();
    screen_show(r);
}

static void show_all(void)
{
    memset(screen.px, 0, (size_t)screen.w * screen.h * sizeof *screen.px);
    scale_draw(&scale, picture, screen.px, screen.w, (struct rect){ 0, 0, vnc.w, vnc.h });
    show((struct rect){ 0, 0, screen.w, screen.h });
}

static struct desk desk;
static struct shell shell;
static struct found listed[SERVERS + 1];                       // the servers on the desktop, as somebody sees them who clicks
static struct canvas still, behind;                            // the desktop without what moves; and only what is behind the first window
static unsigned rate;                                          // KB/s from the server
static bool there;                                             // the desktop is on the monitor. When a connection ends, the last picture stays for a moment
static bool starting = true;                                   // the first seconds: the cat, and not yet the desktop

static const struct canvas *wall(int step, bool trouble)       // a picture for what goes on
{
#ifdef WIFI
    static const struct { const uint8_t *at, *end; } art[] = { { art_alone, art_end } };       // the others show a network port, or a cable
    const int i = 0;
#else
    static const struct { const uint8_t *at, *end; } art[] = { { art_cable, art_look }, { art_look, art_connect }, { art_connect, art_end } };
    const int i = step >= 3 ? 2 : step == 0 && trouble ? 0 : 1;
#endif
    static struct canvas ready[sizeof art / sizeof *art];
    struct canvas *c = &ready[i];
    static uint32_t *room;                                     // for all of them at once: then the memory in use does not grow later
    const size_t pixels = (size_t)screen.w * screen.h;
    if (!room) room = (uint32_t *)malloc(sizeof art / sizeof *art * pixels * sizeof *room);
    if (!c->w) {                                               // each is unpacked once, when it is needed
        *c = { room ? room + i * pixels : NULL, screen.w, screen.h };
        if (c->px && !paint_picture(c, art[i].at, art[i].end - art[i].at)) c->px = NULL;
    }
    return c->px ? c : NULL;
}

static void move(void)                                         // several times a second while something goes on, and for each move of the mouse
{
    struct rect r[DESK_MOVES] = { { 0, 0, screen.w, screen.h } };
    static bool begun;                                         // the cat is on the monitor: from now on only the bar grows
    if (starting) {
        desk_start(&screen, (unsigned)(ms() - began), !begun);
        begun = true;
    }
    else desk_move(&screen, &still, &desk, &shell, now(), r);
    for (struct rect &one : r) if (one.w) screen_show(one);
}

static void paint(void)                                        // all of the desktop
{
    struct rect r[DESK_MOVES];
    if (still.px && behind.px) {
        desk_draw(&still, &behind, &desk, &shell);
        memcpy(screen.px, still.px, (size_t)screen.w * screen.h * sizeof *still.px);
        desk_move(&screen, &still, &desk, &shell, now(), r);
    } else {                                                   // no memory: then nothing moves, and nobody can click
        shell.all = true;
        desk_draw(&screen, &screen, &desk, &shell);
    }
    screen_show({ 0, 0, screen.w, screen.h });
}

static bool connected(void) { return vnc.ready && !another; }     // to the one that we want: the last one may need a moment to end

static bool same(const struct found &a, const struct found &b) { return !memcmp(a.address, b.address, 4) && a.port == b.port; }

static void list_servers(void)
{
    desk.servers = listed;
    desk.current = -1;
    desk.count = seen_count;
    memcpy(listed, seen, seen_count * sizeof *seen);
    bool known = !home.port;                                   // the one in vnc.txt, too: so that somebody can come back to it
    for (int i = 0; i < seen_count; i++) known |= same(seen[i], home);
    if (!known) listed[desk.count++] = home;
    for (int i = 0; connected() && i < desk.count; i++) if (same(listed[i], chosen)) desk.current = i;
}

static void waiting(void)                                      // the desktop with all that is new
{
    static struct situation s;
    static char name[sizeof vnc.name];
    char said[sizeof told];
#ifdef WIFI
    s = { network.wifi, "", "", "", connected(), connected() && complete, (unsigned)((ms() - since) / 1000) };
#else
    bool cable = network.cable || ms() - began < 5000;         // the port needs some seconds to see that there is one
    s = { network.port, cable, "", "", "", connected(), connected() && complete, (unsigned)((ms() - since) / 1000) };
#endif
    text(s.address, sizeof s.address, "%s", network.address);
    text(s.server, sizeof s.server, "%s", server);
    text(s.reason, sizeof s.reason, "%s", reason);
    text(name, sizeof name, "%s", connected() ? vnc.name : "");
    waiting_words(&desk.words, &conf, &s, said, sizeof said);
    starting = !*s.address && desk.words.trouble != STUCK && ms() - began < 5000;
    news = false;
    if (starting && !stats) return move();
    starting = false;
    if (!still.px) still = { (uint32_t *)malloc((size_t)screen.w * screen.h * sizeof *still.px), screen.w, screen.h };
    if (!behind.px) behind = { (uint32_t *)malloc((size_t)screen.w * screen.h * sizeof *still.px), screen.w, screen.h };
    desk.wall = wall(desk.words.step, desk.words.trouble == STUCK);
    desk.address = s.address;
    desk.seconds = s.seconds;
#ifdef WIFI
    desk.wifi = s.wifi, desk.network = conf.wifi;
#else
    desk.port = s.port, desk.cable = s.cable;
#endif
    desk.fixed = conf.fixed;
    desk.received = net_bytes(), desk.rate = rate;
    desk.looking = look_again, desk.nobody = nobody;
    desk.connected = s.connected, desk.ready = s.complete, desk.view_only = conf.view_only;
    desk.mistake = *conf.error;
    desk.name = name, desk.w = vnc.w, desk.h = vnc.h;
    desk.load = stats ? &load : NULL;
    list_servers();
    shell_news(&shell);
    shell.pointer = mouse.there;
    shell_pointer(&shell, &desk, mouse.x, mouse.y, there ? shell.buttons : 0);         // something else may be under it now
    paint();
    there = still.px && behind.px;
    if (strcmp(said, told)) say("on the screen: %s", strcpy(told, said));              // once, and when it is really there
}

// ---- what the VNC client needs from us

static bool go_on(void)                                        // before each wait for the server. false: it is over
{
    static uint64_t bytes;
    static int unanswered;                                     // questions. A drawing that takes long must not end the connection
    if (bytes != net_bytes()) bytes = net_bytes(), heard = ms(), unanswered = 0;
    if (!vnc.ready && after(since + 10000)) stop = "it takes too long to log in";
    if (vnc.ready && unanswered > 1 && after(heard + 12000)) stop = "the server stopped answering";
    if (another) stop = "another server was chosen";
    if (stop) return false;
    if (vnc.ready && after(heard + 4000) && after(asked + 4000)) {                     // nothing moves on its screen, or it is gone:
        asked = ms(), unanswered++;                                                    // ask for one pixel
        rfb_ask(&vnc, false, (struct rect){ 0, 0, 1, 1 });
    }
    return true;
}

static bool host_read(void *, void *to, size_t n) { return net_read(to, n, go_on); }

static bool host_write(void *, const void *from, size_t n)
{
    const char *why = net_write(from, n);
    if (why && !stop) stop = why;
    return !why;
}

static void host_random(void *, void *to, size_t n)
{
    CBcmRandomNumberGenerator source;
    for (uint8_t *p = (uint8_t *)to; n--;) *p++ = source.GetNumber() >> 8;
}

static uint32_t *host_size(void *, int w, int h)
{
    let_others();                                              // first: all is still as it was. A server may send thousands of sizes
    if (!vnc.ready) sizes = 0;
    if (++sizes > 50) {
        stop = "the size of its screen changes without end";
        return NULL;
    }
    if ((int64_t)w * h > LARGEST || !scale_init(&scale, w, h, screen.w, screen.h)) return NULL;
    memset(picture, 0, (size_t)w * h * sizeof *picture);
    missing = (int64_t)w * h;
    complete = false;
    resized = ms();
    return picture;
}

static void host_drawn(void *, struct rect r)
{
    if (complete && !drawn) return let_others();               // the desktop is there: the picture is kept in memory only
    if (complete) show(scale_draw(&scale, picture, screen.px, screen.w, r));
    else missing -= (int64_t)r.w * r.h;
    let_others();
}

static bool controls(void) { return vnc.ready && drawn && !conf.view_only; }

static void tell_server(int x, int y, int buttons)
{
    scale_back(&scale, x, y, &x, &y);
    told_server = { x, y, buttons };
    rfb_pointer(&vnc, x, y, buttons);
}

static void let_go(void)                                       // before the monitor shows something else: nothing stays pressed on the one side,
{                                                              // and what is still down does nothing on the other
    keys_let_go(&keys);
    if (controls() && told_server.buttons) rfb_pointer(&vnc, told_server.x, told_server.y, 0);
    told_server.buttons = 0;
    muted = mouse.buttons;
}

// The monitor shows something else now, and learns which of Shift, Ctrl and Alt are down. A hand needs a moment to see it: what it presses
// within these ms was meant for the side before
static void go_on_with(unsigned pause)
{
    keys_go_on(&keys, now(), pause);
    early = ms() + pause;
}

static void show_remote(void)
{
    const bool new_here = !drawn, by_hand = new_here && wish == ASKED;
    if (new_here) let_go();
    drawn = true;
    there = starting = false;
    picked = false;
    wish = COMES;                                              // when this connection ends, the next one shows its picture, too
    *told = 0;
    show_all();
    if (new_here) go_on_with(500);                             // a second click on "Show it" is not for the other computer
    say("PICTURE on the screen: %s, \"%s\", %dx%d shown as %dx%d", server, vnc.name, vnc.w, vnc.h, scale.dw, scale.dh);
    if (by_hand && mouse.there && controls()) tell_server(mouse.x, mouse.y, 0);          // its pointer comes to the hand
}

static bool shows_itself(void) { return wish != STAY && !shell.buttons; }              // never while somebody drags a window

static void host_updated(void *)
{
    sizes = 0;
    if (another || complete || (missing > 0 && !after(resized + 5000))) return;
    complete = news = true;
    if (drawn || shows_itself()) show_remote();
    else say("the picture of %s is ready, \"%s\", %dx%d", server, vnc.name, vnc.w, vnc.h);
}

// ---- the connection

static bool searches(void) { return !strncmp(conf.server, "find", 4) && (!conf.server[4] || conf.server[4] == ' '); }

static void ask_network(bool begin)                            // one after the other: the answers would come to both
{
    while (begin && asking) let_others(20);
    asking = begin;
}

static int servers(const char *name, struct found *list)       // at most SERVERS; and the desktop gets them, too
{
    ask_network(true);
    int count = net_servers(name, list, SERVERS);
    ask_network(false);
    memcpy(seen, list, count * sizeof *seen);
    seen_count = count;
    if (count) nobody = false;
    news = true;
    return count;
}

static void name_server(const struct found &f)
{
    text(server, sizeof server, "%s (%d.%d.%d.%d:%d)", f.name, f.address[0], f.address[1], f.address[2], f.address[3], f.port);
}

static bool choose(uint8_t address[4], int *port)              // vnc.txt names a server, or says "find" or "find NAME"; or somebody has clicked
{
    struct found f[SERVERS + 1];
    chosen = { };                                              // a click counts from now on, also one on the last server
    *port = conf.port;
    if (pick.port) {                                           // a click means this address: anybody can say that he has the same name, and
        chosen = pick;                                         // would get our password
        memcpy(address, chosen.address, 4);
        *port = chosen.port;
        name_server(chosen);
        return true;
    }
    if (!searches()) {
        text(server, sizeof server, "%s:%d", conf.server, conf.port);
        ask_network(true);
        bool known = net_lookup(conf.server, address);
        ask_network(false);
        if (!known) {
            text(reason, sizeof reason, "There is no computer with this name");
            return false;
        }
        text(home.name, sizeof home.name, "%s", conf.server);
        memcpy(home.address, address, 4);
        home.port = conf.port;
        chosen = home;
        return true;
    }
    const char *name = conf.server[4] ? conf.server + 5 : "";
    int count = servers(name, f), at = -1;
    for (int i = count - 1; i >= 0; i--) if (!*name || find_same_name(name, f[i].name)) at = i;
    if (last.port) f[count++] = last;                          // nobody announces a server now? Then where it was
    if (at < 0 && last.port && (!*name || find_same_name(name, last.name))) at = count - 1;
    if (at >= 0) {
        chosen = f[at];
        memcpy(address, chosen.address, 4);
        *port = chosen.port;
        name_server(chosen);
        return true;
    }
    *server = 0;
    if (count) text(reason, sizeof reason, "There is \"%s\", but not \"%s\"", f[0].name, name);
    else text(reason, sizeof reason, "No VNC server has announced itself on this network yet. Not every one does that: "
                                     "then write its address into vnc.txt");
    return false;
}

static bool log_in(void)                                       // false: no connection, see reason
{
    static const struct rfb_host host = { NULL, host_read, host_write, host_random, host_size, host_drawn, host_updated };
    uint8_t address[4];
    int port;
    retry = ms() + 2000;
    another = false;
    if (!choose(address, &port) || another) return false;
    text(own, sizeof own, "%s", network.address);
    const char *why = net_connect(address, port);
    if (!why && another) {
        net_close();
        return false;
    }
    if (!why) {
        uint64_t waiting_since = since;
        stop = NULL;
        since = ms();                                          // for go_on()
        if (rfb_start(&vnc, &host, conf.user, conf.password)) {
            if (!another) return true;
            rfb_end(&vnc);
        }
        since = waiting_since;
        net_close();
        bool silent = vnc.refused && !vnc.answered && stop;    // it has the password, and said nothing until our patience was over
        if (silent) text(vnc.error, sizeof vnc.error, "The server got the password, but gives no answer");
        retry = ms() + (vnc.refused && !silent ? 30000 : 2000);        // many servers lock out who tries too often
    }
    if (why || *vnc.error) text(reason, sizeof reason, "%s", why ? why : vnc.error);
    else text(reason, sizeof reason, "It does not speak VNC with us: %s", stop ? stop : "it closed the connection");
    return false;
}

static void stay_connected(void)                               // until it is over
{
    char name[sizeof server];                                  // when another one is chosen, that one is in "server"
    text(name, sizeof name, "%s", server);
    *reason = 0;
    last = chosen;
    news = true;
    since = ms();
    say("connected to %s, \"%s\"%s", name, vnc.name, conf.view_only ? ", view only" : "");
    while (rfb_message(&vnc)) { }
    const char *why = stop ? stop : *vnc.error ? vnc.error : "the server closed the connection";
    say("connection to %s ended after %u s: %s", name, (unsigned)((ms() - since) / 1000), why);
    text(reason, sizeof reason, "%c%s", *why >= 'a' && *why <= 'z' ? *why - 32 : *why, why + 1);
    rfb_end(&vnc);
    net_close();
    if (drawn) {
        let_go();
        go_on_with(1000);                                      // who works there needs a moment to see that it is gone
    }
    drawn = complete = false;                                  // if the desktop is there, it stays and says why
    news = true;
    since = ms();
    retry = since + 1000;
}

static void look(void)                                         // at the network port, and says what has changed
{
#ifdef WIFI
    static const char *const words[] = { "starts", "has no files on the card", "its chip does not answer", "looks for it", "is not there",
                                         "has no WPA2", "joins", "refuses us", "joined" };
    static struct network old = { WIFI_STARTS, false, "?" };
    network = net_state();
    if (*conf.wifi && (network.wifi != old.wifi || strcmp(network.address, old.address)))
        say("network: Wi-Fi \"%s\": %s, address %s", conf.wifi, words[network.wifi], *network.address ? network.address : "none");
#else
    static struct network old = { false, false, "?" };
    network = net_state();
    if (network.cable != old.cable || strcmp(network.address, old.address))
        say("network: %s, cable %s, address %s", network.port ? "Ethernet" : "no Ethernet port", network.cable ? "in" : "out",
            *network.address ? network.address : "none");
#endif
    old = network;
}

class Connection : public CTask
{
public:
    Connection(void) : CTask(256 * 1024) { SetName("vnc"); }
    void Run(void) override
    {
        for (;; let_others(20)) {
            look();
            if (*conf.error || !network.cable || !*network.address || !after(retry)) continue;
            char before[sizeof reason];
            text(before, sizeof before, "%s", reason);
            if (log_in()) stay_connected();
            else if (!another) failed(strcmp(before, reason));
            if (!another) continue;
            name_server(pick.port ? pick : home);              // somebody clicked meanwhile: on to that one
            *reason = 0;
            retry = 0;
        }
    }

private:
    void failed(bool other_reason)
    {
        if (other_reason) say("no picture: %s%s%s", server, *server ? ": " : "", reason);
        if (wish == ASKED) wish = picked ? STAY : COMES;       // who chose a server reads why, and may go on with something else
        picked = false;
        news = true;
    }
};

class Look : public CTask                                      // for servers, when somebody clicks: the connection may be busy with its server
{
public:
    void Run(void) override
    {
        SetName("look");
        for (;; let_others(100)) {
            if (!look_again) continue;
            struct found list[SERVERS];
            if (network.cable && *network.address) nobody = !servers("", list);
            look_again = false;
            news = true;
        }
    }
};

// ---- keyboard and mouse

static void look_for_servers(void)
{
    static Look *task;
    if (!task) task = new Look;
    look_again = news = true;
}

static void go_to(const struct found &f)                       // somebody has clicked on this server
{
    wish = ASKED;
    picked = true;
    retry = 0;
    const bool this_one = same(f, chosen) && !another;         // it is connected, or on its way, or it was the last one
    if (same(f, home)) pick = { };
    else pick = f;                                             // and if it is gone, no other one takes its place
    if (this_one) return;
    another = news = true;
    *reason = 0;
    name_server(f);
}

static void turn_stats(void *)
{
    stats = !stats;
    if (stats) {
        measure();
        say("CPU %u%%, %u C, RAM %u/%u MB, NET %u KB/s; %u KB used", load.cpu, load.celsius, load.used, load.memory, load.rate, memory_used());
    }
    if (drawn && complete) show_all();
    else if (!drawn) waiting();
}

static void answer(enum ask what)                              // what a hand on the desktop has asked for
{
    if (shell.used && wish == COMES) wish = STAY;              // it is in use: the remote screen does not come by itself any more
    shell.used = false;
    switch (what) {
    case ASK_NOTHING: break;
    case ASK_SERVER: go_to(listed[shell.row]); break;
    case ASK_LOOK: look_for_servers(); break;
    case ASK_PICTURE: wish = ASKED; break;
    case ASK_PANEL: turn_stats(NULL); break;
    }
}

static void send_key(void *, uint32_t keysym, bool down)
{
    if (there) answer(shell_key(&shell, &desk, keysym, down));
    else if (controls()) rfb_key(&vnc, keysym, down);
}

static void send_pointer(void *, int x, int y, int buttons)
{
    if (!after(early)) muted |= buttons;
    muted &= buttons;
    buttons &= ~muted;
    if (there) {
        shell.pointer = mouse.there;                           // false: it was unplugged, and that is no click
        answer(shell_pointer(&shell, &desk, x, y, buttons));
    } else if (controls()) {
        tell_server(x, y, buttons);
    }
}

static void to_desktop(void *)                                 // Ctrl+Alt+D
{
    wish = STAY;
    if (!drawn) return;
    let_go();
    drawn = false;
    say("back to the desktop");
    waiting();
    go_on_with(0);                                             // no moment: it was this hand that came here
}

int view_shows(void) { return drawn ? SHOWS_REMOTE : starting ? SHOWS_START : SHOWS_DESKTOP; }

void view_remote(void)
{
    wish = ASKED;
    if (there && !(connected() && complete)) shell_open(&shell, WINDOW_SERVER);
}

// ---- the main loop

#ifdef WIFI
#define GONE "the Wi-Fi network is gone"
#else
#define GONE "the network cable is out"
#endif

static void every_second(void)
{
    static int offline;
    CCPUThrottle::Get()->SetOnTemperature();
    look();
    offline = network.cable && !strcmp(network.address, own) ? 0 : offline + 1;
    if (vnc.ready && offline >= 3) stop = network.cable ? "the address of this Pi has changed" : GONE;
    if (stats) measure();
    static uint64_t then, bytes;
    rate = (net_bytes() - bytes) / (ms() - then + 1);
    then = ms(), bytes = net_bytes();
    if (conf.desktop && !*conf.error && !searches() && *network.address && !seen_count && !nobody) look_for_servers();
    if (!drawn) waiting();
    else if (stats) screen_show(panel());
}

static boolean rests(CTask *, const char *name, TTaskState state, TTaskFlags flags, void *)
{
#ifdef WIFI                                                    // these ask again and again, too. What they wait for comes with an interrupt
    static const char *const these[] = { "wifi", "wifireader", "wifitimer", "wpa_supplicant" };
    for (const char *one : these) if (!strcmp(name, one)) return TRUE;
#endif
    return state != TaskStateReady || flags == TaskFlagRunning || !strcmp(name, "net");    // that one always looks for more
}

void view(const struct settings *s)
{
    conf = *s;
    stats = s->stats;
    wish = s->desktop ? STAY : COMES;
    keys.key = send_key, keys.stats = turn_stats, keys.desk = to_desktop, mouse.send = send_pointer;
    if (!keys_init(&keys, s->keyboard)) {
        if (!*conf.error) text(conf.error, sizeof conf.error, "vnc.txt: there is no keyboard \"%s\"", s->keyboard);
        say("%s", conf.error);
        keys_init(&keys, "us");
    }
#ifdef WIFI
    if (*conf.wifi && !*conf.error && !wifi_country(conf.wifi_country)) {
        text(conf.error, sizeof conf.error, "vnc.txt: there are no radio rules for wifi_country = %s. Great Britain is GB", conf.wifi_country);
        say("%s", conf.error);
        *conf.wifi = 0;
    }
#endif
    picture = (uint32_t *)CMemorySystem::HeapAllocate((size_t)LARGEST * sizeof *picture, HEAP_ANY);
    while (!picture || !screen_open(s->width, s->height, s->rotate)) {
        say("monitor: there is no memory for the picture");
        let_others(10000);
    }
    char turned[40] = "";
    if (screen_turned) text(turned, sizeof turned, ", turned by %d degrees", screen_turned);
    say("monitor: %dx%d%s", screen.w, screen.h, turned);
    mouse_monitor(&mouse, screen.w, screen.h);
    mouse.turn = screen_turned;
    shell_start(&shell, screen.w, screen.h);
    since = began = ms();
    net_start(&conf);                                          // with a mistake in wifi_country the radio stays off
    usb_start(&keys);
    new Connection;
    CBcmWatchdog watchdog;
    uint64_t second = ms(), moved = second, moving = second + 50, painted = 0, alive = 0;
    for (int quiet = 0;; quiet++) {
        if (after(alive)) {                                    // if this program ever hangs, the Pi starts again. Not in every_second():
            watchdog.Start(15);                                // a slow processor comes there late, and that is no reason
            alive = ms() + 1000;
        }
        if (usb_events(&keys, &mouse)) quiet = 0;
        keys_repeat(&keys, now());
        if (mouse.moved && after(moved + 8)) {                 // a good mouse tells 1000 moves each second; 125 look the same
            mouse_flush(&mouse);
            moved = ms();
            quiet = 0;
        }
        if (!drawn && connected() && complete && shows_itself()) show_remote();
        if (!drawn && news) waiting();                         // also when the remote screen has just gone
        if (there && shell.pointer && !mouse.there) {          // the mouse was unplugged
            shell.pointer = false;
            shell_pointer(&shell, &desk, mouse.x, mouse.y, shell.buttons);
            shell.moved = true;
        }
        if (there && (shell.changed || shell.moved)) {
            quiet = 0;
            if (after(painted + 15)) {                         // a hand is faster than any monitor
                if (shell.changed) paint();
                else move();
                painted = ms();
            }
        }
        // A slow processor needs a second or more to draw the desktop. Then the others get as much time as that took, or a picture that comes in
        // many pieces would wait for one drawing after the other
        uint64_t start = ms();
        if (!drawn && (starting || (there && desk_busy(&desk))) && after(moving)) {
            move();
            moving = ms() + (ms() - start > 50 ? ms() - start : 50);
            quiet = 0;
        }
        start = ms();
        if (after(second)) {
            every_second();
            second += (ms() - second) / 1000 * 1000 + 1000;
            if (second < 2 * ms() - start) second = 2 * ms() - start;
            quiet = 0;
        }
        let_others();
        if (quiet < 4 || !CScheduler::Get()->EnumerateTasks(rests, NULL)) continue;    // a packet goes through several hands
        uint64_t rest = CTimer::GetClockTicks64();
        net_sleep();
        rested += CTimer::GetClockTicks64() - rest;
        quiet = 0;
    }
}
