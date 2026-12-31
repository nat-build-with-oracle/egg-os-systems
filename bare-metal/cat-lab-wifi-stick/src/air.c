// See air.h
#include "desk.h"
#include "air.h"
#include <string.h>

enum { INK = 0x1d1d1f, SOFT = 0x55555c, GREEN = 0x1a7f37, RED = 0xc62f27, BLUE = 0x1f6fd8 };

void air_say(struct air_words *w, const char *network, const char *error, enum wifi wifi, const struct air *air, const char *address, unsigned waits)
{
    static const struct { const char *state, *hint; enum trouble trouble; } all[] = {
        [WIFI_STARTS] = { "Starting the Wi-Fi", "", NO_TROUBLE },
        [WIFI_NO_FILES] = { "Wi-Fi files are missing", "Write the image to the SD card again", STUCK },
        [WIFI_NO_CHIP] = { "The Wi-Fi chip does not answer", "Take the power away for some seconds, and start again", AGAIN },
        [WIFI_LOOKS] = { "Looking for the network", "", NO_TROUBLE },
        [WIFI_NOT_THERE] = { "Network not found", "Is it on, and near? 2.4 GHz only. Its name in vnc.txt has to be exact", AGAIN },
        [WIFI_NOT_WPA2] = { "This network has no WPA2", "Set the router to WPA2 with AES and a password", AGAIN },
        [WIFI_JOINS] = { "Checking the password", "", NO_TROUBLE },
        [WIFI_REFUSED] = { "Wrong password?", "Correct wifi_password in vnc.txt on the SD card. If it is right: does the router let only certain devices in?", AGAIN },
        [WIFI_NO_ANSWER] = { "The network does not let us in", "", AGAIN },
        [WIFI_STICK_OUT] = { "The Wi-Fi stick is out", "Plug it in again. Or start again without it, for the Wi-Fi of this Pi", AGAIN },
        [WIFI_STICK_DEAD] = { "The Wi-Fi stick does not answer", "Pull it out and plug it in again. Or start again without it", AGAIN },
        [WIFI_NO_CABLE] = { "No network cable", "Plug it into the USB network adapter and into the router", AGAIN },
        [WIFI_ADAPTER_OUT] = { "The network adapter is out", "Plug it in again. Or start again without it, for the Wi-Fi", AGAIN },
        [WIFI_JOINED] = { "Asking for an address", "", NO_TROUBLE },
    }, unfit[] = {
        [AIR_TKIP] = { "This network uses TKIP", "The stick needs WPA2 with AES alone. Set that in the router, in place of TKIP or \"mixed\"", AGAIN },
        [AIR_PROTECTED] = { "This network requires 802.11w", "Set \"protected management frames\" in the router to \"optional\"", AGAIN },
    };
    const char *why = air->why && *air->why ? air->why : NULL;
    memset(w, 0, sizeof *w);
    if (!*network && *error) {                                 // see settings_read(): a mistake in the lines for the Wi-Fi keeps the radio off
        text(w->way, sizeof w->way, "The settings on the SD card");
        const bool silent = !strcmp(error, CARD_SILENT);
        text(w->state, sizeof w->state, "%s", silent ? "The SD card cannot be read" : strncmp(error, "vnc.txt", 7) ? "vnc.txt is missing" : "Mistake in vnc.txt");
        text(w->hint, sizeof w->hint, "%s", silent ? "Take the power away, take the card out and put it in again. Or write the image to another card" : error);
        w->trouble = STUCK;
        return;
    }
    if (!*network && air->way == AIR_ASKS_USB) {               // a network adapter needs no line in vnc.txt
        text(w->way, sizeof w->way, "Cat Lab OS");
        text(w->state, sizeof w->state, "Looking at the USB port");
        return;
    }
    if (!*network) {
        text(w->way, sizeof w->way, "Wi-Fi is not used");
        text(w->state, sizeof w->state, "No Wi-Fi in vnc.txt");
        text(w->hint, sizeof w->hint, "Fill in wifi, wifi_password and wifi_country on the SD card. Or plug in a USB network adapter with a cable");
        if (air->stranger) text(w->hint, sizeof w->hint, "USB device %04x:%04x is not known here. Fill in the three lines for the Wi-Fi in vnc.txt, or take another adapter",
                                air->stranger >> 16, air->stranger & 0xffff), w->own = true;
        w->trouble = STUCK;
        return;
    }
    const char *way = air->way == AIR_STICK ? "USB Wi-Fi stick" : air->way == AIR_BOARD ? "Wi-Fi of this Pi" : air->way == AIR_CABLE ? "USB adapter" : NULL;
    if (way) text(w->way, sizeof w->way, "%s  \xc2\xb7  %s", way, network);
    else text(w->way, sizeof w->way, "%s", network);
    w->trouble = all[wifi].trouble;
    text(w->state, sizeof w->state, "%s", !way && wifi == WIFI_STARTS ? "Looking at the USB port" : all[wifi].state);
    text(w->hint, sizeof w->hint, "%s", all[wifi].hint);
    if (wifi == WIFI_NOT_WPA2 && air->unfit != AIR_NO_WPA2) {
        text(w->state, sizeof w->state, "%s", unfit[air->unfit].state);
        text(w->hint, sizeof w->hint, "%s", unfit[air->unfit].hint);
        w->own = true;
    } else if (wifi == WIFI_NO_ANSWER) {
        text(w->hint, sizeof w->hint, "We hear it with %d dBm, but it %s. Is it near enough? Does the router let only certain devices in?",
             air->dbm, air->answer && *air->answer ? air->answer : "refuses");
        w->own = true;
    } else if (wifi == WIFI_NOT_THERE) {                       // one that is misspelled is not alone in the air. With nothing at all, it is the antenna or the place
        if (!air->heard) text(w->hint, sizeof w->hint, "Nothing at all is heard. Is the router on, and near? 2.4 GHz only");
        else text(w->hint, sizeof w->hint, "%s (%d other%s heard)", all[wifi].hint, air->heard, air->heard == 1 ? " is" : "s are");
        w->own = true;
    } else if (wifi == WIFI_STICK_DEAD && why) {
        text(w->hint, sizeof w->hint, "%s (%s)", all[wifi].hint, why);
        w->own = true;
    } else if (wifi == WIFI_JOINED && *address) {
        text(w->state, sizeof w->state, "%s", address);
        w->address = true;
    } else if (wifi == WIFI_JOINED && waits > 15000) {
        text(w->state, sizeof w->state, "No address from the network");
        text(w->hint, sizeof w->hint, "%s, but the router (DHCP) does not answer. We go on asking", air->way == AIR_CABLE ? "The cable is in" : "We are in the Wi-Fi");
        w->trouble = AGAIN;
    }
    if (*w->hint) return;                                      // what is wrong comes first
    if (air->failed) text(w->hint, sizeof w->hint, "There is a Wi-Fi stick, but it does not start%s%s", why ? ": " : "", why ? why : "");
    else if (air->unused) text(w->hint, sizeof w->hint, "To use the network cable, start this Pi again");
    else if (air->late) text(w->hint, sizeof w->hint, "To use the Wi-Fi stick, start this Pi again");
    else if (air->way == AIR_BOARD && air->stranger)
        text(w->hint, sizeof w->hint, "USB device %04x:%04x is not known here. The stick has to be 148f:3070", air->stranger >> 16, air->stranger & 0xffff);
    else if (air->silent) text(w->hint, sizeof w->hint, "Something is at the USB port, but it does not answer. Take the power away for some seconds, and start again");
    else if (*error) text(w->hint, sizeof w->hint, "%s", error);         // in another line: the Wi-Fi starts in spite of it
}

struct line { char t[200]; int size, width; };

static struct line fitting(const char *t, int size, bool bold, int room)         // in the largest letters, up to this size, that fit into one line
{
    struct line l = { .size = size < 8 ? 8 : size };
    size_t n = text(l.t, sizeof l.t, "%s", t);
    while (l.size > 8 && paint_width(l.t, strlen(l.t), l.size, bold) > room) l.size -= l.size > 40 ? 2 : 1;
    if (n >= sizeof l.t) n = sizeof l.t - 1;
    while (n && (l.width = paint_width(l.t, strlen(l.t), l.size, bold)) > room) {          // a very long name on a small monitor: dots for its end
        while (--n && (t[n] & 0xc0) == 0x80) { }               // not in the middle of a letter
        text(l.t, sizeof l.t, "%.*s\xe2\x80\xa6", (int)n, t);
    }
    return l;
}

static size_t part(const char *t, int size, int room)          // how many bytes of it one line takes: up to a space, or its first word
{
    size_t last = 0;
    for (size_t i = 1; ; i++) {
        if (t[i] && t[i] != ' ') continue;
        if (last && paint_width(t, i, size, false) > room) return last;
        last = i;
        if (!t[i]) return last;
    }
}

static void sentence(struct canvas *c, int y, int size, int room, const char *t)            // in the middle, on up to three lines
{
    int lines;
    if (!*t) return;
    for (; ; size--) {
        bool fits = true;
        lines = 0;
        for (const char *at = t; *at; lines++) {
            const size_t n = part(at, size, room);
            fits &= paint_width(at, n, size, false) <= room;
            for (at += n; *at == ' '; at++) { }
        }
        if (size <= 8 || (fits && lines <= 3)) break;
    }
    for (; *t && lines--; y += size * 4 / 3) {
        char one[200];
        const size_t n = part(t, size, room);
        text(one, sizeof one, "%.*s", (int)n, t);
        const struct line l = fitting(one, size, false, room);
        paint_text(c, (c->w - l.width) / 2, y, l.size, false, SOFT, l.t);
        for (t += n; *t == ' '; t++) { }
    }
}

static uint32_t color(const struct air_words *w) { return w->address ? GREEN : w->trouble ? RED : INK; }

struct rect air_moves(const struct canvas *c)
{
    const struct size s = size_of(c->w, c->h);
    const int w = S(420), h = S(8) < 2 ? 2 : S(8);
    return (struct rect){ (c->w - w) / 2, c->h / 2 + S(166), w, h };
}

void air_page(struct canvas *c, const struct air_words *w, unsigned ms, bool all)
{
    const struct size s = size_of(c->w, c->h);
    const int room = c->w - 2 * S(40), cat = S(250);
    if (all) {
        paint_box(c, (struct rect){ 0, 0, c->w, c->h }, 0, 0xffffff, 0xffffff, 256);
        paint_cat(c, (c->w - cat * 452 / 700) / 2, c->h / 2 - S(330), cat);
        const struct line way = fitting(w->way, S(34), false, room), state = fitting(w->state, w->address ? S(150) : S(84), true, room);
        paint_text(c, (c->w - way.width) / 2, c->h / 2 - S(20), way.size, false, SOFT, way.t);
        paint_text(c, (c->w - state.width) / 2, c->h / 2 + (w->address ? S(125) : S(95)), state.size, true, color(w), state.t);
        sentence(c, c->h / 2 + S(235), S(30), room, w->hint);
    }
    if (w->trouble || w->address) return;                      // then nothing moves
    const struct rect r = air_moves(c);
    const int part = r.w / 4, way = r.w - part, at = (int)(ms / 4 % (2 * way));
    paint_box(c, r, 0, 0xffffff, 0xffffff, 256);
    paint_box(c, r, r.h / 2, 0xe2e2e6, 0xe2e2e6, 256);
    paint_box(c, (struct rect){ r.x + (at < way ? at : 2 * way - at), r.y, part, r.h }, r.h / 2, BLUE, BLUE, 256);
}

void air_line(struct canvas *c, const struct air_words *w)
{
    const struct size s = size_of(c->w, c->h);
    const int room = c->w / 2 - S(20), x = S(20), y = S(BAR) + S(50);
    const bool more = *w->hint && (!w->trouble || w->own);     // with trouble, a window of the desktop says what to do, but for some
    char under[320];
    text(under, sizeof under, "%s%s%s", w->way, more ? "  \xc2\xb7  " : "", more ? w->hint : "");
    const struct line state = fitting(w->state, S(44), true, room), way = fitting(under, S(18), false, more ? c->w * 3 / 4 : room);
    paint_box(c, (struct rect){ x - S(8), S(BAR) + S(8), (state.width > way.width ? state.width : way.width) + 2 * S(8), S(80) }, S(12), 0xffffff, 0xffffff, 200);
    paint_text(c, x, y, state.size, true, color(w), state.t);
    paint_text(c, x, y + S(26), way.size, false, SOFT, way.t);
}
