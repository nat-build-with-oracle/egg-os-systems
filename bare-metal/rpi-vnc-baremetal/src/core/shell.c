// The desktop of Cat Lab OS under a hand: where its windows, icons and buttons are, and what a click on them does. desk.c draws them.
// A button does what it says when the finger comes up on it, as on a Mac: who has changed his mind moves away first.
#include "desk.h"
#include <string.h>

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }
static bool in(struct rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

// ---- where everything is

struct size size_of(int w, int h) { return w * 9 < h * 16 ? (struct size){ w, 1280 } : (struct size){ h, 720 }; }

struct rect dock_place(const struct shell *sh)
{
    const struct size s = size_of(sh->w, sh->h);
    const int w = DOCK_ICONS * S(58) + (DOCK_ICONS + 1) * S(18), h = S(98);
    return (struct rect){ (sh->w - w) / 2, sh->h - h - S(12), w, h };
}

struct rect tile_place(const struct shell *sh, int i)
{
    const struct size s = size_of(sh->w, sh->h);
    const struct rect r = dock_place(sh);
    return (struct rect){ r.x + S(18) + i * (S(58) + S(18)), r.y + S(10), S(58), S(58) };
}

struct rect menu_place(const struct shell *sh)
{
    const struct size s = size_of(sh->w, sh->h);
    return (struct rect){ S(8), S(BAR + 4), S(290), MENU_ITEMS * S(30) + 2 * S(6) };
}

// A window can be pushed far to the side, but so much of its title stays that a hand can bring it back
static struct rect kept(const struct shell *sh, struct rect r)
{
    const struct size s = size_of(sh->w, sh->h);
    r.x = most(least(r.x, sh->w - S(110)), S(110) - r.w);
    r.y = most(least(r.y, dock_place(sh).y - S(TITLE)), S(BAR));
    return r;
}

struct layout window_layout(const struct shell *sh, const struct desk *d, int n)
{
    const struct size s = size_of(sh->w, sh->h);
    const struct window *w = &sh->windows[n];
    const int dock = dock_place(sh).y, wide = S(n == WINDOW_SERVER ? 540 : n == WINDOW_ABOUT ? 460 : 400);
    struct layout l = { .r = { w->x, w->y, wide, 0 } };
    if (!shell_sees(sh, n)) return l;
    const int most_high = w->large ? dock - S(14) - S(BAR) : dock - S(12) - S(118);
    if (w->large) l.r = (struct rect){ 0, S(BAR), sh->w, 0 };
    l.room = least(l.r.w - 2 * S(28), S(700));                 // longer lines are hard to read
    l.x = (l.r.w - l.room) / 2;
    if (n == WINDOW_ABOUT) l.x += S(96), l.room -= S(96);      // the kitten sits there

    struct page p;
    desk_page(&p, d, sh, n);
    int y = S(TITLE) + S(80);                                  // all of them in the window first
    for (int i = 0; i < p.count; i++) y = *p.lines[i] ? desk_words(NULL, 0, y, l.room, S(TEXT), S(LINE), sh->h, 0, p.lines[i]) : y + S(LINE) / 2;
    const bool server = n == WINDOW_SERVER, buttons = server ? !d->mistake : n == WINDOW_PICTURE;
    const int foot = server ? S(72) : S(22);                   // below all that
    const int button = buttons ? S(32) : 0;                    // above the servers: so they stay where they are when one more is found
    const int list = server && buttons && (d->count || d->nobody) ? S(36) : 0;
    l.count = server && buttons ? d->count : 0;
    int high = y - S(6) + button + list + l.count * S(ROW) + foot;
    for (; high > most_high && l.count; l.count--) high -= S(ROW);
    high = least(most(high, server ? S(286) : 0), most_high);
    if (w->large) high = most_high;
    if (high < S(120)) return l;
    l.r.h = high;
    if (!w->large) l.r = kept(sh, l.r);

    l.buttons = buttons || server ? least(y - S(6), high - foot - l.count * S(ROW) - list - button) : high - S(8);
    l.rows = l.buttons + button + list;
    l.label = l.rows - S(8);
    l.end = l.r.y + l.buttons - S(14);
    l.x += l.r.x, l.title = l.r.y + S(TITLE) + S(46), l.words = l.r.y + S(TITLE) + S(80);
    l.buttons += l.r.y, l.rows += l.r.y, l.label += l.r.y;
    if (server) l.way = (struct rect){ l.x, l.r.y + high - S(52), l.room, S(6) < 2 ? 2 : S(6) };
    return l;
}

struct rect spot_place(const struct shell *sh, const struct desk *d, struct spot at)
{
    static const struct rect none;
    const struct size s = size_of(sh->w, sh->h);
    if (at.part == SPOT_NONE) return none;
    if (at.part == SPOT_LOGO) return (struct rect){ S(6), 0, S(52) + paint_width("Cat Lab OS", 10, S(14), true), S(BAR) };
    if (at.part == SPOT_TILE) {
        const struct rect r = tile_place(sh, at.n), all = dock_place(sh);
        return (struct rect){ r.x - S(9), all.y, r.w + 2 * S(9), all.h };
    }
    if (at.part == SPOT_ITEM) {
        const struct rect r = menu_place(sh);
        return sh->menu ? (struct rect){ r.x + S(6), r.y + S(6) + at.n * S(30), r.w - 2 * S(6), S(30) } : none;
    }
    const struct layout l = window_layout(sh, d, at.part == SPOT_ROW ? WINDOW_SERVER : at.n);
    if (!l.r.h) return none;
    switch (at.part) {
    case SPOT_CLOSE: return (struct rect){ l.r.x + S(12), l.r.y + S(9), S(21), S(21) };
    case SPOT_MINIMISE: return (struct rect){ l.r.x + S(12) + S(21), l.r.y + S(9), S(21), S(21) };
    case SPOT_ENLARGE: return (struct rect){ l.r.x + S(12) + 2 * S(21), l.r.y + S(9), S(21), S(21) };
    case SPOT_TITLE: return (struct rect){ l.r.x, l.r.y, l.r.w, S(TITLE) };
    case SPOT_ROW: return at.n < l.count ? (struct rect){ l.x - S(10), l.rows + at.n * S(ROW), l.room + 2 * S(10), S(ROW) - S(2) } : none;
    case SPOT_LOOK: return at.n == WINDOW_SERVER && !d->mistake ? (struct rect){ l.x, l.buttons, S(120), S(32) } : none;
    case SPOT_SHOW:
        if (at.n == WINDOW_PICTURE) return (struct rect){ l.x, l.buttons, S(96), S(32) };
        return at.n == WINDOW_SERVER && !d->mistake && d->ready ? (struct rect){ l.x + S(132), l.buttons, S(96), S(32) } : none;
    default: return l.r;
    }
}

bool spot_works(const struct desk *d, struct spot at)
{
    if (at.part == SPOT_LOOK) return !d->looking;
    if (at.part == SPOT_SHOW) return d->ready;
    return !(at.n == WINDOW_ABOUT && (at.part == SPOT_MINIMISE || at.part == SPOT_ENLARGE));       // it has no icon to go to
}

bool spot_same(struct spot a, struct spot b) { return a.part == b.part && a.n == b.n; }

static bool hits(const struct shell *sh, const struct desk *d, struct spot at)
{
    return in(spot_place(sh, d, at), sh->x, sh->y) && spot_works(d, at);
}

static struct spot under_the_pointer(const struct shell *sh, const struct desk *d)
{
    static const struct spot none;
    const struct size s = size_of(sh->w, sh->h);
    if (!sh->pointer) return none;
    for (int i = 0; sh->menu && i < MENU_ITEMS; i++)
        if (hits(sh, d, (struct spot){ SPOT_ITEM, i })) return (struct spot){ SPOT_ITEM, i };
    if (hits(sh, d, (struct spot){ SPOT_LOGO, 0 })) return (struct spot){ SPOT_LOGO, 0 };
    if (sh->y < S(BAR)) return none;
    for (int i = 0; i < DOCK_ICONS; i++)
        if (hits(sh, d, (struct spot){ SPOT_TILE, i })) return (struct spot){ SPOT_TILE, i };
    if (in(dock_place(sh), sh->x, sh->y)) return none;
    for (int i = WINDOWS - 1; i >= 0; i--) {
        const int n = sh->order[i];
        if (!in(window_layout(sh, d, n).r, sh->x, sh->y)) continue;
        static const enum part parts[] = { SPOT_CLOSE, SPOT_MINIMISE, SPOT_ENLARGE, SPOT_LOOK, SPOT_SHOW, SPOT_TITLE };
        for (size_t k = 0; k < sizeof parts / sizeof *parts; k++)
            if (hits(sh, d, (struct spot){ parts[k], n })) return (struct spot){ parts[k], n };
        for (int k = 0; n == WINDOW_SERVER && k < d->count; k++)
            if (hits(sh, d, (struct spot){ SPOT_ROW, k })) return (struct spot){ SPOT_ROW, k };
        return (struct spot){ SPOT_BODY, n };
    }
    return none;
}

// ---- the windows

static void place(struct shell *sh, int n)                     // where it is when it opens: beside the others, and not on the kitten's face
{
    static const int16_t at[WINDOWS][2] = { { 24, 480 }, { 632, 40 }, { 76, 118 }, { 850, 420 }, { 400, 150 } };
    const struct size s = size_of(sh->w, sh->h);
    sh->windows[n] = (struct window){ .x = S(at[n][0]), .y = S(at[n][1]) };
}

void shell_start(struct shell *sh, int w, int h)
{
    *sh = (struct shell){ .w = w, .h = h, .x = w / 2, .y = h / 2, .changed = true, .all = true };
    for (int i = 0; i < WINDOWS; i++) sh->order[i] = i, place(sh, i);
    shell_open(sh, WINDOW_SERVER);
}

bool shell_sees(const struct shell *sh, int n) { return sh->windows[n].open && !sh->windows[n].docked; }

int shell_front(const struct shell *sh)
{
    for (int i = WINDOWS - 1; i >= 0; i--) if (shell_sees(sh, sh->order[i])) return sh->order[i];
    return -1;
}

static void change(struct shell *sh, bool all)
{
    sh->changed = true;
    sh->all |= all;
}

void shell_news(struct shell *sh)
{
    int seen = 0;
    for (int i = 0; i < WINDOWS; i++) seen += shell_sees(sh, i);
    change(sh, seen > 1);
}

static void raise(struct shell *sh, int n)
{
    int at = 0;
    if (shell_front(sh) == n) return;
    while (sh->order[at] != n) at++;
    memmove(&sh->order[at], &sh->order[at + 1], (WINDOWS - 1 - at) * sizeof *sh->order);
    sh->order[WINDOWS - 1] = n;
    change(sh, true);
}

void shell_open(struct shell *sh, int n)
{
    if (!sh->windows[n].open) place(sh, n);
    raise(sh, n);
    sh->windows[n].open = true;
    sh->windows[n].docked = false;
    change(sh, true);
}

// ---- what a click does

static bool of_window(struct spot at) { return at.part >= SPOT_CLOSE; }
static int window_of(struct spot at) { return at.part == SPOT_ROW ? WINDOW_SERVER : at.n; }

static bool is_server(const struct desk *d, int n, const struct found *f)
{
    if (n >= d->count) return false;
    const struct found *is = &d->servers[n];
#ifdef RASPBERRY_PI_OS
    const bool there = !strcmp(is->host, f->host);
#else
    const bool there = !memcmp(is->address, f->address, 4);
#endif
    return there && is->port == f->port && !strcmp(is->name, f->name);
}

// The list of the servers may be a new one. A click that has begun is only for the server that was under it; the mark of the keyboard
// goes along with its server
static void follow(struct shell *sh, const struct desk *d)
{
    static const struct spot none;
    const bool all = shell_front(sh) != WINDOW_SERVER;
    if (sh->pressed.part == SPOT_ROW && !is_server(d, sh->pressed.n, &sh->held)) sh->pressed = none, change(sh, all);
    if (sh->focus.part != SPOT_ROW || is_server(d, sh->focus.n, &sh->marked)) return;
    int n = 0;
    while (n < d->count && !is_server(d, n, &sh->marked)) n++;
    sh->focus = n < d->count ? (struct spot){ SPOT_ROW, n } : none;
    change(sh, all);
}

static enum ask show(struct shell *sh, const struct desk *d)
{
    if (!d->ready) shell_open(sh, WINDOW_SERVER);              // it comes as soon as it can, and this one says why it does not yet
    return ASK_PICTURE;
}

static enum ask act(struct shell *sh, const struct desk *d, struct spot at)
{
    struct window *w = &sh->windows[of_window(at) ? window_of(at) : 0];
    sh->used = true;
    switch (at.part) {
    case SPOT_ITEM:
        sh->menu = false;
        change(sh, false);
        if (at.n == 1) return show(sh, d);
        if (at.n == 2) return ASK_PANEL;
        shell_open(sh, WINDOW_ABOUT);
        break;
    case SPOT_TILE: shell_open(sh, at.n); break;
    case SPOT_CLOSE: w->open = false; change(sh, true); break;
    case SPOT_MINIMISE: w->docked = true; change(sh, true); break;
    case SPOT_ENLARGE: w->large = !w->large; change(sh, true); break;
    case SPOT_ROW: sh->row = at.n; return ASK_SERVER;
    case SPOT_LOOK: return ASK_LOOK;
    case SPOT_SHOW: return show(sh, d);
    default: break;
    }
    return ASK_NOTHING;
}

static void press(struct shell *sh, const struct desk *d)
{
    const struct spot at = sh->over;
    const bool menu = sh->menu;
    sh->used = true;
    if (sh->focus.part != SPOT_NONE) change(sh, false);
    sh->focus = (struct spot){ SPOT_NONE, 0 };
    sh->menu = at.part == SPOT_ITEM || (at.part == SPOT_LOGO && !menu);
    sh->pressed = menu && !sh->menu ? (struct spot){ SPOT_NONE, 0 } : at;      // a click beside the menu only closes it
    if (sh->pressed.part != SPOT_NONE || menu) change(sh, false);
    if (!of_window(sh->pressed)) return;
    if (at.part == SPOT_ROW) sh->held = d->servers[at.n];
    const int n = window_of(at);
    raise(sh, n);
    const struct rect r = window_layout(sh, d, n).r;
    sh->grab_x = sh->x - r.x;
    sh->grab_y = sh->y - r.y;
}

static void drag(struct shell *sh, const struct desk *d)
{
    struct window *w = &sh->windows[sh->pressed.n];
    struct rect r = window_layout(sh, d, sh->pressed.n).r;
    if (w->large || !r.h) return;
    r.x = sh->x - sh->grab_x, r.y = sh->y - sh->grab_y;
    r = kept(sh, r);
    if (r.x != w->x || r.y != w->y) change(sh, shell_front(sh) != sh->pressed.n);
    w->x = r.x, w->y = r.y;
}

static bool looks_alive(struct spot at) { return at.part && at.part != SPOT_TITLE && at.part != SPOT_BODY; }

static void hover(struct shell *sh, struct spot now)
{
    if (spot_same(now, sh->over)) return;
    const struct spot both[] = { now, sh->over };
    for (int i = 0; i < 2; i++)
        if (looks_alive(both[i])) change(sh, of_window(both[i]) && window_of(both[i]) != shell_front(sh));
    sh->over = now;
}

enum ask shell_pointer(struct shell *sh, const struct desk *d, int x, int y, int buttons)
{
    static const struct spot none;
    const bool down = buttons & ~sh->buttons & 1, up = ~buttons & sh->buttons & 1;
    enum ask ask = ASK_NOTHING;
    follow(sh, d);
    sh->moved |= sh->x != x || sh->y != y;
    sh->x = x, sh->y = y, sh->buttons = buttons;
    if (sh->pressed.part == SPOT_TITLE) drag(sh, d);
    const struct spot now = under_the_pointer(sh, d);
    if (down) hover(sh, now), press(sh, d);
    if (up) {
        const struct spot pressed = sh->pressed;
        sh->pressed = none;
        if (looks_alive(pressed) || pressed.part == SPOT_TITLE) change(sh, of_window(pressed) && window_of(pressed) != shell_front(sh));
        // From the kitten down to a word of the menu in one go is a click on that word, too
        if (spot_same(now, pressed) || (pressed.part == SPOT_LOGO && now.part == SPOT_ITEM)) ask = act(sh, d, now);
    }
    hover(sh, under_the_pointer(sh, d));
    return ask;
}

// ---- without a mouse

#define STOPS 40

static int stops(const struct shell *sh, const struct desk *d, struct spot list[STOPS])            // where Tab goes, one after the other
{
    int n = 0;
    for (int i = 0; sh->menu && i < MENU_ITEMS; i++) list[n++] = (struct spot){ SPOT_ITEM, i };
    if (n) return n;
    const int front = shell_front(sh);
    if (front >= 0) {
        for (int i = 0; front == WINDOW_SERVER && i < window_layout(sh, d, front).count && n < 20; i++) list[n++] = (struct spot){ SPOT_ROW, i };
        for (enum part part = SPOT_LOOK; part <= SPOT_SHOW; part++) {
            const struct spot at = { part, front };
            if (spot_place(sh, d, at).w && spot_works(d, at)) list[n++] = at;
        }
    }
    for (int i = 0; i < DOCK_ICONS; i++) list[n++] = (struct spot){ SPOT_TILE, i };
    list[n++] = (struct spot){ SPOT_LOGO, 0 };
    return n;
}

enum ask shell_key(struct shell *sh, const struct desk *d, uint32_t keysym, bool down)
{
    const bool again = down && sh->key == keysym;              // it stays down and repeats: that moves on, but presses nothing twice
    sh->key = down ? keysym : 0;
    if (!down) return ASK_NOTHING;
    static const struct spot none;
    struct spot list[STOPS];
    follow(sh, d);
    const int n = stops(sh, d, list);
    int at = -1, step = 0;
    for (int i = 0; i < n; i++) if (spot_same(list[i], sh->focus)) at = i;
    switch (keysym) {
    case 0xff09: case 0xff53: case 0xff54: step = 1; break;    // Tab, Right, Down
    case 0xfe20: case 0xff51: case 0xff52: step = -1; break;   // ISO_Left_Tab, Left, Up
    case 0xff1b:                                               // Escape
        sh->menu = false;
        sh->focus = none;
        change(sh, false);
        return ASK_NOTHING;
    case 0xff0d: case 0xff8d:                                  // Return, KP_Enter
        if (at < 0 || again) return ASK_NOTHING;
        change(sh, false);
        if (sh->focus.part != SPOT_LOGO) return act(sh, d, sh->focus);
        sh->menu = sh->used = true;
        sh->focus = (struct spot){ SPOT_ITEM, 0 };
        return ASK_NOTHING;
    default: return ASK_NOTHING;
    }
    sh->used = true;
    sh->focus = list[at < 0 ? (step > 0 ? 0 : n - 1) : (at + step + n) % n];
    if (sh->focus.part == SPOT_ROW) sh->marked = d->servers[sh->focus.n];
    change(sh, false);
    return ASK_NOTHING;
}
