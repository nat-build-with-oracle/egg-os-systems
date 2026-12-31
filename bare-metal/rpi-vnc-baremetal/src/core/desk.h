// What shell.c and desk.c know of each other: the first one says where everything is, the second one draws it there.
#pragma once
#include "desktop.h"

struct size { int up, down; };                                 // the drawing is made for 1280 x 720; everything grows with the monitor
#define S(n) ((n) * s.up / s.down)

enum { DOCK_ICONS = 4, MENU_ITEMS = 3, BAR = 30, TITLE = 38, LINE = 25, ROW = 34, TEXT = 17 };

struct layout {                                                // of a window
    struct rect r;                                             // h 0: it is not to be seen, or there is no room for it
    int x, room;                                               // the column for what is in it
    int title, words, end;                                     // y of the letters: its title, the first line, and the last one that fits
    int buttons;                                               // where they start, and the servers below them:
    int label, rows, count;                                    // their title, where they start, how many fit
    struct rect way;                                           // where something moves while we wait
};
struct page { const char *title, *lines[WAITING_LINES + 1]; int count; char text[4][100]; };       // the words in a window

// ---- shell.c

struct size size_of(int w, int h);
struct rect dock_place(const struct shell *s);
struct rect menu_place(const struct shell *s);
struct rect tile_place(const struct shell *s, int i);
struct layout window_layout(const struct shell *s, const struct desk *d, int n);
struct rect spot_place(const struct shell *s, const struct desk *d, struct spot at);               // w 0: it is not there
bool spot_works(const struct desk *d, struct spot at);         // false: a button that can do nothing now
bool spot_same(struct spot a, struct spot b);
bool shell_sees(const struct shell *s, int n);                 // the window is open, and not in the dock
int shell_front(const struct shell *s);                        // the first of all windows, or -1

// ---- desk.c

void desk_page(struct page *p, const struct desk *d, const struct shell *s, int window);
int desk_words(struct canvas *c, int x, int y, int room, int size, int high, int end, uint32_t color, const char *t);  // c NULL: only counts
