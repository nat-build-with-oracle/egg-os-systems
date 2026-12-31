// The arrow of the mouse and the menu, for the two programs that draw on the monitor: src/term.c (the terminal) and hat/orb.c (the orb, Flow, Debug). term reads the mouse and writes
// into /run/talk/pointer where it is: "X Y 1\n", 0 when it has not moved for 3 s. Each one draws the part of the arrow that lies on what belongs to it
#pragma once
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

enum { ARROW_W = 13, ARROW_H = 20 };
enum { MENU_AT = 310, MENU_STEP = 40, MENU_ITEMS = 3 };        // of 720 rows of the monitor: the first name, and from one to the next. Below the small orb, on the pages that have it
static const struct { char page; const char *name; } menu[MENU_ITEMS] = { { 'F', "Flow" }, { 'T', "Terminal" }, { 'D', "Debug" } };
struct spot { int x, y; bool on; };
struct part { int x, y, w, h; };                               // of the monitor

static bool in_part(const struct part *p, int x, int y) { return p && x >= p->x && x < p->x + p->w && y >= p->y && y < p->y + p->h; }
// "to" is the first pixel of "mine", "without" a part in it that somebody else draws. Black and white: the same on a monitor that has red and blue the other way round
static void arrow_over(uint32_t *to, size_t row, struct part mine, const struct part *without, struct spot s)
{
    static const char *const shape[ARROW_H] = {
        "#            ", "##           ", "#.#          ", "#..#         ", "#...#        ", "#....#       ", "#.....#      ", "#......#     ", "#.......#    ", "#........#   ",
        "#.........#  ", "#..........# ", "#......######", "#...#..#     ", "#..# #..#    ", "#.#  #..#    ", "##    #..#   ", "#     #..#   ", "       #..#  ", "       ####  " };
    for (int y = 0; s.on && y < ARROW_H; y++) for (int x = 0; x < ARROW_W; x++) {
        const int at_x = s.x + x, at_y = s.y + y;
        if (shape[y][x] != ' ' && in_part(&mine, at_x, at_y) && !in_part(without, at_x, at_y)) to[(size_t)(at_y - mine.y) * row + (size_t)(at_x - mine.x)] = shape[y][x] == '.' ? 0xffffffff : 0xff000000;
    }
}
