// Letters on the monitor, as large as they fit. Made from ../../net-boot-pi/src/show.cpp
#include "screen.h"
#include "text.h"
#include <circle/bcmframebuffer.h>
#include <circle/chargenerator.h>

static CBcmFrameBuffer *frame;
static u32 *pixels;
static unsigned width, height, pitch, dot, left, top;
static CCharGenerator *letters;
static struct cell { char c; u32 colour; } shown[ROWS][COLUMNS];

static void box(unsigned x, unsigned y, unsigned w, unsigned h, u32 colour)
{
    for (unsigned j = y; j < y + h && j < height; j++)
        for (unsigned i = x; i < x + w && i < width; i++) pixels[j * pitch + i] = colour | 0xff000000;
}

bool screen_start(void)
{
    frame = new CBcmFrameBuffer(0, 0, 32);                     // the size that the monitor likes
    if (!frame->Initialize() || frame->GetDepth() != 32) return false;
    width = frame->GetWidth(), height = frame->GetHeight(), pitch = frame->GetPitch() / 4;
    letters = new CCharGenerator(Font8x16);
    const unsigned a = width / (8 * COLUMNS), b = height / (16 * ROWS);
    dot = a < b ? a : b;
    if (!dot) dot = 1;
    left = width > 8 * COLUMNS * dot ? (width - 8 * COLUMNS * dot) / 2 : 0;
    top = height > 16 * ROWS * dot ? (height - 16 * ROWS * dot) / 2 : 0;
    pixels = (u32 *)(uintptr)frame->GetBuffer();
    box(0, 0, width, height, NIGHT);
    return true;
}

void screen(int row, int column, int to, enum colour colour, const char *format, ...)
{
    char what[COLUMNS + 1];
    va_list a;
    va_start(a, format);
    text_list(what, sizeof what, format, a);
    va_end(a);
    if (!pixels) return;
    for (const char *s = what; column < to; column++) {
        const struct cell c = { *s ? *s++ : ' ', colour };
        struct cell *was = &shown[row][column];
        if ((was->c == c.c || (!was->c && c.c == ' ')) && (was->colour == c.colour || c.c == ' ')) continue;
        *was = c;
        const unsigned x = left + (unsigned)column * 8 * dot, y = top + (unsigned)row * 16 * dot;
        box(x, y, 8 * dot, 16 * dot, NIGHT);
        for (unsigned j = 0; j < 16; j++)
            for (unsigned i = 0; i < 8; i++)
                if (letters->GetPixel(c.c, i, j)) box(x + i * dot, y + j * dot, dot, dot, colour);
    }
}
