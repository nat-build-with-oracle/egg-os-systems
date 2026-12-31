// The page and the line for somebody two metres away (src/core/air.c): each state says something, all of it fits on every monitor, and nothing lies
// on top of something else.
#include "../src/core/core.h"
#include "../src/core/desktop.h"
#include "../src/core/air.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
#define CHECK(good, ...) do { if (!(good)) { failed++; printf("FAILED  "); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct box { int left, top, right, bottom; };                  // right and bottom do not belong to it; empty: right is 0
static struct box changed(const struct canvas *a, const uint32_t *before)
{
    struct box b = { a->w, a->h, 0, 0 };
    for (int y = 0; y < a->h; y++) {
        const uint32_t *now = a->px + (size_t)y * a->w, *old = before + (size_t)y * a->w;
        if (!memcmp(now, old, a->w * sizeof *now)) continue;   // most lines are as they were
        if (y < b.top) b.top = y;
        b.bottom = y + 1;
        for (int x = 0; x < a->w; x++)
            if (now[x] != old[x]) {
                if (x < b.left) b.left = x;
                if (x >= b.right) b.right = x + 1;
            }
    }
    return b;
}

static const int sizes[][2] = { { 640, 400 }, { 640, 480 }, { 800, 480 }, { 800, 600 }, { 1024, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 },
    { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 }, { 3840, 2160 }, { 4096, 2160 }, { 480, 800 }, { 720, 1280 }, { 1080, 1920 } };

static int drawn;
static void look(const struct air_words *w, const char *what)
{
    static struct air_words before[400];                       // the same words need no second look
    for (int i = 0; i < drawn; i++) if (!memcmp(&before[i], w, sizeof *w)) return;
    before[drawn++] = *w;
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        struct canvas c = { .w = sizes[i][0], .h = sizes[i][1] };
        if (c.w > 2000 && drawn % 10 != 1) continue;           // large ones take long, and have the most room
        const size_t n = (size_t)c.w * c.h * sizeof *c.px;
        uint32_t *cat = malloc(n), *white = malloc(n);
        c.px = malloc(n);                                      // each exactly as large as it has to be: the sanitizer sees who goes over the edge
        for (size_t p = 0; p < n / sizeof *white; p++) white[p] = 0xffffff;

        // One line after the other, alone with the cat: where does it stand?
        struct air_words part = { .trouble = AGAIN };          // trouble: nothing moves
        air_page(&c, &part, 0, true);
        struct box at[5] = { changed(&c, white) };
        memcpy(cat, c.px, n);
        for (int k = 0; k < 3; k++) {
            part = *w;
            if (!part.address) part.trouble = AGAIN;
            if (k != 0) *part.way = 0;
            if (k != 1) *part.state = 0;
            if (k != 2) *part.hint = 0;
            air_page(&c, &part, 0, true);
            at[k + 1] = changed(&c, cat);
        }
        if (!w->trouble && !w->address) {
            const struct rect r = air_moves(&c);
            at[4] = (struct box){ r.x, r.y, r.x + r.w, r.y + r.h };
        }
        static const char *const names[] = { "the cat", "which Wi-Fi", "the large line", "the sentence", "what moves" };
        const int edge = c.w / 100;
        int bottom = 0;
        for (int k = 0; k < 5; k++) {
            if (!at[k].right) continue;
            CHECK(at[k].left >= edge && at[k].right <= c.w - edge && at[k].top >= edge / 2 && at[k].bottom <= c.h - edge / 2,
                  "%s, %dx%d: %s goes to the edge: %d..%d, %d..%d", what, c.w, c.h, names[k], at[k].left, at[k].right, at[k].top, at[k].bottom);
        }
        static const int order[] = { 0, 1, 2, 4, 3 };          // from the top to the bottom
        for (int k = 0; k < 5; k++) {
            const struct box *b = &at[order[k]];
            if (!b->right) continue;
            CHECK(b->top >= bottom, "%s, %dx%d: %s begins at %d, on top of what ends at %d", what, c.w, c.h, names[order[k]], b->top, bottom);
            bottom = b->bottom;
        }
        if (w->address) CHECK((at[2].bottom - at[2].top) * 14 >= (c.w < c.h ? c.w * 9 / 16 : c.h), "%s, %dx%d: the address is only %d pixels high",
                              what, c.w, c.h, at[2].bottom - at[2].top);

        // All of it, as it is; what moves stays in its place
        air_page(&c, w, 0, true);
        memcpy(cat, c.px, n);
        const struct rect r = air_moves(&c);
        for (unsigned ms = 0; ms < 2500; ms += 411) {
            air_page(&c, w, ms, false);
            const struct box b = changed(&c, cat);
            CHECK(!b.right || (b.left >= r.x && b.right <= r.x + r.w && b.top >= r.y && b.bottom <= r.y + r.h), "%s, %dx%d: it moves outside of its place", what, c.w, c.h);
        }
        // The line on the desktop: below the bar, in the left half
        memcpy(c.px, white, n);
        for (size_t p = 0; p < n / sizeof *white; p++) c.px[p] = cat[p] = 0x406080;
        air_line(&c, w);
        const struct box b = changed(&c, cat);
        CHECK(b.right && b.right <= (*w->hint && (!w->trouble || w->own) ? c.w * 4 / 5 : c.w / 2 + c.w / 50) && b.bottom <= c.h / 3, "%s, %dx%d: the line on the desktop ends at %d, %d", what, c.w, c.h, b.right, b.bottom);
        free(c.px), free(cat), free(white);
    }
}

int main(void)
{
    static const char *const names[] = { "cat lab", "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "\xe0\xb8\x9a\xe0\xb9\x89\xe0\xb8\xb2\xe0\xb8\x99\xe0\xb9\x81\xe0\xb8\xa1\xe0\xb8\xa7",
                                         "\xff\xfe\x80 \xc3", "" };
    static const char wrong[] = "vnc.txt, line 26: wifi_password is 8 to 63 characters, or the 64 digits that a router made of them, and this is something else altogether";
    static const struct { const char *what; struct air air; } airs[] = {
        { "asks USB", { .way = AIR_ASKS_USB } }, { "stick", { .way = AIR_STICK } }, { "board", { .way = AIR_BOARD } },
        { "stick failed", { .way = AIR_BOARD, .failed = true } }, { "too late", { .way = AIR_BOARD, .late = true } },
        { "stranger", { .way = AIR_BOARD, .stranger = 0x148f5370 } },
        { "silent", { .way = AIR_BOARD, .silent = true } },
        { "stick failed, and says why", { .way = AIR_BOARD, .failed = true, .why = "firmware/rt2870.bin is not on the card, or not the one with 8192 bytes" } },
        { "stick with TKIP, and says why", { .way = AIR_STICK, .unfit = AIR_TKIP, .why = "waited in vain for 1208: ffffffff" } },
        { "stick without an answer", { .way = AIR_STICK, .answer = "does not answer, and does not confirm what we send", .dbm = -100, .heard = 127 } },
        { "board, one other is heard", { .way = AIR_BOARD, .answer = "", .dbm = -71, .heard = 1 } },
        { "cable", { .way = AIR_CABLE } }, { "cable too late", { .way = AIR_STICK, .unused = true } },
        { "board with 802.11w", { .way = AIR_BOARD, .unfit = AIR_PROTECTED, .why = "" } },
    };
    int said = 0;
    for (size_t n = 0; n < sizeof names / sizeof *names; n++)
        for (size_t a = 0; a < sizeof airs / sizeof *airs; a++)
            for (int wifi = 0; wifi <= WIFI_JOINED; wifi++)
                for (int more = 0; more < 8; more++) {
                    const char *address = more & 1 ? "255.255.255.255" : "", *error = more & 2 ? wrong : "";
                    const unsigned waits = more & 4 ? 60000 : 0;
                    struct air_words w;
                    char what[200];
                    memset(&w, 0x5a, sizeof w);
                    air_say(&w, names[n], error, wifi, &airs[a].air, address, waits);
                    snprintf(what, sizeof what, "network %zu, %s, state %d, %s%s%s", n, airs[a].what, wifi, *address ? "address " : "", *error ? "mistake " : "", waits ? "waits" : "");
                    CHECK(*w.way && *w.state, "%s: it says nothing: \"%s\" \"%s\"", what, w.way, w.state);
                    CHECK(!w.trouble || *w.hint, "%s: \"%s\", but not what to do", what, w.state);
                    CHECK(!w.address == !(*names[n] && *address && wifi == WIFI_JOINED), "%s: address %d", what, w.address);
                    CHECK(!w.address || !strcmp(w.state, address), "%s: \"%s\" instead of the address", what, w.state);
                    CHECK(!(w.address && w.trouble), "%s: an address, and trouble", what);
                    said++;
                    // Drawn: everything with the longest name and a stick, which has the longest words; the others with an address, and what only they say
                    const bool own = (wifi == WIFI_NOT_WPA2 && airs[a].air.unfit) || (wifi == WIFI_STICK_DEAD && airs[a].air.why) ||
                                     ((wifi == WIFI_NO_ANSWER || wifi == WIFI_NOT_THERE) && airs[a].air.heard);
                    if (n == 1 ? a == 1 || (wifi == WIFI_JOINED && more < 2) || (own && !more) : wifi == WIFI_JOINED && more == 1) look(&w, what);
                }
    struct air_words none;
    air_say(&none, "", "There is no vnc.txt on the SD card", WIFI_STARTS, &airs[0].air, "", 0);
    CHECK(!strcmp(none.state, "vnc.txt is missing") && none.trouble == STUCK, "without vnc.txt it says \"%s\"", none.state);
    look(&none, "no vnc.txt");
    air_say(&none, "", CARD_SILENT, WIFI_STARTS, &airs[0].air, "", 0);
    CHECK(!strcmp(none.state, "The SD card cannot be read") && none.trouble == STUCK, "with a card that cannot be read it says \"%s\"", none.state);
    look(&none, "card cannot be read");
    int large = 0;
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) large += sizes[i][0] > 2000;
    if (!failed) printf("ok      %d situations have words. %d different ones, drawn on %zu monitors, and every tenth on %d large ones: all of it fits\n",
                        said, drawn, sizeof sizes / sizeof *sizes - large, large);
    return failed != 0;
}
