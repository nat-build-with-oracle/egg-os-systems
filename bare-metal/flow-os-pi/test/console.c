// console.c: lines that scroll, and one that somebody types
#include "../src/core/core.h"
#include <stdio.h>
#include <string.h>

static int failed;

static void expect(const char *what, const char *got, const char *wanted)
{
    if (!strcmp(got, wanted)) printf("ok %s\n", what);
    else printf("FAILED %s: got \"%s\", wanted \"%s\"\n", what, got, wanted), failed = 1;
}

static struct console c;

static void put(int kind, const char *s) { console_put(&c, kind, s, strlen(s)); }

static const char *page(int rows)                              // "0first|1second"
{
    static struct page p;
    static char all[PAGE_ROWS * (CONSOLE_COLUMNS + 3)];
    int n = 0;
    *all = 0;
    memset(&p, 0xa5, sizeof p);
    console_page(&c, &p, rows);
    for (int i = 0; i < p.rows; i++) n += sprintf(all + n, "%s%d%s", i ? "|" : "", p.kind[i], p.line[i]);
    return all;
}

static void lines(void)
{
    console_start(&c, 20);
    expect("nothing yet", page(5), "");
    put(0, "one\n");
    expect("a line", page(5), "0one");
    put(1, "two");
    expect("one that is not finished", page(5), "0one|1two");
    put(1, " and a half\nthree\n");
    expect("it goes on", page(5), "0one|1two and a half|1three");
    expect("only the last ones", page(2), "1two and a half|1three");
    expect("no rows", page(0), "");
    put(0, "\n");
    expect("an empty line counts", page(2), "1three|0");
    put(1, "12345678901234567890123\n");
    expect("a long line goes on in the next row", page(2), "112345678901234567890|1123");
    put(1, "12345678901234567890\nx\n");
    expect("one that fits exactly makes no empty row", page(2), "112345678901234567890|1x");
    put(1, "a\tb\t\x01\xe0\xb8\x81!\n");
    expect("tabs, and what the screen has no letters for", page(1), "1a       b          !");
    console_start(&c, 1000);
    for (int i = 0; i < 100; i++) put(1, "0123456789");
    put(1, "\n");
    char wide[CONSOLE_COLUMNS + 2] = "1";
    for (int i = 0; i < CONSOLE_COLUMNS; i++) wide[i + 1] = (char)('0' + i % 10), wide[i + 2] = 0;
    struct page p;
    console_page(&c, &p, 2);
    expect("no line is longer than its room", p.line[0], wide + 1);
}

static void many(void)
{
    char line[30], wanted[400];
    console_start(&c, 40);
    for (int i = 0; i < 1000; i++) sprintf(line, "line %d\n", i), put(i % 2, line);
    expect("after a thousand lines", page(3), "1line 997|0line 998|1line 999");
    struct page p;
    console_page(&c, &p, 1000);
    sprintf(wanted, "%d: %s to %s", p.rows, p.line[0], p.line[p.rows - 1]);
    expect("a page has at most 64", wanted, "64: line 936 to line 999");
    c.count = 4294967295u;                                     // it counts all lines since the start
    c.column = 0, c.line[(c.count - 1) % CONSOLE_LINES][0] = 0;
    put(0, "a\nb\nc\n");
    expect("after four thousand million lines", page(3), "0a|0b|0c");
}

static struct editor e;

static const char *type(const char *keys)                      // what comes out of it: "+" changed, "!" done, "^" stopped
{
    static char all[600];
    int n = 0;
    *all = 0;
    for (; *keys; keys++) {
        enum edit r = editor_key(&e, *keys);
        if (r == EDIT_CHANGED) n += sprintf(all + n, "+");
        if (r == EDIT_DONE) n += sprintf(all + n, "[%s]!", e.line);
        if (r == EDIT_STOP) n += sprintf(all + n, "^");
    }
    sprintf(all + n, " %s", e.n ? e.line : "");
    return all;
}

static void editor(void)
{
    memset(&e, 0, sizeof e);
    expect("a line", type("help\r"), "++++[help]! ");
    expect("both ends of a line that a terminal may send", type("ls\r\n"), "++[ls]![]! ");
    expect("the key for back, both codes", type("abc\x7f\b"), "+++++ a");
    expect("nothing is left to delete", type("\b\b\b"), "+ ");
    expect("Ctrl-C", type("abc\x03"), "+++^ ");
    expect("Ctrl-U", type("abc\x15x"), "+++++ x");
    type("\r");
    expect("the line before", type("state\r\x1b[A"), "+++++[state]!+ state");
    expect("and it can be changed", type("s\r"), "+[states]! ");
    expect("an empty line does not become the line before", type("\r\x1b[A\r"), "[]!+[states]! ");
    expect("other keys of a terminal do nothing", type("a\x1b[C\x1b[D\x1b[3~\x1bOP\x1b[15~\x1b[[Bb\r"), "++[ab]! ");
    expect("ESC and a letter, and then it goes on", type("\x1bxy\r"), "+[y]! ");
    expect("letters that are not ASCII, and other control keys", type("a\xe0\xb8\x81\x01\x02\tb\r"), "++[ab]! ");
    char many[400];
    memset(many, 'x', 300), many[300] = 0;
    type(many);
    expect("a line has an end", e.n == 199 && strlen(e.line) == 199 ? "199" : "?", "199");
    type("\r");
    expect("and comes back whole", (type("\x1b[A"), e.n == 199 ? "199" : "?"), "199");
}

static void pointer(void)
{
    struct pointer p = { .w = 1280, .h = 720, .x = 640, .y = 360 };
    char got[100];
#define AT(what, wanted) (sprintf(got, "%d,%d %d %d (%u)", p.x, p.y, p.buttons, p.wheel, p.moves), expect(what, got, wanted))
    pointer_moved(&p, 5, -5, 1, 0);
    AT("a mouse moves", "645,355 1 0 (1)");
    pointer_moved(&p, 0, 0, 1, 0);
    AT("nothing happens", "645,355 1 0 (1)");
    pointer_moved(&p, 5000, 5000, 0, 1);
    AT("not beyond the edge", "1279,719 0 1 (2)");
    pointer_moved(&p, INT32_MIN, INT32_MIN, 0, -3);
    AT("nor the other one", "0,0 0 -2 (3)");
    pointer_placed(&p, 32767, 32767, 0, 32767, 4, 0);
    AT("a tablet, in a corner", "1279,0 4 -2 (4)");
    pointer_placed(&p, 16384, 32767, 16384, 32767, 4, 0);
    AT("and in the middle", "640,360 4 -2 (5)");
    pointer_placed(&p, INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX, 0, 1000);
    AT("the largest numbers, a broken wheel", "1279,719 0 18 (6)");
    pointer_placed(&p, 5, 0, 5, 0, 0, 0);
    AT("a tablet without a size", "0,0 0 18 (7)");
    p.wheel = INT32_MAX;
    pointer_moved(&p, 0, 0, 0, 1);
    expect("the wheel turns for years", p.wheel == INT32_MIN ? "around" : "?", "around");
}

int main(void)
{
    lines();
    many();
    editor();
    pointer();
    return failed;
}
