// The pointer on the screen. Mice push it, tablets and touch screens put it somewhere.
#include "core.h"

static int inside(int64_t v, int size) { return v < 0 || size < 1 ? 0 : v >= size ? size - 1 : (int)v; }

static void go(struct pointer *m, int64_t x, int64_t y, int buttons, int wheel)
{
    int to_x = inside(x, m->w), to_y = inside(y, m->h);
    if (wheel > 20) wheel = 20;                                // more in one report is no hand, but a broken mouse
    if (wheel < -20) wheel = -20;
    if (to_x != m->x || to_y != m->y || buttons != m->buttons || wheel) m->moves++;
    m->x = to_x;
    m->y = to_y;
    m->buttons = buttons;
    m->wheel = (int)((unsigned)m->wheel + (unsigned)wheel);
}

void pointer_moved(struct pointer *m, int dx, int dy, int buttons, int wheel)
{
    go(m, (int64_t)m->x + dx, (int64_t)m->y + dy, buttons, wheel);
}

static int64_t place(int v, int max, int size)                 // to the nearest pixel
{
    return max > 0 ? ((int64_t)v * (size - 1) + max / 2) / max : 0;
}

void pointer_placed(struct pointer *m, int x, int max_x, int y, int max_y, int buttons, int wheel)
{
    go(m, place(x, max_x, m->w), place(y, max_y, m->h), buttons, wheel);
}
