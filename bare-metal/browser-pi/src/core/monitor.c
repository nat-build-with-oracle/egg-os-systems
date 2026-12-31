#include "monitor.h"
#include "host.h"
#include "letters.h"
#include "state.h"
#include "thai.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const phase_name[PHASES] = { "STARTS", "BAD SETTINGS", "NO ADAPTER", "NO CABLE", "JOINS THE WI-FI", "NETWORK NOT FOUND", "WRONG PASSWORD", "NO ADDRESS", "NO INTERNET", "NO TIME", "BROWSER STARTS", "READY" };

enum { INK = 0x10151d, CARD = 0x1a222e, WHITE = 0xf4f1ea, GREY = 0x93a1b5, GREEN = 0x55d68b, AMBER = 0xffc247, RED = 0xff6b5e, LETTERS = 300 };

static int W, H, bar;
static uint32_t *picture, *page;                               // what the monitor shows; the page alone, below the bar
static uint16_t *plate;
static void *work;
static bool there;
static int lock, drawn = -1;
static int64_t faded;                                          // the warning that was drawn ends then

bool monitor_start(int width, int height)
{
    W = width, H = height;
    monitor_page_size(W, H, &width, &height);
    bar = H - height;
    picture = calloc((size_t)W * (size_t)H, sizeof *picture);
    page = calloc((size_t)W * (size_t)height, sizeof *page);
    plate = malloc((size_t)W * 200 * sizeof *plate);
    work = malloc(thai_work(THAI_LARGEST));
    for (int i = 0; page && i < W * height; i++) page[i] = INK;
    return picture && page && plate && work;
}

void monitor_page_size(int width, int height, int *page_width, int *page_height)
{
    const int top = height / 9 < 64 ? 64 : height / 9;
    *page_width = width, *page_height = height - top;
}

void monitor_page(const uint8_t *rgb, int w, int h)
{
    while (__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE)) pause_ms(2);
    there = rgb != NULL;
    for (int y = 0; page && y < H - bar; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *p = rgb && x < w && y < h ? rgb + ((size_t)y * (size_t)w + (size_t)x) * 3 : NULL;
            page[(size_t)y * (size_t)W + (size_t)x] = p ? (uint32_t)(p[0] << 16 | p[1] << 8 | p[2]) : INK;
        }
    __atomic_store_n(&lock, 0, __ATOMIC_RELEASE);
}

static void box(int x, int y, int w, int h, uint32_t colour)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < H; j++)
        for (int i = x < 0 ? 0 : x; i < x + w && i < W; i++) picture[(size_t)j * (size_t)W + (size_t)i] = colour;
}

// Text in Thai and English, its first line on the base line y. Returns the base line for what comes below
static int words(int x, int y, int width, int size, uint32_t colour, int lines, const char *text)
{
    static struct thai t[LETTERS + 1];
    int begin[5], height = size * 3 / 2;
    if (lines > 4) lines = 4;
    const int n = thai_read(t, LETTERS + 1, text, strlen(text)), count = thai_lines(t, n, (int)((int64_t)width * THAI_EM / size), begin, lines);
    if (height > 200) height = 200;
    for (int i = 0; i < count; i++, y += height) {
        struct plate p = { .x = 0, .y = y - size * 11 / 10, .w = W, .h = height, .px = plate };
        for (int c = 0; c < 4; c++) p.colour[c] = colour;
        memset(plate, 0, (size_t)W * (size_t)height * sizeof *plate);
        thai_ink(&p, work, size, x * 256, (y - p.y) * 256, t, begin[i], begin[i + 1]);
        const int from = p.y < 0 ? 0 : p.y, to = p.y + p.h > H ? H : p.y + p.h;
        if (from < to) thai_draw(&p, picture + (size_t)from * (size_t)W, (size_t)W * 4, W, from, to, 256);
    }
    return y;
}

static void mono(const struct letters *l, int x, int y, uint32_t colour, const char *text) { letters_draw(picture, (size_t)W * 4, W, 0, H, l, x, y, text, colour, 255); }

static int signs(const char *t)                                // characters of a text in UTF-8
{
    int n = 0;
    for (; *t; t++) n += (*t & 0xc0) != 0x80;
    return n;
}

static void card(uint32_t colour, const char *head, const char *text, const char *detail)
{
    const int size = H / 11, w = W * 3 / 4, h = size * 9 / 2, x = (W - w) / 2, y = bar + (H - bar - h) / 2;
    letters_shade(picture + (size_t)bar * (size_t)W, (size_t)W * 4, W, bar, H, 0, bar, W, H - bar, there ? 90 : 256);
    box(x, y, w, h, CARD);
    box(x, y, w, 6, colour);
    int at = words(x + size / 2, y + size * 3 / 2, w - size, size, colour, 1, head);
    at = words(x + size / 2, at - size / 3, w - size, size * 2 / 5, WHITE, 2, text);
    if (*detail) words(x + size / 2, at, w - size, size / 3, GREY, 2, detail);
}

const uint32_t *monitor_draw(void)
{
    const int version = __atomic_load_n(&state->version, __ATOMIC_SEQ_CST);
    const int64_t now = now_ms();
    if (version == drawn && (!faded || now < faded)) return NULL;
    drawn = version;
    if (__atomic_exchange_n(&lock, 1, __ATOMIC_ACQUIRE)) { drawn--; return NULL; }
    memcpy(picture + (size_t)bar * (size_t)W, page, (size_t)W * (size_t)(H - bar) * 4);
    __atomic_store_n(&lock, 0, __ATOMIC_RELEASE);

    const enum phase phase = state->phase;
    const bool ready = phase == READY;
    const uint32_t colour = ready ? GREEN : phase == STARTS || phase == BROWSER_STARTS || phase == NO_TIME || phase == JOINS_WIFI ? AMBER : RED;
    char text[520], right[120] = "";
    box(0, 0, W, bar, INK);
    box(0, bar - 2, W, 2, colour);
    box(20, 16, 14, 28, colour);
    if (*state->address) snprintf(text, sizeof text, "http://%s:%d/mcp", state->address, state->port);
    else snprintf(text, sizeof text, "%s", phase_name[phase]);
    mono(&letters_large, 48, 16, WHITE, text);
    if (*state->did) snprintf(right, sizeof right, "%s  %s", state->agent, state->did);
    else if (ready) snprintf(right, sizeof right, "no agent yet");
    mono(&letters_small, W - 20 - signs(right) * letters_small.w, 20, GREY, right);
    if (ready && there) {
        snprintf(text, sizeof text, "%s   %s", state->title, state->url);
        words(48, bar - 12, W - 68, 17, GREY, 1, text);
    }

    static const char *const says[PHASES] = {
        [STARTS] = "One moment.",
        [BAD_SETTINGS] = "The card needs a line for this board.",
        [NO_ADAPTER] = "Plug a USB network adapter or a USB Wi-Fi stick into the USB socket of this board.",
        [NO_CABLE] = "The adapter is there. Plug a network cable into it, and its other end into your router.",
        [JOINS_WIFI] = "One moment.",
        [NO_NETWORK] = "No Wi-Fi here has the name that stands on the card. Is it spelled the same, and is it one with 2.4 GHz? It looks again and again.",
        [WRONG_PASSWORD] = "The Wi-Fi is there, but it does not accept the password from the card. It tries again and again.",
        [NO_LEASE] = "The way into the network is there, but nobody in this network gives out addresses (DHCP). It asks again and again.",
        [NO_INTERNET] = "This board has an address, but it does not reach the internet. It goes on by itself when that is back.",
        [NO_TIME] = "This board has no clock of its own and asks the internet for the time. Without it, no https page opens.",
        [BROWSER_STARTS] = "The browser starts.",
    };
    if (!ready) {
        const bool again = phase == BROWSER_STARTS && state->browser_starts > 1;
        card(colour, again ? "THE BROWSER STOPPED" : phase_name[phase], again ? "It starts again by itself. Agents have to open their page anew." : says[phase], state->detail);
    } else if (!there) {
        snprintf(text, sizeof text, "An agent can connect to http://%s:%d/mcp with its token.", state->address, state->port);
        card(GREEN, "READY", text, "The page that it opens will be shown here.");
    }
    faded = 0;
    if (now < state->warning_until) {
        const int h = 48;
        faded = state->warning_until;
        box(0, H - h, W, h, AMBER);
        words(48, H - 15, W - 68, 22, INK, 1, state->warning);
    }
    return picture;
}
