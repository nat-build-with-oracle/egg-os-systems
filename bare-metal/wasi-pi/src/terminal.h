// The text that a program writes, as the rows and columns of a monitor. Knows the signs that move the cursor and choose a colour (ECMA-48), as far as ordinary programs use them.
// No board is needed for it: test/parts.c gives it nonsense, too
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { MOST_COLUMNS = 240, MOST_ROWS = 80 };
enum ink { INK_USUAL = 16, INK_ERRORS, INK_KERNEL, INK_GOOD, INK_BAD };         // 0 to 15: the colours of a terminal
struct cell { uint32_t code : 24, ink : 8; };                  // a character of Unicode; 0: empty
struct terminal {
    int columns, rows, column, row, first;                     // first: where row 0 lies in cell[]. So a new line at the bottom moves nothing
    int colour;                                                // that the text has chosen; -1: none
    bool full;                                                 // the last column is written, and the next character begins a new line
    uint32_t code;                                             // of a character that has not come completely,
    int more;                                                  // and so many bytes of it are missing
    int escape, number[6], numbers;
    bool changed[MOST_ROWS];
    struct cell cell[MOST_ROWS][MOST_COLUMNS];
};
void terminal_start(struct terminal *t, int columns, int rows);
void terminal_put(struct terminal *t, int ink, const char *s, size_t n);        // ink: for what has chosen no colour
struct cell *terminal_row(struct terminal *t, int row);
#ifdef __cplusplus
}
#endif
