// The monitor: seven lines, a bar, and a field for the text. All letters are those of Flow OS (thai.h), so Thai stands as it should.
#include "pi.h"
#include "thai.h"
#include <circle/bcmframebuffer.h>
#include <string.h>

enum { LETTERS = 500, FOLDED = 8 };
static CBcmFrameBuffer *frame;
static u32 *pixels, *shadow;                                   // shadow: the same picture in quick memory
static int width, height, pitch, side;
static struct field { int y, h, em; char text[1500]; u32 colour; } field[LINES];
static u16 *ink;
static void *work;
static int bar_y, bar_h, bar_was = -1;
static u32 bar_colour;

static void box(int x, int y, int w, int h, u32 colour)
{
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) shadow[j * width + i] = colour | 0xff000000;
}

static void show(int y, int h) { for (int j = y; j < y + h; j++) memcpy(pixels + j * pitch, shadow + j * width, (size_t)width * 4); }

bool screen_start(void)
{
    frame = new CBcmFrameBuffer(0, 0, 32);                     // the size that the monitor likes
    if (!frame->Initialize() || frame->GetDepth() != 32) return false;
    width = (int)frame->GetWidth(), height = (int)frame->GetHeight(), pitch = (int)frame->GetPitch() / 4;
    side = width / 16;
    // of 100 parts of the height: where a line begins, how high it is, how large its letters are
    static const struct { int y, h, em; } plan[LINES] = { { 3, 11, 7 }, { 15, 6, 3 }, { 23, 7, 4 }, { 30, 7, 4 }, { 37, 7, 4 }, { 45, 7, 4 }, { 93, 6, 3 }, { 59, 33, 8 } };
    for (int i = 0; i < LINES; i++) {
        const int em = height * plan[i].em / 100;
        field[i].y = height * plan[i].y / 100, field[i].h = height * plan[i].h / 100, field[i].em = em < THAI_LARGEST ? em : THAI_LARGEST;
    }
    bar_y = height * 54 / 100, bar_h = height * 3 / 100;
    shadow = new u32[(size_t)width * (size_t)height];
    ink = new u16[(size_t)width * (size_t)field[LINES - 1].h];  // the highest one
    work = new u8[thai_work(THAI_LARGEST)];
    pixels = (u32 *)(uintptr)frame->GetBuffer();
    box(0, 0, width, height, NIGHT);
    show(0, height);
    return true;
}

void screen(int line, enum colour colour, const char *format, ...)
{
    static char what[sizeof field->text];
    static struct thai letters[LETTERS + 1];
    va_list a;
    va_start(a, format);
    text_list(what, sizeof what, format, a);
    va_end(a);
    struct field *f = &field[line];
    if (!pixels || (f->colour == colour && !strcmp(f->text, what))) return;
    memcpy(f->text, what, sizeof what);
    f->colour = colour;
    struct plate p = { side, f->y, width - 2 * side, f->h, { colour, colour, colour, colour }, ink };
    memset(ink, 0, (size_t)p.w * (size_t)p.h * sizeof *ink);
    const int n = thai_read(letters, LETTERS + 1, what, strlen(what)), wide = p.w * THAI_EM;
    int begin[FOLDED + 1], em = f->em, fits, rows;
    do {                                                       // a long text gets smaller letters
        fits = (f->h - em / 8) / (em * 3 / 2);            // room for the signs above and below, and for what reaches to the left
        if (fits < 1) fits = 1;
        if (fits > FOLDED) fits = FOLDED;
        rows = thai_lines(letters, n, wide / em - THAI_EM / 8, begin, fits);
    } while (rows && begin[rows] < n && em > height / 40 && (em = em * 5 / 6));
    for (int i = 0; i < rows; i++) thai_ink(&p, work, em, em / 8 * 256, (i * em * 3 / 2 + em * 5 / 4) * 256, letters, begin[i], begin[i + 1]);
    box(0, f->y, width, f->h, NIGHT);
    thai_draw(&p, shadow + f->y * width, (size_t)width * 4, width, f->y, f->y + f->h, 256);
    show(f->y, f->h);
    memset(what, 0, sizeof what);
}

void screen_level(float part, enum colour colour)
{
    const int w = width - 2 * side, n = part <= 0 ? 0 : part >= 1 ? w : (int)((float)w * part);
    if (!pixels || (n == bar_was && (u32)colour == bar_colour)) return;
    bar_was = n, bar_colour = colour;
    box(side, bar_y, w, bar_h, 0x1c2833);
    box(side, bar_y, n, bar_h, colour);
    show(bar_y, bar_h);
}
