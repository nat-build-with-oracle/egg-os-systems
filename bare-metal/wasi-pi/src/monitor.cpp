#include "kernel.h"
#include <letters.h>                                           // of ../../flow-os-pi
#include <string.h>

enum { LEFT = 24, TOP = 14, BAR = 36, BACK = 0x0b1020, BAR_BACK = 0x1a2747 };
static struct terminal terminal;
static bool there, pictures;                                   // there: a monitor. pictures: the program has it
static int on;                                                 // the page that is on it
static char state[MOST_COLUMNS];
static int state_ink;
static bool state_new;
static uint32_t *piece;                                        // some lines of the picture, in fast memory
static uint32_t drawn;

static uint32_t colour(int ink)
{
    static const uint32_t of[] = {
        0x5c6784, 0xff7b72, 0x7ee08a, 0xf2cc60, 0x79b8ff, 0xd2a8ff, 0x76e3ea, 0xd8dee9, 0x8b95b0, 0xffa198, 0xa5f0ae, 0xffe08a, 0xa5d6ff, 0xe2c5ff, 0xb3f0ff, 0xffffff,
        0xe8ecf4, 0xffb469, 0x7f8db0, 0x7ee08a, 0xff7b72,
    };
    return of[ink >= 0 && ink < (int)(sizeof of / sizeof *of) ? ink : INK_USUAL];
}

static size_t utf8(char *to, uint32_t c)
{
    if (c < ' ') c = ' ';
    if (c < 0x80) return to[0] = (char)c, 1;
    if (c < 0x800) return to[0] = (char)(0xc0 | c >> 6), to[1] = (char)(0x80 | (c & 63)), 2;
    if (c < 0x10000) return to[0] = (char)(0xe0 | c >> 12), to[1] = (char)(0x80 | (c >> 6 & 63)), to[2] = (char)(0x80 | (c & 63)), 3;
    return to[0] = (char)(0xf0 | (c >> 18 & 7)), to[1] = (char)(0x80 | (c >> 12 & 63)), to[2] = (char)(0x80 | (c >> 6 & 63)), to[3] = (char)(0x80 | (c & 63)), 4;
}

static void fill(int h, uint32_t c) { for (int i = 0; i < screen.w * h; i++) piece[i] = c; }
static void bring(int page, int y, int h)                      // from the fast memory to the monitor
{
    for (int i = 0; i < h && y + i < screen.h; i++) memcpy((char *)screen_page(page) + (size_t)(y + i) * screen.pitch, piece + i * screen.w, (size_t)screen.w * 4);
}

static void row(int page, int y)
{
    static char word[4 * MOST_COLUMNS + 1];
    const struct letters *const l = &letters_large;
    const struct cell *const cell = terminal_row(&terminal, y);
    fill(l->h, BACK);
    for (int x = 0; x < terminal.columns; ) {
        const int from = x, ink = cell[x].ink;
        size_t n = 0;
        for (; x < terminal.columns && cell[x].ink == ink; x++) n += utf8(word + n, cell[x].code);
        word[n] = 0;
        letters_draw(piece, (size_t)screen.w * 4, screen.w, 0, l->h, l, LEFT + from * l->w, 0, word, colour(ink), 255);
    }
    bring(page, TOP + y * l->h, l->h);
    terminal.changed[y] = false;
}

static void bar(int page)
{
    fill(BAR, BAR_BACK);
    letters_draw(piece, (size_t)screen.w * 4, screen.w, 0, BAR, &letters_large, LEFT, (BAR - letters_large.h) / 2, state, colour(state_ink), 255);
    bring(page, screen.h - BAR, BAR);
    state_new = false;
}

static void all(int page)
{
    fill(TOP, BACK);
    bring(page, 0, TOP);
    for (int y = 0; y < terminal.rows; y++) row(page, y);
    for (int y = TOP + terminal.rows * letters_large.h; y < screen.h - BAR; y++) fill(1, BACK), bring(page, y, 1);
    bar(page);
}

bool monitor_start(void)
{
    terminal_start(&terminal, 80, 25);                         // so that there is one for whoever writes
    there = screen_open(1280, 720);
    if (!there) return false;
    piece = new uint32_t[(size_t)screen.w * BAR];
    terminal_start(&terminal, (screen.w - 2 * LEFT) / letters_large.w, (screen.h - TOP - BAR - 6) / letters_large.h);
    all(0);
    screen_flip(0);
    return true;
}

int monitor_page(void) { return on; }
void monitor_put(int ink, const char *s, size_t n) { terminal_put(&terminal, ink, s, n); }

void monitor_state(int ink, const char *format, ...)
{
    char now_is[sizeof state];
    va_list a;
    va_start(a, format);
    text_list(now_is, sizeof now_is, format, a);
    va_end(a);
    if (ink == state_ink && !strcmp(now_is, state)) return;
    memcpy(state, now_is, sizeof state);
    state_ink = ink, state_new = true;
}

void monitor_picture(int page)
{
    if (!there || page < 0 || page >= screen.pages) return;
    screen_flip(page);
    on = page, pictures = true;
}

void monitor_again(bool text)
{
    if (!there || !pictures) return;
    if (!text) { state_new = true; return; }                   // its last picture stays, with the line at the bottom
    pictures = false;
    on = (on + 1) % screen.pages;
    all(on);
    screen_flip(on);
}

void monitor_draw(void)
{
    if (!there || now() - drawn < 40) return;
    drawn = now();
    if (pictures) {
        if (state_new && !program_runs()) bar(on);
        return;
    }
    for (int y = 0; y < terminal.rows; y++) if (terminal.changed[y]) row(on, y);
    if (state_new) bar(on);
}
