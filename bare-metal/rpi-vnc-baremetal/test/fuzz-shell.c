// Any clicks, keys and news on monitors of any size, from 1x1 on: no window gets lost, nothing is drawn outside of the canvas (the
// sanitizers watch that), what moves leaves nothing behind, and to draw only what is new gives the same desktop as to draw all of it.
#include "../src/core/desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static const uint8_t *in;
static size_t left;
static uint32_t chance;                                        // when the input is over it goes on by itself: so a short one tries much, too
static int byte(void)
{
    if (left) return left--, chance = chance * 31 + *in + 1, *in++;
    chance ^= chance << 13, chance ^= chance >> 17, chance ^= chance << 5;
    return chance >> 11 & 255;
}

#ifdef RASPBERRY_PI_OS                                         // one program for the cable and the Wi-Fi, and with its own words for them
#define NET .wireless = a & 2, .online = a & 4, .network = { lines[a & 3], lines[b & 3], lines[b >> 2 & 3] }
#elif defined WIFI                                             // for a Pi without a network port
#define NET .wifi = a >> 1 & 7, .network = a & 128 ? "" : name
#else
#define NET .port = a & 2, .cable = a & 4
#endif

static struct found list[17];
static struct desk d;
static struct shell sh;

static void news(void)
{
    static const char *const lines[] = { "", "Connecting", "A long line that surely goes over the end of its window, and once more over the end of its window", "\xff\xc3" };
    static const struct load load = { 100, 255, 4000, 0, 4294967295 };
    static char name[64];
    const int a = byte(), b = byte();
    d = (struct desk){ .words = { "Waiting for the remote screen", { lines[a & 3], lines[a >> 2 & 3], "", lines[a >> 4 & 3], "x" }, b % 6, b % 5, a >> 6 & 1 ? b % 3 : 0 },
                       .address = a & 1 ? "198.51.100.254" : "", .seconds = a * 4000u, NET, .fixed = a & 8, .rate = 4294967295,
                       .received = a * 0x0101010101010101ull, .servers = list, .count = b % 18, .current = b % 7 - 1, .looking = a & 16,
                       .nobody = a & 32, .mistake = b % 16 == 9, .connected = b & 1, .ready = (b & 3) == 3, .view_only = a & 64, .name = name, .w = a, .h = b,
                       .load = a & 128 ? &load : NULL };
    if (d.words.count > WAITING_LINES) d.words.count = WAITING_LINES;
    for (int i = 0; i < 63; i++) name[i] = list[b % 17].name[i] = i < b % 64 ? a + i * b : 0;
#ifdef RASPBERRY_PI_OS
    for (int i = 0; i < 45; i++) list[b % 17].host[i] = i < a % 46 ? b + i * a : 0;
#else
    list[b % 17].address[0] = a;
#endif
    shell_news(&sh);
}

static struct found pressed;                                   // the server under the button when it went down

static enum ask hand(int x, int y, int buttons)
{
    const bool down = buttons & ~sh.buttons & 1;
    const enum ask ask = shell_pointer(&sh, &d, x, y, buttons);
    if (down && sh.over.part == SPOT_ROW) pressed = list[sh.over.n];
    MUST(ask != ASK_SERVER || !memcmp(&pressed, &list[sh.row], sizeof pressed));       // nobody gets to another one
    return ask;
}

static void sane(int w, int h)
{
    int all = 0;
    for (int i = 0; i < WINDOWS; i++) all |= 1 << sh.order[i];
    MUST(all == (1 << WINDOWS) - 1);
    for (int i = 0; i < WINDOWS; i++) {
        const struct rect r = window_layout(&sh, &d, i).r;
        if (!r.h) continue;
        MUST(r.w > 0 && r.h > 0 && r.y >= 0 && r.y < h && r.x < w && r.x + r.w > 0);
        const struct rect title = spot_place(&sh, &d, (struct spot){ SPOT_TITLE, i });
        MUST(title.y < dock_place(&sh).y);                     // a hand can always get at it
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    in = data, left = size, chance = 1;
    const int kind = byte(), small = kind % 8 == 4 ? 1 : 3;        // large ones take long
    const int wide = byte(), high = byte(), w = 1 + (wide * 3 + (wide & 3)) / small % (kind % 32 == 1 ? 9 : 800), h = 1 + (high * 5 / 2) / small % (kind % 32 == 2 ? 9 : 600);
    const size_t n = (size_t)w * h * 4;
    struct canvas still = { malloc(n), w, h }, behind = { malloc(n), w, h }, c = { malloc(n), w, h }, fresh = { malloc(n), w, h };
    if (!still.px || !behind.px || !c.px || !fresh.px) abort();
    shell_start(&sh, w, h);
    news();
    for (int steps = 0; steps < 40; steps++) {
        const int what = byte();
        enum ask ask = ASK_NOTHING;
        if (what % 8 == 0) news();
        else if (what % 8 == 1) ask = shell_key(&sh, &d, (const uint32_t[]){ 0xff09, 0xff0d, 0xff1b, 0xff51, 0xff54, 'a' }[what / 8 % 6], what < 192);
        else if (what % 8 == 2) sh.pointer = what & 8, sh.moved = true, hand(sh.x, sh.y, sh.buttons);
        else if (what % 8 == 3) {                              // right on something, or the fuzzer would need too long to find it
            sh.pointer = true;
            const struct rect r = spot_place(&sh, &d, (struct spot){ (enum part)(byte() % (SPOT_SHOW + 1)), byte() % WINDOWS });
            if (r.w && r.h) for (int i = 0; i < 2; i++) {
                if (i && what & 64) news();                    // while the button is down
                ask = hand(r.x + r.w / 2, r.y + r.h / 2, i ? 0 : 1);
            }
        } else ask = hand(byte() * w / 255, byte() * h / 255, what >> 3);
        MUST(ask != ASK_SERVER || (sh.row >= 0 && sh.row < d.count));
        MUST(ask == ASK_NOTHING || sh.used);
        sane(w, h);
        if (what & 128) continue;                              // somebody was faster than the monitor
        struct rect r[DESK_MOVES];
        if (sh.changed) {
            desk_draw(&still, &behind, &d, &sh);
            memcpy(c.px, still.px, n);
        }
        desk_move(&c, &still, &d, &sh, steps * 77, r);
        for (int i = 0; i < DESK_MOVES; i++) MUST(!r[i].w || (r[i].x >= 0 && r[i].y >= 0 && r[i].h > 0 && r[i].x + r[i].w <= w && r[i].y + r[i].h <= h));
        MUST(!sh.changed && !sh.moved);
        if (steps % 8) continue;                               // the same, all of it from the start
        struct shell copy = sh;
        copy.all = true;
        desk_draw(&fresh, &fresh, &d, &copy);
        MUST(!memcmp(fresh.px, still.px, n));
        desk_move(&fresh, &still, &d, &copy, steps * 77, r);
        MUST(!memcmp(fresh.px, c.px, n));
    }
    free(still.px), free(behind.px), free(c.px), free(fresh.px);
    return 0;
}
