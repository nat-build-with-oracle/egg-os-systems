// The monitor: one line for each step, large enough to read from across the room, and below them what is wrong and what happens next
#include "loader.h"
#include <circle/bcmframebuffer.h>
#include <circle/chargenerator.h>
#include <stdarg.h>
#include <string.h>

enum : u32 { NIGHT = 0x101820, TITLE = 0xffc93c, GREY = 0x5c6b78, WHITE = 0xf2f5f7, GREEN = 0x5fd38d, RED = 0xff6b5e, BAR = 0x24323e };
enum { COLUMNS = 48, LABEL = 11, ROWS = 14, FIRST = 3, NOTE = 11, NOTES = 3 };
static const char *names[STEPS] = { "CARD", "ADAPTER", "CABLE", "ADDRESS", "SERVER", "DOWNLOAD", "CHECK", "START" };

int show_width, show_height;
static CBcmFrameBuffer *screen;
static u32 *pixels;
static unsigned pitch, dot, left, top;
static CCharGenerator *letters;
static struct cell { char c; u32 colour; } shown[ROWS][COLUMNS];
static int bar_shown = -1;
static bool big;                                               // show_big() has the monitor

static void box(unsigned x, unsigned y, unsigned w, unsigned h, u32 colour)
{
    for (unsigned j = y; j < y + h && j < (unsigned)show_height; j++)
        for (unsigned i = x; i < x + w && i < (unsigned)show_width; i++) pixels[j * pitch + i] = colour | 0xff000000;
}

static void put(int row, int column, const char *s, u32 colour, int to)         // up to this column; the rest becomes empty
{
    if (!pixels || big) return;
    for (; column < to; column++) {
        const struct cell c = { *s ? *s++ : ' ', colour };
        struct cell *was = &shown[row][column];
        if (was->c == c.c && (was->colour == c.colour || c.c == ' ')) continue;
        *was = c;
        const unsigned x = left + (unsigned)column * 8 * dot, y = top + (unsigned)row * 16 * dot;
        box(x, y, 8 * dot, 16 * dot, NIGHT);
        for (unsigned j = 0; j < 16; j++)
            for (unsigned i = 0; i < 8; i++)
                if (letters->GetPixel(c.c, i, j)) box(x + i * dot, y + j * dot, dot, dot, colour);
    }
}

bool show_start(void)
{
    screen = new CBcmFrameBuffer(0, 0, 32);                    // the size that the monitor likes
    if (!screen->Initialize() || screen->GetDepth() != 32) return false;
    show_width = (int)screen->GetWidth(), show_height = (int)screen->GetHeight();
    pitch = screen->GetPitch() / 4;
    pixels = (u32 *)(uintptr)screen->GetBuffer();
    letters = new CCharGenerator(Font8x16);
    const unsigned a = (unsigned)show_width / (8 * COLUMNS), b = (unsigned)show_height / (16 * ROWS);
    dot = a < b ? a : b;
    if (!dot) dot = 1;
    left = ((unsigned)show_width - 8 * COLUMNS * dot) / 2;
    top = (unsigned)show_height > 16 * ROWS * dot ? ((unsigned)show_height - 16 * ROWS * dot) / 2 : 0;
    box(0, 0, (unsigned)show_width, (unsigned)show_height, NIGHT);
    put(0, 0, "net-boot-pi", TITLE, 12);
    put(0, 12, VERSION, GREY, COLUMNS);
#ifdef CARD_UPGRADE
    put(1, 0, "brings a newer loader onto the card", GREY, COLUMNS);
#else
    put(1, 0, "gets its system from the card or the network", GREY, COLUMNS);
#endif
    show(CARD, WAITS, "-");
    show_again();
    return true;
}

static void line(enum step s, enum state is, const char *what)
{
    static const u32 colour[] = { GREY, WHITE, GREEN, RED };
    put(FIRST + s, 0, names[s], colour[is], LABEL);
    put(FIRST + s, LABEL, what, is == DONE ? WHITE : colour[is], COLUMNS);
}

void show(enum step s, enum state is, const char *format, ...)
{
    static char last[STEPS][80];
    char what[80];
    va_list a;
    va_start(a, format);
    text_list(what, sizeof what, format, a);
    va_end(a);
    line(s, is, what);
    if (is != WAITS && strcmp(what, last[s]) && s != DOWNLOAD) say("%s: %s", names[s], what);           // the download has its own words for the log
    memcpy(last[s], what, sizeof what);
    if (s == DOWNLOAD && bar_shown >= 0) {                     // the letters have wiped some of it away
        const int percent = bar_shown;
        bar_shown = -2;
        show_part(percent);
    }
}

void show_name(enum step s, const char *name)
{
    if (!strcmp(names[s], name)) return;
    names[s] = name;
    show(s, WAITS, "-");
}

void show_driver(const char *what) { put(2, 0, what, BAR + 0x202020, COLUMNS); }

void show_again(void)
{
    for (int s = ADAPTER; s < STEPS; s++) show((enum step)s, WAITS, "-");
    show_part(-1);
}

void show_part(int percent)                                    // a line below the word "DOWNLOAD"
{
    if (!pixels || percent == bar_shown) return;
    const unsigned x = left + LABEL * 8 * dot, y = top + (FIRST + DOWNLOAD + 1) * 16 * dot - dot, all = (COLUMNS - LABEL) * 8 * dot;
    const unsigned part = percent < 0 ? 0 : all * (unsigned)percent / 100;
    box(x, y, part, dot, GREEN);
    box(x + part, y, all - part, dot, percent < 0 ? NIGHT : BAR);
    bar_shown = percent;
}

void show_note(enum state is, const char *format, ...)
{
    static char last[COLUMNS * NOTES + 1];
    char what[sizeof last];
    va_list a;
    va_start(a, format);
    text_list(what, sizeof what, format, a);
    va_end(a);
    const char *p = what;
    for (int row = 0; row < NOTES; row++) {                    // a line ends between two words
        size_t n = strlen(p);
        if (n > COLUMNS) {
            n = COLUMNS;
            while (n && p[n] != ' ') n--;
            if (!n) n = COLUMNS;
        }
        char one[COLUMNS + 1];
        memcpy(one, p, n);
        one[n] = 0;
        put(NOTE + row, 0, one, is == FAILED ? RED : is == DONE ? GREEN : TITLE, COLUMNS);
        p += n;
        while (*p == ' ') p++;
    }
    if (*what && strncmp(what, last, 30)) say("%s", what);     // not each second of a countdown
    memcpy(last, what, sizeof what);
}

#ifdef CARD_UPGRADE
static void letters_at(const char *s, unsigned y, unsigned d, u32 colour)       // in the middle of the monitor, one dot of a letter is d wide
{
    const unsigned x = ((unsigned)show_width - (unsigned)strlen(s) * 8 * d) / 2;
    for (unsigned c = 0; s[c]; c++)
        for (unsigned j = 0; j < 16; j++)
            for (unsigned i = 0; i < 8; i++)
                if (letters->GetPixel(s[c], i, j)) box(x + (c * 8 + i) * d, y + j * d, d, d, colour);
}

void show_big(const char *a, const char *b, const char *below)                  // NULL: back to the lines, which come anew
{
    static char was[60];
    if (!pixels) return;
    const u32 ground = a && *a == 'D' ? 0xb00020 : (u32)NIGHT;
    const unsigned d = (unsigned)show_width / (8 * 13), h = (unsigned)show_height;
    if (a && !big) box(0, 0, (unsigned)show_width, h, ground), letters_at(a, h / 8, d, WHITE), letters_at(b, h / 8 + 17 * d, d, WHITE), *was = 0;
    if (a && strcmp(was, below)) {
        box(0, h * 3 / 4, (unsigned)show_width, 16 * dot, ground);
        text(was, sizeof was < COLUMNS + 1 ? sizeof was : COLUMNS + 1, "%s", below);
        letters_at(was, h * 3 / 4, dot, WHITE);
    }
    if (!a && big) box(0, 0, (unsigned)show_width, h, NIGHT), memset(shown, 0, sizeof shown), bar_shown = -1;
    big = a;
}
#endif
