// A hand on the desktop: what each click, drag and key does, on monitors of several sizes. How it looks: test/desk.c and just prove.
#define _GNU_SOURCE
#include "../src/core/desk.h"
#include <stdio.h>
#include <string.h>

#ifdef RASPBERRY_PI_OS                                         // one program for the cable and the Wi-Fi, and with its own words for them
#define NET .online = true, .network = { "The cable is in", "The Ethernet port works", "" }
#elif defined WIFI                                             // for a Pi without a network port
#define NET .wifi = WIFI_JOINED, .network = "cafe"
#else
#define NET .port = true, .cable = true
#endif

#ifdef RASPBERRY_PI_OS
#define AT(a, b, c, d) #a "." #b "." #c "." #d
#else
#define AT(a, b, c, d) { a, b, c, d }
#endif

static struct shell sh;
static struct desk d;
static const struct found two[] = { { "Anna\xe2\x80\x99s Mac", AT(192, 0, 2, 20), 5900 }, { "Demo", AT(192, 0, 2, 21), 5901 } };
static int failed, w, h;

static void check(const char *what, bool good)
{
    if (!good) printf("FAILED %s, on %dx%d\n", what, w, h), failed = 1;
}

static void begin(void)
{
    d = (struct desk){ .words = { .title = "Waiting for the remote screen", .lines = { "Demo", "Connecting" }, .count = 2, .step = 2 },
                       .address = "192.0.2.10", NET, .servers = two, .count = 2, .current = -1 };
    shell_start(&sh, w, h);
    sh.pointer = true;
}

static enum ask to(int x, int y, int buttons) { return shell_pointer(&sh, &d, x, y, buttons); }

static void middle(struct spot at, int *x, int *y)
{
    const struct rect r = spot_place(&sh, &d, at);
    check("it has a place", r.w > 0 && r.h > 0);
    *x = r.x + r.w / 2, *y = r.y + r.h / 2;
}

static enum ask click(enum part part, int n)
{
    int x, y;
    middle((struct spot){ part, n }, &x, &y);
    enum ask ask = to(x, y, 0);
    check("nothing before the click", ask == ASK_NOTHING && sh.over.part == part && sh.over.n == n);
    ask = to(x, y, 1);
    check("nothing before the finger is up", ask == ASK_NOTHING);
    return to(x, y, 0);
}

static struct rect at(int n) { return window_layout(&sh, &d, n).r; }

static void windows(void)
{
    begin();
    check("one window at the start", shell_front(&sh) == WINDOW_SERVER && !sh.used);
    for (int i = 0; i < DOCK_ICONS; i++) {
        click(SPOT_TILE, i);
        check("the dock opens a window, or brings it to the front", shell_front(&sh) == i && at(i).h > 0);
    }
    check("somebody has used it", sh.used);

    const struct rect before = at(WINDOW_PICTURE);
    int x, y;
    middle((struct spot){ SPOT_TITLE, WINDOW_PICTURE }, &x, &y);
    to(x, y, 1);
    to(x - 40, y - 30, 1);
    check("a drag", at(WINDOW_PICTURE).x == before.x - 40 && at(WINDOW_PICTURE).y == before.y - 30);
    for (int i = 0; i < 4; i++) {
        to(i & 1 ? 0 : w - 1, i & 2 ? 0 : h - 1, 1);
        const struct rect r = at(WINDOW_PICTURE), dock = dock_place(&sh);
        const int seen = (r.x + r.w < w ? r.x + r.w : w) - (r.x > 0 ? r.x : 0);
        check("never lost", seen >= 40 && r.y > 0 && r.y < dock.y);
    }
    to(x, y, 1);
    check("it comes back to the hand", at(WINDOW_PICTURE).x == before.x && at(WINDOW_PICTURE).y == before.y);
    to(x, y, 0);
    to(x + 50, y, 0);
    check("a drag ends", at(WINDOW_PICTURE).x == before.x);

    click(SPOT_ENLARGE, WINDOW_PICTURE);
    check("large", at(WINDOW_PICTURE).w == w && at(WINDOW_PICTURE).h > h / 2);
    click(SPOT_ENLARGE, WINDOW_PICTURE);
    check("and back", !memcmp(&(struct rect){ at(WINDOW_PICTURE).x, at(WINDOW_PICTURE).y, at(WINDOW_PICTURE).w, at(WINDOW_PICTURE).h }, &before, sizeof before));
    click(SPOT_MINIMISE, WINDOW_PICTURE);
    check("into the dock", !at(WINDOW_PICTURE).h && sh.windows[WINDOW_PICTURE].open && shell_front(&sh) == WINDOW_SERVER);
    click(SPOT_TILE, WINDOW_PICTURE);
    check("and out of it", at(WINDOW_PICTURE).x == before.x && shell_front(&sh) == WINDOW_PICTURE);
    click(SPOT_CLOSE, WINDOW_PICTURE);
    check("closed", !at(WINDOW_PICTURE).h && !sh.windows[WINDOW_PICTURE].open);

    middle((struct spot){ SPOT_CLOSE, WINDOW_SERVER }, &x, &y);
    to(x, y, 1);
    to(w / 2, h / 2, 1);
    to(w / 2, h / 2, 0);
    check("who changes his mind closes nothing", at(WINDOW_SERVER).h);
    to(x, y, 4);
    to(x, y, 0);
    check("only the left button counts", at(WINDOW_SERVER).h);
}

static void front(void)
{
    begin();
    click(SPOT_TILE, WINDOW_NETWORK);
    const struct rect r = at(WINDOW_SERVER);
    to(r.x + 3, r.y + r.h / 2, 0);
    to(r.x + 3, r.y + r.h / 2, 1);
    check("a click brings a window to the front", shell_front(&sh) == WINDOW_SERVER);
    to(r.x + 3, r.y + r.h / 2, 0);
    sh.changed = sh.all = false;
    to(2, h - 2, 0);
    to(3, h - 2, 0);
    check("a pointer that moves over nothing draws nothing new", !sh.changed && !sh.all && sh.moved);
}

static bool apart(int a, int b)
{
    const struct rect p = at(a), q = at(b);
    return p.x >= q.x + q.w || q.x >= p.x + p.w || p.y >= q.y + q.h || q.y >= p.y + p.h;
}

static void places(void)
{
    begin();
    d.count = 1, d.connected = d.ready = true, d.name = "Demo", d.words.step = 4;
    for (int i = 0; i < DOCK_ICONS; i++) shell_open(&sh, i);
    const struct rect dock = dock_place(&sh);
    for (int i = 0; i < DOCK_ICONS; i++) {
        const struct rect r = at(i);
        check("a new window is all on the monitor", r.h && r.x >= 0 && r.x + r.w <= w && r.y + r.h <= h);
        check("and not over the dock", r.x + r.w <= dock.x || r.x >= dock.x + dock.w || r.y + r.h <= dock.y);
        for (int k = 0; k < i; k++) check("and not over another one", apart(i, k));
    }
    d.nobody = true, d.count = 0;                              // the button does not move when a server is found
    const struct rect before = spot_place(&sh, &d, (struct spot){ SPOT_LOOK, WINDOW_SERVER });
    for (d.count = 1; d.count <= 2; d.count++) {
        const struct rect r = spot_place(&sh, &d, (struct spot){ SPOT_LOOK, WINDOW_SERVER });
        check("\"Look again\" stays where it is", h < 480 || (r.w && r.x == before.x && r.y == before.y));
    }
}

static bool says(const struct page *p, const char *what)
{
    bool found = strcasestr(p->title, what);
    for (int i = 0; i < p->count; i++) found |= strcasestr(p->lines[i], what) != NULL;
    return found;
}

static void network(void)                                      // the first icon of the dock and its window
{
    struct page p;
#ifdef RASPBERRY_PI_OS
    for (int i = 0; i < 4; i++) {
        begin();
        d.wireless = i & 1, d.online = i & 2;
        d.network[0] = "One", d.network[1] = "Two", d.network[2] = i ? "Three" : "";
        if (!d.online) d.address = "";
        desk_page(&p, &d, &sh, WINDOW_NETWORK);
        check("its words are those of the program", !strcmp(p.title, "One") && !strcmp(p.lines[0], "Two") && says(&p, "Three") == !!i);
        check("what came in, if something can", says(&p, "Received") == d.online);
        desk_page(&p, &d, &sh, WINDOW_ADDRESS);
        check("where an address would come from", d.online || (says(&p, "Wi-Fi") == d.wireless && says(&p, "cable") == !d.wireless));
    }
#elif defined WIFI
    static const char *const names[] = { "", "cafe", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW" };
    for (int i = 0; i < 3 * 2 * (WIFI_JOINED + 1); i++) {      // each state, with each name, and with a mistake in vnc.txt
        begin();
        d.network = names[i % 3], d.mistake = i / 3 % 2, d.wifi = i / 6;
        const bool joined = *d.network && d.wifi == WIFI_JOINED;
        if (!joined) d.address = "";
        for (int n = 0; n < WINDOWS; n++) {
            desk_page(&p, &d, &sh, n);
            check("no window speaks of a cable", !says(&p, "cable") && !says(&p, "ethernet") && !says(&p, "wired") && !says(&p, "plug"));
        }
        desk_page(&p, &d, &sh, WINDOW_NETWORK);
        check("the name of the network", !*d.network || says(&p, d.network));
        check("what goes on", says(&p, "Wi-Fi") && says(&p, "In the Wi-Fi network") == joined && says(&p, "Received") == joined);
        check("where the network's name belongs", *d.network || says(&p, d.mistake ? "Remote screen" : "wifi_country"));
        click(SPOT_TILE, WINDOW_NETWORK);
        const struct rect r = at(WINDOW_NETWORK);
        check("all of it is on the monitor", r.h && r.x >= 0 && r.x + r.w <= w && r.y + r.h <= h);
        const struct layout l = window_layout(&sh, &d, WINDOW_NETWORK);
        const struct size s = size_of(w, h);
        int y = l.words;
        for (int k = 0; k < p.count; k++) y = desk_words(NULL, 0, y, l.room, S(TEXT), S(LINE), h, 0, p.lines[k]);
        check("and all of its words", y - S(LINE) <= l.end);
    }
#else
    for (int i = 0; i < 3; i++) {
        begin();
        d.port = i, d.cable = i > 1;
        desk_page(&p, &d, &sh, WINDOW_NETWORK);
        check("what goes on", says(&p, i ? "cable" : "Ethernet") && says(&p, "Received") == !!i);
        for (int n = 0; n < WINDOWS; n++) {
            desk_page(&p, &d, &sh, n);
            check("no window speaks of Wi-Fi", !says(&p, "Wi-Fi"));
        }
    }
#endif
}

static void changes(void)                                      // of the list, while a hand is on it
{
    static const struct found more[] = { { "Aaa", AT(192, 0, 2, 19), 5900 }, { "Demo", AT(192, 0, 2, 21), 5901 }, { "Demo", AT(192, 0, 2, 22), 5901 } };
    int x, y;
    begin();
    d.count = 1;
    middle((struct spot){ SPOT_ROW, 0 }, &x, &y);
    to(x, y, 1);
    d.servers = more;
    to(x, y, 1);
    check("a click counts only for the server that was pressed", to(x, y, 0) == ASK_NOTHING);
    check("the next one is for the new one", click(SPOT_ROW, 0) == ASK_SERVER && sh.row == 0);
    to(x, y, 1);
    d.looking = true;
    check("other news do no harm to a click", to(x, y, 0) == ASK_SERVER);
    begin();
    middle((struct spot){ SPOT_ROW, 1 }, &x, &y);
    to(x, y, 1);
    d.count = 1;
    check("a server that has gone meanwhile", to(x, y, 0) == ASK_NOTHING);
    begin();
    d.servers = more + 1;
    shell_key(&sh, &d, 0xff09, true);
    shell_key(&sh, &d, 0xff09, false);
    d.servers = more;
    check("the mark of the keyboard goes along with its server", shell_key(&sh, &d, 0xff0d, true) == ASK_SERVER && sh.row == 1);
    shell_key(&sh, &d, 0xff0d, false);
    d.servers = two, d.count = 1;
    check("or it goes with it", shell_key(&sh, &d, 0xff0d, true) == ASK_NOTHING && sh.focus.part == SPOT_NONE);
}

static void nothing(void)                                      // what is no click, and what offers none
{
    int x, y;
    begin();
    middle((struct spot){ SPOT_CLOSE, WINDOW_SERVER }, &x, &y);
    to(x, y, 1);
    sh.pointer = false;
    to(x, y, 0);
    check("the mouse is unplugged with a button down: no click", at(WINDOW_SERVER).h);
    begin();
    d.mistake = d.nobody = true;
    check("with a mistake in vnc.txt there is nobody to connect to", at(WINDOW_SERVER).h && !spot_place(&sh, &d, (struct spot){ SPOT_ROW, 0 }).w &&
          !spot_place(&sh, &d, (struct spot){ SPOT_LOOK, WINDOW_SERVER }).w);
}

static void asks(void)
{
    begin();
    check("a click on a server", click(SPOT_ROW, 1) == ASK_SERVER && sh.row == 1);
    check("look again", click(SPOT_LOOK, WINDOW_SERVER) == ASK_LOOK);
    d.looking = true;
    check("not twice at once", !spot_works(&d, (struct spot){ SPOT_LOOK, WINDOW_SERVER }));
    click(SPOT_TILE, WINDOW_PICTURE);
    check("nothing to show yet", !spot_works(&d, (struct spot){ SPOT_SHOW, WINDOW_PICTURE }));
    int x, y;
    middle((struct spot){ SPOT_SHOW, WINDOW_PICTURE }, &x, &y);
    to(x, y, 1);
    check("such a button does nothing", to(x, y, 0) == ASK_NOTHING);
    d.connected = d.ready = true;
    check("show it", click(SPOT_SHOW, WINDOW_PICTURE) == ASK_PICTURE);
    d.count = 0;
    check("a server that is gone has no place", !spot_place(&sh, &d, (struct spot){ SPOT_ROW, 0 }).w);
}

static void menu(void)
{
    begin();
    click(SPOT_LOGO, 0);
    check("the menu", sh.menu);
    click(SPOT_LOGO, 0);
    check("a second click closes it", !sh.menu);
    click(SPOT_LOGO, 0);
    click(SPOT_ITEM, 0);
    check("About", !sh.menu && shell_front(&sh) == WINDOW_ABOUT);
    check("which cannot go into the dock", !spot_works(&d, (struct spot){ SPOT_MINIMISE, WINDOW_ABOUT }));
    click(SPOT_LOGO, 0);
    check("the panel", click(SPOT_ITEM, 2) == ASK_PANEL && !sh.menu);
    click(SPOT_CLOSE, WINDOW_SERVER);
    click(SPOT_LOGO, 0);
    check("the remote screen, which is not ready: the window says why", click(SPOT_ITEM, 1) == ASK_PICTURE && shell_front(&sh) == WINDOW_SERVER);
    int x, y;
    middle((struct spot){ SPOT_CLOSE, WINDOW_SERVER }, &x, &y);
    click(SPOT_LOGO, 0);
    to(w - 5, h - 5, 1);
    to(w - 5, h - 5, 0);
    check("a click beside it closes it, and does nothing else", !sh.menu && at(WINDOW_SERVER).h);
    middle((struct spot){ SPOT_LOGO, 0 }, &x, &y);
    to(x, y, 1);
    middle((struct spot){ SPOT_ITEM, 2 }, &x, &y);
    to(x, y, 1);
    check("down to a word in one go", to(x, y, 0) == ASK_PANEL && !sh.menu);
}

static enum ask key(uint32_t keysym)
{
    enum ask ask = shell_key(&sh, &d, keysym, true);
    shell_key(&sh, &d, keysym, false);
    return ask;
}

static void keyboard(void)
{
    enum { TAB = 0xff09, ENTER = 0xff0d, ESC = 0xff1b, LEFT = 0xff51, DOWN = 0xff54 };
    begin();
    check("Enter alone does nothing", key(ENTER) == ASK_NOTHING && !sh.used);
    check("letters do nothing", key('a') == ASK_NOTHING && !sh.used);
    key(TAB);
    check("Tab: somebody is there", sh.used);
    check("Tab: the first server", key(ENTER) == ASK_SERVER && sh.row == 0);
    key(DOWN);
    check("Down: the second one", key(ENTER) == ASK_SERVER && sh.row == 1);
    key(LEFT);
    key(LEFT);
    check("Left goes around: the kitten", key(ENTER) == ASK_NOTHING && sh.menu);
    key(DOWN);
    key(DOWN);
    check("the menu", key(ENTER) == ASK_PANEL && !sh.menu);
    key(LEFT);
    shell_key(&sh, &d, ENTER, true);
    check("Enter that stays down opens the menu, and goes no further", sh.menu && shell_key(&sh, &d, ENTER, true) == ASK_NOTHING && sh.menu);
    shell_key(&sh, &d, ENTER, false);
    key(ESC);
    check("Esc closes it", !sh.menu);
    for (int i = 0; i < 100; i++) key(TAB);
    check("Tab never ends", sh.focus.part != SPOT_NONE);
}

int main(void)
{
    static const int sizes[][2] = { { 640, 400 }, { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1920, 1080 }, { 1080, 1920 }, { 3840, 2160 } };
    const int n = sizeof sizes / sizeof *sizes;
    static const struct { const char *what; void (*test)(void); } all[] = { { "windows", windows }, { "which is in front", front },
        { "what the program is asked for", asks }, { "where they open", places }, { "the network", network }, { "a new list under the hand", changes },
        { "what is no click", nothing }, { "the menu", menu }, { "the keyboard", keyboard } };
    for (size_t t = 0; t < sizeof all / sizeof *all; t++) {
        const int before = failed;
        failed = 0;
        for (int i = 0; i < n; i++) w = sizes[i][0], h = sizes[i][1], all[t].test();
        if (!failed) printf("ok %s, on %d monitors\n", all[t].what, n);
        failed |= before;
    }
    return failed;
}
