#include "terminal.h"
#include <string.h>

struct cell *terminal_row(struct terminal *t, int row) { return t->cell[(t->first + row) % t->rows]; }

void terminal_start(struct terminal *t, int columns, int rows)
{
    memset(t, 0, sizeof *t);
    t->columns = columns < 1 ? 1 : columns > MOST_COLUMNS ? MOST_COLUMNS : columns;
    t->rows = rows < 1 ? 1 : rows > MOST_ROWS ? MOST_ROWS : rows;
    t->colour = -1;
    memset(t->changed, 1, sizeof t->changed);
}

static void clear(struct terminal *t, int row, int from, int to)
{
    if (from < to) memset(terminal_row(t, row) + from, 0, (size_t)(to - from) * sizeof(struct cell));
    t->changed[row] = true;
}

static void new_line(struct terminal *t)
{
    t->full = false;
    if (t->row < t->rows - 1) { t->row++; return; }
    t->first = (t->first + 1) % t->rows;
    memset(t->changed, 1, sizeof t->changed);
    clear(t, t->rows - 1, 0, t->columns);
}

static void show(struct terminal *t, int ink, uint32_t code)
{
    if (t->full) new_line(t), t->column = 0;
    terminal_row(t, t->row)[t->column] = (struct cell){ .code = code & 0xffffff, .ink = (uint8_t)(t->colour >= 0 ? t->colour : ink) };
    t->changed[t->row] = true;
    if (t->column < t->columns - 1) t->column++;
    else t->full = true;
}

static int within(int v, int most) { return v < 0 ? 0 : v > most ? most : v; }

static void command(struct terminal *t, char c)                // ESC [ numbers c
{
    const int n = t->number[0], one = n ? n : 1;
    t->full = false;
    switch (c) {
    case 'A': t->row = within(t->row - one, t->rows - 1); break;
    case 'B': t->row = within(t->row + one, t->rows - 1); break;
    case 'C': t->column = within(t->column + one, t->columns - 1); break;
    case 'D': t->column = within(t->column - one, t->columns - 1); break;
    case 'G': t->column = within(one - 1, t->columns - 1); break;
    case 'H': case 'f': t->row = within(one - 1, t->rows - 1), t->column = within((t->number[1] ? t->number[1] : 1) - 1, t->columns - 1); break;
    case 'J':
        if (n != 1) clear(t, t->row, n ? 0 : t->column, t->columns);
        for (int i = n ? 0 : t->row + 1; i < (n == 1 ? t->row : t->rows); i++) clear(t, i, 0, t->columns);
        if (n == 1) clear(t, t->row, 0, t->column + 1);
        break;
    case 'K': clear(t, t->row, n ? 0 : t->column, n == 1 ? t->column + 1 : t->columns); break;
    case 'm':
        for (int i = 0; i <= t->numbers && i < 6; i++) {
            const int v = t->number[i];
            if (!v || v == 39) t->colour = -1;
            else if (v >= 30 && v < 38) t->colour = v - 30;
            else if (v >= 90 && v < 98) t->colour = v - 90 + 8;
            else if (v == 38 || v == 48) break;                // one of 256 or 16 million colours: the rest of the numbers belongs to it
        }
    }
}

static void byte(struct terminal *t, int ink, uint8_t c)
{
    if (t->escape == 1) {
        t->escape = c == '[' ? 2 : c == ']' ? 3 : 0;           // 3: a title for the window, up to BEL or ESC
        memset(t->number, 0, sizeof t->number), t->numbers = 0;
        return;
    }
    if (t->escape == 2 && c >= ' ') {
        int *const v = &t->number[t->numbers < 6 ? t->numbers : 5];
        if (c >= '0' && c <= '9') *v = *v < 1000 ? *v * 10 + c - '0' : *v;
        else if (c == ';') t->numbers++;
        else if (c >= '@') t->escape = 0, command(t, (char)c);
        return;
    }
    if (t->escape == 3 && c != 7 && c != 27) return;
    t->escape = 0;
    if (t->more && (c & 0xc0) == 0x80) {
        t->code = t->code << 6 | (c & 0x3f);
        if (!--t->more) show(t, ink, t->code);
        return;
    }
    if (t->more) t->more = 0, show(t, ink, 0xfffd);            // something else, in the middle of a character
    if (c >= 0x80) {
        t->more = c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 0;
        if (!t->more) show(t, ink, 0xfffd);
        t->code = c & (0x3fu >> t->more);
        return;
    }
    if (c >= ' ' && c < 127) { show(t, ink, c); return; }
    switch (c) {
    case '\n': new_line(t), t->column = 0; break;
    case '\r': t->column = 0, t->full = false; break;
    case '\b': if (t->column && !t->full) t->column--; t->full = false; break;
    case '\t': do show(t, ink, ' '); while (t->column % 8 && !t->full); break;
    case 27: t->escape = 1;
    }
}

void terminal_put(struct terminal *t, int ink, const char *s, size_t n) { while (n--) byte(t, ink, (uint8_t)*s++); }
