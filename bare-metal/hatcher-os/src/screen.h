// The monitor, as lines of letters
#pragma once
#include <circle/types.h>

enum { COLUMNS = 50, ROWS = 17 };
enum colour : u32 { NIGHT = 0x101820, TITLE = 0xffc93c, GREY = 0x7c8b98, WHITE = 0xf2f5f7, GREEN = 0x5fd38d, RED = 0xff6b5e, BLUE = 0x6cc4ff };
bool screen_start(void);
void screen(int row, int column, int to, enum colour c, const char *format, ...) __attribute__((format(printf, 5, 6)));    // from column up to "to"; the rest becomes empty
