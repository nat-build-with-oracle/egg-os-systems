// Cat Lab OS: how this Pi looks when it does not show the remote picture. A start with the cat, then a desktop: a bar on top, windows that
// say in words what is going on, and a dock with the four steps to a picture. And the small panel that shows how busy the Pi is.
#include "desk.h"
#include <string.h>

enum { INK = 0x1d1d1f, SOFT = 0x55555c, DIM = 0x6e6e76, ORANGE = 0xf08a24, GREEN = 0x28c840, RED = 0xff5f57, YELLOW = 0xfebc2e,
       BLUE = 0x1f6fd8 };

static void ground(struct canvas *c, const struct canvas *wall)
{
    if (wall && wall->px && wall->w == c->w && wall->h == c->h) memcpy(c->px, wall->px, (size_t)c->w * c->h * sizeof *c->px);
    else paint_box(c, (struct rect){ 0, 0, c->w, c->h }, 0, 0xe9e4de, 0xc9d3dc, 256);
}

static void middle(struct canvas *c, int x, int w, int y, int size, bool bold, uint32_t color, const char *t)
{
    const int n = paint_width(t, strlen(t), size, bold);
    paint_text(c, n < w ? x + (w - n) / 2 : x, y, size, bold, color, t);
}

// ---- the first seconds

void desk_start(struct canvas *c, unsigned ms, bool first)
{
    const struct size s = size_of(c->w, c->h);
    const int cat = S(420), w = S(210), h = S(6) < 2 ? 2 : S(6), done = ms >= 5000 ? w : (int)(w * ms / 5000);
    if (first) {
        paint_box(c, (struct rect){ 0, 0, c->w, c->h }, 0, 0xffffff, 0xffffff, 256);
        paint_cat(c, (c->w - cat * 452 / 700) / 2, c->h / 2 - S(290), cat);
        middle(c, 0, c->w, c->h / 2 + S(182), S(30), true, INK, "Cat Lab OS");
    }
    const struct rect bar = { (c->w - w) / 2, c->h / 2 + S(214), w, h };
    paint_box(c, bar, h / 2, 0xe2e2e6, 0xe2e2e6, 256);
    if (done > h) paint_box(c, (struct rect){ bar.x, bar.y, done, h }, h / 2, INK, INK, 256);
}

// ---- the desktop

static int fits(const char *t, int size, int room)             // how many bytes of it go into one line
{
    const int n = strlen(t);
    int last = 0, blank = 0;
    for (int i = 1; i <= n; i++) {
        if ((t[i] & 0xc0) == 0x80) continue;                   // never inside of a letter (UTF-8)
        if (t[i] == ' ' || !t[i]) {
            if (paint_width(t, i, size, false) <= room) blank = i;
            else break;
        }
    }
    if (blank) return blank;
    for (int i = 1; i <= n; i++) {                             // one long word: cut it
        if ((t[i] & 0xc0) == 0x80) continue;
        if (last && paint_width(t, i, size, false) > room) break;
        last = i;
    }
    return last;
}

int desk_words(struct canvas *c, int x, int y, int room, int size, int high, int end, uint32_t color, const char *t)    // the next line's y
{
    char line[300];
    while (*t && y <= end) {
        const int n = fits(t, size, room);
        text(line, sizeof line, "%.*s", n, t);
        if (c) paint_text(c, x, y, size, false, color, line);
        for (t += n; *t == ' '; t++) { }
        y += high;
    }
    return y;
}

#ifdef RASPBERRY_PI_OS
static bool wireless(const struct desk *d) { return d->wireless; }
static bool online(const struct desk *d) { return d->online; }
#elif defined WIFI
static bool wireless(const struct desk *d) { (void)d; return true; }
static bool online(const struct desk *d) { return *d->network && d->wifi == WIFI_JOINED; }
#else
static bool wireless(const struct desk *d) { (void)d; return false; }
static bool online(const struct desk *d) { return d->port && d->cable; }
#endif

// With Wi-Fi, four bars take the place of the plug: how loud a network is
static void sign(struct canvas *c, const struct desk *d, enum icon icon, int x, int y, int size, uint32_t color, int alpha)
{
    if (icon != ICON_PLUG || !wireless(d)) return paint_icon(c, icon, x, y, size, color, alpha);
    const int w = size * 3 / 16 < 1 ? 1 : size * 3 / 16, step = (size - w) / 3;
    for (int i = 0; i < 4; i++) {
        const int h = size * (i + 1) * 7 / 32 < 1 ? 1 : size * (i + 1) * 7 / 32;
        paint_box(c, (struct rect){ x + i * step, y + size - h - size / 16, w, h }, w / 2, color, color, alpha);
    }
}

static void one_line(struct canvas *c, int x, int y, int room, int size, bool bold, uint32_t color, const char *t)              // cut when it is long
{
    char line[300];
    int n = strlen(t), all = n;
    while (n > 0 && paint_width(t, n, size, bold) + (n < all ? size : 0) > room)
        do n--; while (n > 0 && (t[n] & 0xc0) == 0x80);        // never inside of a letter
    text(line, sizeof line, "%.*s%s", n, t, n < all ? "\xe2\x80\xa6" : "");
    paint_text(c, x, y, size, bold, color, line);
}

static void bar(struct canvas *c, const struct desk *d, const struct shell *sh)
{
    const struct size s = size_of(c->w, c->h);
    const int h = S(BAR), y = S(20), size = S(14);
    const struct spot logo = { SPOT_LOGO, 0 };
    paint_glass(c, (struct rect){ 0, 0, c->w, h }, 0, S(14), 0xffffff, 150);
    if (sh->menu || spot_same(sh->over, logo) || spot_same(sh->focus, logo)) {
        const struct rect r = spot_place(sh, d, logo);
        paint_box(c, (struct rect){ r.x, r.y + S(2), r.w, r.h - 2 * S(2) }, S(7), BLUE, BLUE, spot_same(sh->focus, logo) ? 120 : 50);
    }
    paint_badge(c, S(14), S(4), S(22));
    const int x = paint_text(c, S(46), y, size, true, INK, "Cat Lab OS");
    char t[48];
    text(t, sizeof t, "%u:%02u", d->seconds / 60, d->seconds % 60);
    int right = c->w - S(16) - paint_width(t, strlen(t), size, false);
    paint_text(c, right, y, size, false, INK, t);
    const char *address = *d->address ? d->address : "no address";
    right -= S(22) + paint_width(address, strlen(address), size, false);
    if (right - S(24) < x + S(10)) return;
    paint_text(c, right, y, size, false, INK, address);
    sign(c, d, ICON_PLUG, right - S(22), S(7), S(16), INK, 256);
}

static void menu(struct canvas *c, const struct desk *d, const struct shell *sh)
{
    static const char *const items[MENU_ITEMS] = { "About Cat Lab OS", "Show the remote screen", "Panel on or off" };
    const struct size s = size_of(c->w, c->h);
    const struct rect r = menu_place(sh);
    paint_shadow(c, (struct rect){ r.x, r.y + S(6), r.w, r.h }, S(9), S(20), 90);
    paint_glass(c, r, S(9), S(18), 0xffffff, 236);
    for (int i = 0; i < MENU_ITEMS; i++) {
        const struct spot at = { SPOT_ITEM, i };
        const struct rect b = spot_place(sh, d, at);
        const bool lit = spot_same(at, sh->over) || spot_same(at, sh->focus);
        if (lit) paint_box(c, b, S(6), BLUE, BLUE, 256);
        paint_text(c, b.x + S(12), b.y + S(20), S(14), false, lit ? 0xffffff : INK, items[i]);
        if (i < 2) continue;
        const int n = paint_width("Ctrl+Alt+S", 10, S(13), false);
        paint_text(c, b.x + b.w - S(12) - n, b.y + S(20), S(13), false, lit ? 0xffffff : DIM, "Ctrl+Alt+S");
    }
}

// ---- windows

static const char *name(const struct desk *d, int window)
{
    static const char *const names[WINDOWS] = { "Cable", "Address", "Remote screen", "Picture", "About Cat Lab OS" };
    return window == WINDOW_NETWORK && wireless(d) ? "Wi-Fi" : names[window];
}

__attribute__((format(printf, 2, 3)))
static void add(struct page *p, const char *fmt, ...)
{
    int i = 0;
    while (i < 4 && p->text[i][0]) i++;
    if (i == 4 || p->count > WAITING_LINES) return;
    va_list a;
    va_start(a, fmt);
    text_list(p->text[i], sizeof *p->text, fmt, a);
    va_end(a);
    p->lines[p->count++] = p->text[i];
}

#ifdef WIFI
static const char *const hints[WIFI_JOINED + 1] = {            // short: this window has its place beside the dock
    [WIFI_NO_FILES] = "Write the image to the SD card again",
    [WIFI_NO_CHIP] = "If it stays so, take the power away for some seconds",
    [WIFI_NOT_THERE] = "Is it switched on, and near enough? " WIFI_REACH,
    [WIFI_NOT_WPA2] = "This version joins only networks with a WPA2 password",
    [WIFI_REFUSED] = "The usual reason is a wrong password in vnc.txt",
};
#endif

void desk_page(struct page *p, const struct desk *d, const struct shell *sh, int n)
{
    memset(p, 0, sizeof *p);
    switch (n) {
    case WINDOW_NETWORK:
#ifdef RASPBERRY_PI_OS
        p->title = d->network[0];
        for (int i = 1; i < 3; i++) if (*d->network[i]) add(p, "%s", d->network[i]);
        if (!online(d)) break;
#elif defined WIFI
        p->title = wifi_title(d->network, d->wifi);
        if (!*d->network && d->mistake) {
            p->title = "The Wi-Fi is off";
            add(p, "Something is wrong with vnc.txt. The window \"Remote screen\" says what");
        }
        else if (!*d->network) add(p, "Fill in wifi, wifi_password and wifi_country in vnc.txt on the SD card");
        else add(p, "%s", d->network);
        if (*d->network && hints[d->wifi]) add(p, "%s", hints[d->wifi]);
        if (!online(d)) break;
#else
        p->title = !d->port ? "No wired network" : d->cable ? "The cable is in" : "No network cable";
        add(p, !d->port ? "This Pi has no Ethernet port that works" : d->cable ? "The Ethernet port works" : NO_CABLE);
        if (!d->port) break;
#endif
        add(p, "Received so far: %u.%u MB", (unsigned)(d->received / 1000000), (unsigned)(d->received / 100000 % 10));
        if (d->connected) add(p, "Right now: %u KB/s", d->rate);
        break;
    case WINDOW_ADDRESS:
        p->title = *d->address ? d->address : "No address yet";
        if (d->fixed) add(p, "A fixed address, from vnc.txt");
        else if (*d->address) add(p, "This Pi got it from the network (DHCP)");
        else if (online(d)) add(p, "The network has not given this Pi an address yet");
        else add(p, wireless(d) ? "It comes from the Wi-Fi network, and this Pi is not in it" : "Without a cable, no network can give one");
        break;
    case WINDOW_PICTURE:
        p->title = !d->connected ? "No picture yet" : d->name && *d->name ? d->name : "Remote computer";
        if (!d->connected) {
            add(p, "No remote computer is connected");
            break;
        }
        add(p, "Its screen has %d x %d pixels", d->w, d->h);
        add(p, d->ready ? "Its picture is ready" : "Its first picture is on the way");
        if (d->view_only) add(p, "You can only look: view_only is on in vnc.txt");
        break;
    case WINDOW_ABOUT:
        p->title = "Cat Lab OS";
        add(p, ABOUT_US);
        add(p, "This monitor: %d x %d pixels", sh->w, sh->h);
        add(p, "Ctrl+Alt+D: from the remote screen to this desktop");
        add(p, "Ctrl+Alt+S: the panel on or off");
        break;
    default:
        p->title = d->words.title;
        memcpy(p->lines, d->words.lines, sizeof d->words.lines);
        p->count = d->words.count;
    }
}

static void lights(struct canvas *c, struct rect r, const struct shell *sh, int n, bool front)
{
    static const uint32_t colors[] = { RED, YELLOW, GREEN }, signs[] = { 0x7a100b, 0x7a5200, 0x0b5a1a };
    const struct size s = size_of(c->w, c->h);
    const bool hand = sh->over.n == n && sh->over.part >= SPOT_CLOSE && sh->over.part <= SPOT_ENLARGE;
    const int thick = S(2) < 1 ? 1 : S(2), in = S(3);
    for (int i = 0; i < 3; i++) {
        const struct rect b = { r.x + S(16) + i * S(21), r.y + S(13), S(13), S(13) };
        const bool gray = (n == WINDOW_ABOUT && i) || (!front && !hand);
        const uint32_t color = gray ? 0xcbcbd0 : colors[i];
        paint_box(c, b, S(7), color, color, 256);
        if (hand && sh->pressed.part == (enum part)(SPOT_CLOSE + i) && sh->pressed.n == n) paint_box(c, b, S(7), 0, 0, 60);
        if (!hand || gray) continue;
        if (!i) paint_icon(c, ICON_CROSS, b.x + S(1), b.y + S(1), b.w - 2 * S(1), signs[i], 256);
        else paint_box(c, (struct rect){ b.x + in, b.y + (b.h - thick) / 2, b.w - 2 * in, thick }, 0, signs[i], signs[i], 256);
        if (i == 2) paint_box(c, (struct rect){ b.x + (b.w - thick) / 2, b.y + in, thick, b.h - 2 * in }, 0, signs[i], signs[i], 256);
    }
}

static void button(struct canvas *c, const struct desk *d, const struct shell *sh, struct spot at, const char *t, bool blue)
{
    const struct size s = size_of(c->w, c->h);
    const struct rect r = spot_place(sh, d, at);
    const bool works = spot_works(d, at), over = spot_same(at, sh->over), down = over && spot_same(at, sh->pressed);
    const uint32_t edge = !works ? 0xdcdce1 : blue ? BLUE : 0xb9b9c1;
    const uint32_t color = !works ? 0xececef : blue ? down ? 0x124a94 : over ? 0x195db8 : BLUE : down ? 0xd3d3d9 : over ? 0xe9e9ee : 0xffffff;
    const int one = S(1) < 1 ? 1 : S(1), ring = S(3) < 2 ? 2 : S(3);
    if (!r.w) return;
    if (spot_same(at, sh->focus)) paint_box(c, (struct rect){ r.x - ring, r.y - ring, r.w + 2 * ring, r.h + 2 * ring }, S(8) + ring, 0x7fb2f5, 0x7fb2f5, 256);
    paint_box(c, r, S(8), edge, edge, 256);
    paint_box(c, (struct rect){ r.x + one, r.y + one, r.w - 2 * one, r.h - 2 * one }, S(8) - one, color, color, 256);
    middle(c, r.x, r.w, r.y + S(21), S(14), true, !works ? DIM : blue ? 0xffffff : INK, t);
}

static void servers(struct canvas *c, const struct desk *d, const struct shell *sh, const struct layout *l)
{
    const struct size s = size_of(c->w, c->h);
    char t[64] = "No server has announced itself";
    if (d->mistake || (!d->count && !d->nobody)) return;
    if (l->count < d->count) text(t, sizeof t, "%d of %d servers. Click one to connect", l->count, d->count);
    else if (d->count) text(t, sizeof t, "Servers. Click one to connect");
    paint_text(c, l->x, l->label, S(13), false, DIM, t);
    for (int i = 0; i < l->count; i++) {
        const struct spot at = { SPOT_ROW, i };
        const struct rect r = spot_place(sh, d, at);
        const bool over = spot_same(at, sh->over) || spot_same(at, sh->focus), down = spot_same(at, sh->pressed) && spot_same(at, sh->over);
        const struct found *f = &d->servers[i];
        const uint32_t back = down ? 0x195db8 : over ? BLUE : 0xf1f1f4;
        paint_box(c, r, S(8), back, back, 256);
        paint_icon(c, i == d->current ? ICON_CHECK : ICON_SCREEN, r.x + S(10), r.y + S(8), S(16), over ? 0xffffff : i == d->current ? 0x1f7a35 : SOFT, 256);
#ifdef RASPBERRY_PI_OS
        text(t, sizeof t, strchr(f->host, ':') ? "[%s]:%d" : "%s:%d", f->host, f->port);           // the first one: IPv6
#else
        text(t, sizeof t, "%d.%d.%d.%d:%d", f->address[0], f->address[1], f->address[2], f->address[3], f->port);
#endif
        const int n = paint_width(t, strlen(t), S(14), false), y = r.y + S(21);
        paint_text(c, r.x + r.w - S(12) - n, y, S(14), false, over ? 0xffffff : DIM, t);
        one_line(c, r.x + S(36), y, r.w - S(36) - S(24) - n, S(15), true, over ? 0xffffff : INK, f->name);
    }
}

static void window(struct canvas *c, const struct desk *d, const struct shell *sh, int n)
{
    const struct size s = size_of(c->w, c->h);
    const struct layout l = window_layout(sh, d, n);
    const struct rect r = l.r;
    const bool front = shell_front(sh) == n;
    if (!r.h) return;
    if (sh->windows[n].large) {
        paint_box(c, r, 0, 0xfafafb, 0xfafafb, 256);
    } else {
        paint_shadow(c, (struct rect){ r.x, r.y + S(12), r.w, r.h }, S(12), S(38), front ? 96 : 50);
        // While it is dragged, what is behind it is not blurred: that takes half of the time, and a hand feels it
        if (sh->pressed.part == SPOT_TITLE && sh->pressed.n == n) paint_box(c, r, S(12), 0xffffff, 0xffffff, 226);
        else paint_glass(c, r, S(12), S(18), 0xffffff, 226);
    }
    paint_box(c, (struct rect){ r.x, r.y + S(TITLE), r.w, S(1) < 1 ? 1 : S(1) }, 0, 0xd8d8dc, 0xd8d8dc, 200);
    lights(c, r, sh, n, front);
    middle(c, r.x, r.w, r.y + S(24), S(14), true, front ? SOFT : DIM, name(d, n));

    struct page p;
    desk_page(&p, d, sh, n);
    int size = S(27);                                          // a long title gets smaller
    while (size > S(TEXT) && paint_width(p.title, strlen(p.title), size, true) > l.room) size--;
    one_line(c, l.x, l.title, l.room, size, true, INK, p.title);
    int y = l.words;
    for (int i = 0; i < p.count; i++)
        y = *p.lines[i] ? desk_words(c, l.x, y, l.room, S(TEXT), S(LINE), l.end, SOFT, p.lines[i]) : y + S(LINE) / 2;
    if (n == WINDOW_ABOUT) paint_cat(c, l.x - S(92), r.y + S(TITLE) + S(20), S(116));
    button(c, d, sh, (struct spot){ SPOT_LOOK, n }, d->looking ? "Looking" : "Look again", false);
    button(c, d, sh, (struct spot){ SPOT_SHOW, n }, "Show it", true);
    if (n != WINDOW_SERVER) return;

    servers(c, d, sh, &l);
    if (desk_busy(d)) paint_box(c, l.way, l.way.h / 2, 0xd9d9de, 0xd9d9de, 256);
    const int foot = r.y + r.h - S(20);
    char t[64];
    text(t, sizeof t, "This Pi: %s", *d->address ? d->address : "no address");
    paint_text(c, l.x, foot, S(13), false, DIM, t);
    text(t, sizeof t, "%s for %u:%02u", d->connected ? "Connected" : "Waiting", d->seconds / 60, d->seconds % 60);
    paint_text(c, l.x + l.room - paint_width(t, strlen(t), S(13), false), foot, S(13), false, DIM, t);
}

// ---- the dock

static const struct { enum icon icon; const char *name; uint32_t top, bottom; } tiles[DOCK_ICONS] = {
    { ICON_PLUG, NULL, 0xffb057, 0xf0761f }, { ICON_PIN, "Address", 0x6cc3ff, 0x2378e6 },
    { ICON_FIND, "Server", 0xc79bff, 0x7d49dd }, { ICON_SCREEN, "Picture", 0x62dd8c, 0x1da75a },
};

static void tile(struct canvas *c, const struct desk *d, const struct shell *sh, int i, int hop)
{
    const struct size s = size_of(c->w, c->h);
    const struct spot at = { SPOT_TILE, i };
    const bool over = spot_same(at, sh->over), down = over && spot_same(at, sh->pressed);
    const int grow = over ? S(8) : 0;                          // the one under the pointer comes nearer
    const struct rect r = dock_place(sh), p = tile_place(sh, i), b = { p.x - grow / 2, p.y - hop - grow, p.w + grow, p.h + grow };
    const bool done = i < d->words.step, now = i == d->words.step, lit = done || now, bad = now && d->words.trouble;
    if (spot_same(at, sh->focus)) paint_box(c, (struct rect){ b.x - S(4), b.y - S(4), b.w + 2 * S(4), b.h + 2 * S(4) }, S(17), BLUE, BLUE, 256);
    paint_shadow(c, (struct rect){ b.x, b.y + S(3), b.w, b.h }, S(14), S(8), lit ? 70 : 30);
    paint_box(c, b, S(14), lit ? tiles[i].top : 0xe4e4e8, lit ? tiles[i].bottom : 0xc6c6cd, 256);
    sign(c, d, tiles[i].icon, b.x + S(12), b.y + S(12), b.w - 2 * S(12), 0xffffff, lit ? 256 : 210);
    if (down) paint_box(c, b, S(14), 0, 0, 70);
    middle(c, p.x - S(9), p.w + 2 * S(9), r.y + S(85), S(12), true, lit ? INK : SOFT, tiles[i].name ? tiles[i].name : name(d, i));
    const int dot = S(5) < 3 ? 3 : S(5);
    if (sh->windows[i].open) paint_box(c, (struct rect){ p.x + (p.w - dot) / 2, r.y + S(90), dot, dot }, dot / 2, INK, INK, 256);
    if (!done && !bad) return;
    const struct rect badge = { b.x + b.w - S(14), b.y - S(5), S(20), S(20) };
    paint_box(c, badge, S(10), done ? 0x1f9d3d : 0xe0382f, done ? 0x1f9d3d : 0xe0382f, 256);
    paint_icon(c, done ? ICON_CHECK : ICON_CROSS, badge.x + S(4), badge.y + S(4), S(12), 0xffffff, 256);
}

static void dock(struct canvas *c, const struct desk *d, const struct shell *sh)
{
    const struct size s = size_of(c->w, c->h);
    const struct rect r = dock_place(sh);
    paint_shadow(c, (struct rect){ r.x, r.y + S(6), r.w, r.h }, S(20), S(22), 70);
    paint_glass(c, r, S(20), S(18), 0xffffff, 130);
    for (int i = 0; i < DOCK_ICONS; i++)
        if (i != d->words.step || !desk_busy(d)) tile(c, d, sh, i, 0);         // that one moves
}

// ---- all of it

bool desk_busy(const struct desk *d) { return d->words.trouble != STUCK && d->words.step < DOCK_ICONS; }

void desk_draw(struct canvas *c, struct canvas *behind, const struct desk *d, struct shell *sh)
{
    const int front = shell_front(sh);
    if (sh->all || sh->wall != d->wall) {
        ground(behind, d->wall);
        for (int i = 0; i < WINDOWS; i++) if (sh->order[i] != front) window(behind, d, sh, sh->order[i]);
    }
    if (behind->px != c->px) memcpy(c->px, behind->px, (size_t)c->w * c->h * sizeof *c->px);
    if (front >= 0) window(c, d, sh, front);
    dock(c, d, sh);
    bar(c, d, sh);
    if (sh->menu) menu(c, d, sh);
    if (d->load) desk_panel(c, d->load);
    sh->wall = d->wall;
    sh->all = sh->changed = false;
}

static struct rect on(const struct canvas *c, struct rect r)   // the part of it that is on the canvas
{
    const int x = r.x < 0 ? 0 : r.x, y = r.y < 0 ? 0 : r.y, right = r.x + r.w > c->w ? c->w : r.x + r.w, end = r.y + r.h > c->h ? c->h : r.y + r.h;
    return right <= x || end <= y ? (struct rect){ 0, 0, 0, 0 } : (struct rect){ x, y, right - x, end - y };
}

static struct rect again(struct canvas *c, const struct canvas *from, struct rect r)   // what was there before
{
    r = on(c, r);
    for (int i = r.y; i < r.y + r.h; i++) memcpy(c->px + (size_t)i * c->w + r.x, from->px + (size_t)i * c->w + r.x, r.w * sizeof *c->px);
    return r;
}

static bool touch(struct rect a, struct rect b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

static struct rect way(const struct canvas *c, const struct desk *d, const struct shell *sh)       // w 0: something lies on it, so it stands still
{
    static const struct rect none;
    const struct rect r = window_layout(sh, d, WINDOW_SERVER).way;
    if (!r.w || touch(r, dock_place(sh)) || (sh->menu && touch(r, menu_place(sh))) || (d->load && touch(r, desk_panel_place(c)))) return none;
    for (int i = WINDOWS - 1; sh->order[i] != WINDOW_SERVER; i--) if (touch(r, window_layout(sh, d, sh->order[i]).r)) return none;
    return r;
}

static struct rect arrow(const struct canvas *c, const struct shell *sh, int *size)    // the place that the pointer needs
{
    const struct size s = size_of(c->w, c->h);
    *size = S(22) < 15 ? 15 : S(22);
    return (struct rect){ sh->x - *size / 5 - 2, sh->y - *size / 5 - 2, *size * 11 / 10 + 4, *size * 14 / 10 + 4 };
}

void desk_move(struct canvas *c, const struct canvas *still, const struct desk *d, struct shell *sh, unsigned ms, struct rect new_parts[DESK_MOVES])
{
    static const struct rect none;
    const struct size s = size_of(c->w, c->h);
    const bool busy = desk_busy(d);
    const struct rect line = busy ? way(c, d, sh) : none, r = tile_place(sh, busy ? d->words.step : 0);
    const struct rect all = dock_place(sh);
    const int top = r.y - S(40) - 2;                           // as high as it jumps
    int size;
    new_parts[0] = again(c, still, line);                      // first all as it was, then everything new
    new_parts[1] = busy ? again(c, still, (struct rect){ r.x - S(14) - 2, top, r.w + 2 * S(14) + 4, all.y + all.h + 4 - top }) : none;
    new_parts[2] = again(c, still, sh->arrow);
    if (new_parts[0].w) {                                      // something goes on, nobody knows for how long
        const int part = line.w / 4, at = (int)((uint64_t)(ms % 2400) * (line.w + part) / 2400) - part;
        const int from = at < 0 ? 0 : at, to = at + part > line.w ? line.w : at + part;
        if (to - from >= line.h) paint_box(c, (struct rect){ line.x + from, line.y, to - from, line.h }, line.h / 2, ORANGE, ORANGE, 256);
    }
    const int t = ms % 1200, hop = t < 700 ? S(22) * (t * (700 - t)) / (350 * 350) : 0;    // the icon jumps, as in a dock
    if (busy) tile(c, d, sh, d->words.step, hop);
    sh->arrow = sh->pointer ? arrow(c, sh, &size) : none;
    new_parts[3] = on(c, sh->arrow);
    if (sh->pointer) paint_pointer(c, sh->x, sh->y, size);
    sh->moved = false;
}

// ---- the panel over the remote picture

#ifdef RASPBERRY_PI_OS                                         // its Linux says how busy the 3D engine is, too
enum { LOADS = 4 };
#else
enum { LOADS = 3 };
#endif

struct rect desk_panel_place(const struct canvas *c)
{
    const struct size s = size_of(c->w, c->h);
    const int w = S(268), h = S(39 + LOADS * 31);
    return (struct rect){ c->w - w - S(16) < 0 ? 0 : c->w - w - S(16), S(40), w < c->w ? w : c->w, h < c->h ? h : c->h };
}

static void load(struct canvas *c, int i, const char *name, uint32_t color, unsigned part, const char *says)          // part: of 100
{
    const struct size s = size_of(c->w, c->h);
    const struct rect r = desk_panel_place(c);
    const int y = r.y + S(48) + i * S(31), x = r.x + S(14), w = r.w - 2 * S(14), h = S(5) < 2 ? 2 : S(5);
    const int n = w * (int)(part > 100 ? 100 : part) / 100;
    paint_text(c, x, y, S(13), true, 0xf5f5f7, name);
    paint_text(c, x + w - paint_width(says, strlen(says), S(13), false), y, S(13), false, 0xdcdce2, says);
    paint_box(c, (struct rect){ x, y + S(7), w, h }, h / 2, 0x55555c, 0x55555c, 256);
    if (n > 0) paint_box(c, (struct rect){ x, y + S(7), n < h ? h : n, h }, h / 2, color, color, 256);
}

void desk_panel(struct canvas *c, const struct load *l)
{
    const struct size s = size_of(c->w, c->h);
    const struct rect r = desk_panel_place(c);
    const int all = l->memory ? l->memory : 1;
    int i = 0;
    char says[24];
    paint_glass(c, r, S(16), S(16), 0x1c1c20, 200);
    paint_badge(c, r.x + S(14), r.y + S(8), S(20));
    paint_text(c, r.x + S(38), r.y + S(23), S(13), true, 0xf5f5f7, "Cat Lab OS");
    text(says, sizeof says, l->celsius ? "%u%%  %u \xc2\xb0""C" : "%u%%", l->cpu, l->celsius);
    load(c, i++, "CPU", 0xffa23e, l->cpu, says);
#ifdef RASPBERRY_PI_OS
    if (l->gpu < 0) text(says, sizeof says, "not reported");
    else text(says, sizeof says, "%d%%", l->gpu);
    load(c, i++, "GPU", 0xb79bff, l->gpu < 0 ? 0 : l->gpu, says);
#endif
    text(says, sizeof says, "%u / %u MB", l->used, l->memory);
    load(c, i++, "RAM", 0x5cb8ff, (int64_t)l->used * 100 / all, says);
    text(says, sizeof says, "%u.%02u MB/s", l->rate / 1000, l->rate / 10 % 100);
    load(c, i++, "NET", 0x5fdc8a, l->rate / 1000, says);       // the cable: 100 MB/s
}
