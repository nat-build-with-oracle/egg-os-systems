// The pointer on the monitor. Mice push it, tablets and touch screens put it somewhere. VNC wants to hear a place and the buttons
// that are down, again each time one of them changes.
#include "core.h"

#define MOST_STEPS 20                                          // of the wheel in one report: more is no hand, but a broken mouse

void mouse_monitor(struct mouse *m, int w, int h)
{
    m->w = w;
    m->h = h;
    m->x = w / 2;
    m->y = h / 2;
    m->moved = m->there = false;
}

static void send(struct mouse *m, int buttons)
{
    m->moved = false;
    m->send(m->ctx, m->x, m->y, buttons);
}

void mouse_flush(struct mouse *m)
{
    if (m->moved) send(m, m->buttons);
}

static int inside(int64_t v, int size) { return v < 0 || size < 1 ? 0 : v >= size ? size - 1 : (int)v; }

// VNC knows a wheel as buttons that go down and up again. Returns how many steps are left for this report.
static int turn(struct mouse *m, int steps, int forward, int back, int left)
{
    for (; steps && left; steps += steps > 0 ? -1 : 1, left--) {
        send(m, m->buttons | (steps > 0 ? forward : back));
        send(m, m->buttons);
    }
    return left;
}

static void go(struct mouse *m, int64_t to_x, int64_t to_y, int buttons, int wheel, int sideways)
{
    m->held[m->device].buttons = buttons;
    for (int i = 0; i < POINTERS; i++) buttons |= m->held[i].buttons;          // down is down, on whichever device
    int x = inside(to_x, m->w), y = inside(to_y, m->h);
    if (x != m->x || y != m->y) {
        m->x = x;
        m->y = y;
        m->moved = true;
    }
    if (m->moved || buttons || wheel || sideways) m->there = true;
    if (buttons != m->buttons || wheel || sideways) mouse_flush(m);                // go there first, then press
    if (buttons != m->buttons) {
        m->buttons = buttons;
        send(m, buttons);
    }
    turn(m, sideways, 64, 32, turn(m, wheel, 8, 16, MOST_STEPS));
}

void mouse_moved(struct mouse *m, int dx, int dy, int buttons, int wheel, int sideways)
{
    go(m, (int64_t)m->x + dx, (int64_t)m->y + dy, buttons, wheel, sideways);
}

static int64_t place(int v, int max, int size)                 // to the nearest pixel
{
    return max > 0 ? ((int64_t)v * (size - 1) + max / 2) / max : 0;
}

void mouse_unplugged(struct mouse *m, int device)
{
    if (device < 0 || device >= POINTERS) return;
    m->device = device;
    m->held[device].touches = false;
    mouse_flush(m);
    m->there = false;                                          // before its buttons go up: nobody has let go of them, so that is no click
    mouse_moved(m, 0, 0, 0, 0, 0);
    m->there = false;                                          // of two mice the other one brings it back
}

void mouse_placed(struct mouse *m, int x, int max_x, int y, int max_y, int buttons, int wheel, int sideways)
{
    go(m, place(x, max_x, m->w), place(y, max_y, m->h), buttons, wheel, sideways);
}
