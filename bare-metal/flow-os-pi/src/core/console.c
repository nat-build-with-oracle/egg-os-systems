// Lines of text that scroll, and one that somebody types.
#include "core.h"
#include <string.h>

void console_start(struct console *c, int columns)
{
    c->columns = columns < 20 ? 20 : columns > CONSOLE_COLUMNS ? CONSOLE_COLUMNS : columns;
    c->count = 1;
    c->column = 0;
    c->line[0][0] = 0;
}

static void next(struct console *c)
{
    char *line = c->line[c->count++ % CONSOLE_LINES];
    if (!c->count) c->count = CONSOLE_LINES;                   // after four thousand million lines: there still are enough
    line[0] = 0;
    c->column = 0;
}

void console_put(struct console *c, int kind, const char *s, size_t n)
{
    for (; n; s++, n--) {
        if (*s == '\n') {
            next(c);
            continue;
        }
        if ((unsigned char)*s < ' ' && *s != '\t') continue;
        do {
            if (c->column == c->columns) next(c);
            unsigned at = (c->count - 1) % CONSOLE_LINES;
            c->line[at][c->column++] = *s == '\t' || (unsigned char)*s > '~' ? ' ' : *s;
            c->line[at][c->column] = 0;
            c->kind[at] = (uint8_t)kind;
        } while (*s == '\t' && c->column % 8);
    }
}

void console_page(const struct console *c, struct page *p, int rows)
{
    if (rows > PAGE_ROWS) rows = PAGE_ROWS;
    unsigned have = c->count < CONSOLE_LINES ? c->count : CONSOLE_LINES;
    if (!c->line[(c->count - 1) % CONSOLE_LINES][0]) have--;   // nothing in the last one yet
    unsigned last = c->line[(c->count - 1) % CONSOLE_LINES][0] ? c->count : c->count - 1;
    p->rows = have < (unsigned)rows ? (int)have : rows;
    for (int i = 0; i < p->rows; i++) {
        unsigned at = (last - (unsigned)p->rows + (unsigned)i) % CONSOLE_LINES;
        memcpy(p->line[i], c->line[at], sizeof p->line[i]);
        p->kind[i] = c->kind[at];
    }
}

// Keys come as a terminal sends them. Special ones are a sequence: ESC [ A is "up"; F1 on Linux is ESC [ [ A.
enum edit editor_key(struct editor *e, char c)
{
    if (e->escape) {
        int was = e->escape;
        e->escape = was == 1 ? (c == '[' || c == 'O') * 2 : was == 2 && c == '[' ? 3 : (was == 2 && (c < '@' || c > '~')) * 2;
        if (was != 2 || c != 'A' || !*e->old) return EDIT_NOTHING;
        memcpy(e->line, e->old, sizeof e->line);
        e->n = (int)strlen(e->line);
        return EDIT_CHANGED;
    }
    if (c == 27) {
        e->escape = 1;
        return EDIT_NOTHING;
    }
    if (!e->n) e->line[0] = 0;                                 // the last one was finished
    if (c == '\r' || c == '\n') {
        if (e->n) memcpy(e->old, e->line, sizeof e->old);
        e->n = 0;                                              // "line" stays as it is until the next key
        return EDIT_DONE;
    }
    if (c == 3) return e->n = 0, e->line[0] = 0, EDIT_STOP;
    if (c == 21) return e->n = 0, e->line[0] = 0, EDIT_CHANGED;                        // Ctrl-U
    if (c == 8 || c == 127) {
        if (!e->n) return EDIT_NOTHING;
        e->line[--e->n] = 0;
        return EDIT_CHANGED;
    }
    if (c < ' ' || c > '~' || e->n == sizeof e->line - 1) return EDIT_NOTHING;
    e->line[e->n++] = c;
    e->line[e->n] = 0;
    return EDIT_CHANGED;
}
