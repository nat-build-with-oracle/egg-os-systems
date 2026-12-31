// mouse.c: what the hand does, and the messages for the server, "x,y:buttons". Buttons as VNC counts them: 1 left, 2 middle,
// 4 right, 8 and 16 the wheel, 32 and 64 the wheel sideways. The order of the messages is the one of src/input.c in rpi-vnc-boot.
#include "../src/core/core.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
static struct { int x, y, buttons; } sent[100];
static int count;
static bool there;                                             // the pointer, as the last message was sent

static void note(void *ctx, int x, int y, int buttons)
{
    if (ctx) there = ((struct mouse *)ctx)->there;
    if (count == 100) printf("FAILED more than 100 messages\n"), exit(1);
    sent[count].x = x, sent[count].y = y, sent[count++].buttons = buttons;
}

static void expect(const char *what, const char *wanted)       // all messages since the last time
{
    static char got[2000];
    int n = 0;
    *got = 0;
    for (int i = 0; i < count; i++)
        n += snprintf(got + n, sizeof got - n, "%s%d,%d:%d", i ? " " : "", sent[i].x, sent[i].y, sent[i].buttons);
    if (!strcmp(got, wanted)) printf("ok %s\n", what);
    else printf("FAILED %s: got \"%s\", wanted \"%s\"\n", what, got, wanted), failed = 1;
    count = 0;
}

static void expect_number(const char *what, long long got, long long wanted)
{
    if (got == wanted) printf("ok %s\n", what);
    else printf("FAILED %s: got %lld, wanted %lld\n", what, got, wanted), failed = 1;
}

static struct mouse in_the_middle(int w, int h)
{
    struct mouse m = { .send = note };
    mouse_monitor(&m, w, h);
    return m;
}

static void moves(void)
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_flush(&m);
    expect("a new monitor says nothing", "");
    mouse_moved(&m, 1, 0, 0, 0, 0);
    mouse_moved(&m, 1, 0, 0, 0, 0);
    mouse_moved(&m, 1, -7, 0, 0, 0);
    expect("moves wait", "");
    mouse_flush(&m);
    mouse_flush(&m);
    expect("they are sent as one, from the middle of the monitor", "963,533:0");
    mouse_moved(&m, 0, 0, 0, 0, 0);
    mouse_flush(&m);
    expect("no move, no message", "");
    mouse_moved(&m, 5, 5, 0, 0, 0);
    mouse_monitor(&m, 800, 600);
    mouse_flush(&m);
    expect("a move on the old monitor is forgotten", "");
    mouse_moved(&m, 0, 1, 0, 0, 0);
    mouse_flush(&m);
    expect("the new monitor has a middle of its own", "400,301:0");
}

static void buttons(void)
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_moved(&m, 10, 0, 1, 0, 0);
    expect("first go there, then press", "970,540:0 970,540:1");
    mouse_moved(&m, 1, 1, 1, 0, 0);
    expect("dragging waits like any move", "");
    mouse_moved(&m, 1, 1, 0, 0, 0);
    expect("first drag it there, then let go", "972,542:1 972,542:0");
    mouse_moved(&m, 0, 0, 4, 0, 0);
    expect("press without a move", "972,542:4");
    mouse_moved(&m, 0, 0, 4, 0, 0);
    expect("a button that stays down says nothing", "");
    mouse_moved(&m, 0, 0, 3, 0, 0);
    expect("two go down while one goes up", "972,542:3");
    mouse_monitor(&m, 640, 480);
    mouse_moved(&m, 0, 0, 0, 0, 0);
    expect("a button that was down when the monitor changed goes up", "320,240:0");
}

static void two_devices(void)                                  // down is down, on whichever of them
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_moved(&m, 0, 0, 1, 0, 0);
    m.device = 1;
    mouse_moved(&m, 1, 0, 0, 0, 0);
    mouse_flush(&m);
    expect("a second mouse moves, and the first one still holds its button", "960,540:1 961,540:1");
    mouse_moved(&m, 0, 0, 4, 1, 0);
    expect("both hold one, and the wheel turns", "961,540:5 961,540:13 961,540:5");
    mouse_moved(&m, 0, 0, 5, 0, 0);
    mouse_moved(&m, 0, 0, 0, 0, 0);
    expect("the second one lets go of all, also of the button that both held", "961,540:1");
    mouse_moved(&m, 0, 0, 2, 0, 0);
    mouse_unplugged(&m, 1);
    expect("it is unplugged with a button down: only that one goes up", "961,540:3 961,540:1");
    mouse_unplugged(&m, 1);
    mouse_unplugged(&m, 7);
    mouse_unplugged(&m, -1);
    mouse_unplugged(&m, POINTERS);
    expect("one that held nothing, and ones that do not exist", "");
    m.device = 0;
    mouse_moved(&m, 0, 0, 1, 0, 0);
    mouse_moved(&m, 0, 0, 0, 0, 0);
    expect("the first one lets go", "961,540:0");
}

static void wheel(void)
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_moved(&m, 0, 0, 0, 1, 0);
    expect("away from the hand", "960,540:8 960,540:0");
    mouse_moved(&m, 0, 0, 0, -2, 0);
    expect("two steps back", "960,540:16 960,540:0 960,540:16 960,540:0");
    mouse_moved(&m, 0, 0, 0, 0, 1);
    expect("to the right", "960,540:64 960,540:0");
    mouse_moved(&m, 0, 0, 0, 0, -1);
    expect("to the left", "960,540:32 960,540:0");
    mouse_moved(&m, 4, 0, 1, 1, 0);
    expect("everything at once: go, press, turn", "964,540:0 964,540:1 964,540:9 964,540:1");
    mouse_moved(&m, 0, 1, 1, 0, 0);
    mouse_moved(&m, 0, 0, 1, -1, 1);
    expect("a move that waits goes before the wheel", "964,541:1 964,541:17 964,541:1 964,541:65 964,541:1");
}

static void too_much_wheel(void)
{
    static const struct { int wheel, sideways, steps, last; } turns[] = {
        { 20, 0, 20, 8 }, { 21, 0, 20, 8 }, { INT_MAX, INT_MAX, 20, 8 }, { INT_MIN, INT_MIN, 20, 16 }, { 0, INT_MIN, 20, 32 },
        { 15, -15, 20, 32 }, { -19, 1, 20, 64 }, { 3, 4, 7, 64 },
    };
    for (size_t i = 0; i < sizeof turns / sizeof *turns; i++) {
        char what[100];
        struct mouse m = in_the_middle(1920, 1080);
        mouse_moved(&m, 0, 0, 0, turns[i].wheel, turns[i].sideways);
        snprintf(what, sizeof what, "%d steps, %d sideways: how many are sent", turns[i].wheel, turns[i].sideways);
        expect_number(what, count, 2 * turns[i].steps);
        snprintf(what, sizeof what, "%d steps, %d sideways: the last one", turns[i].wheel, turns[i].sideways);
        expect_number(what, count > 1 ? sent[count - 2].buttons : 0, turns[i].last);
        count = 0;
    }
}

static void edges(void)
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_moved(&m, 5000, -5000, 0, 0, 0);
    mouse_flush(&m);
    expect("the pointer stays on the monitor", "1919,0:0");
    mouse_moved(&m, 1, -1, 0, 0, 0);
    mouse_flush(&m);
    expect("pushing on at the edge says nothing", "");
    mouse_moved(&m, -1, 1, 0, 0, 0);
    mouse_flush(&m);
    expect("and it comes back at once", "1918,1:0");
    mouse_moved(&m, INT_MAX, INT_MAX, 0, 0, 0);
    mouse_flush(&m);
    mouse_moved(&m, INT_MIN, INT_MIN, 0, 0, 0);
    mouse_flush(&m);
    expect("no movement is too large", "1919,1079:0 0,0:0");

    struct mouse none = in_the_middle(0, 0);                   // the monitor is not there yet
    mouse_moved(&none, 5, 5, 0, 0, 0);
    mouse_placed(&none, 5, 10, 5, 10, 1, 0, 0);
    mouse_moved(&none, -5, -5, 0, 0, 0);
    mouse_flush(&none);
    expect("no monitor", "0,0:1 0,0:0");
}

static void places(void)
{
    struct mouse m = in_the_middle(1920, 1080);
    mouse_placed(&m, 0, 32767, 0, 32767, 0, 0, 0);
    mouse_flush(&m);
    mouse_placed(&m, 32767, 32767, 32767, 32767, 0, 0, 0);
    mouse_flush(&m);
    expect("the corners of a tablet are the corners of the monitor", "0,0:0 1919,1079:0");
    mouse_placed(&m, 32767, 32767, 32767, 32767, 0, 0, 0);
    mouse_flush(&m);
    expect("the same place again says nothing", "");
    mouse_placed(&m, 16384, 32767, 16384, 32767, 1, 0, 0);
    expect("a finger lands: go there, then press", "960,540:0 960,540:1");
    mouse_placed(&m, -5, 100, 105, 100, 1, 0, 0);
    mouse_flush(&m);
    expect("a place outside is at the edge", "0,1079:1");
    mouse_placed(&m, INT_MAX, 1, INT_MIN, 1, 0, 0, 0);
    expect("far outside, too", "1919,0:1 1919,0:0");
    mouse_placed(&m, 7, 0, 7, -3, 0, 0, 0);
    mouse_flush(&m);
    expect("a tablet without a size", "0,0:0");
}

// src/input.c of rpi-vnc-boot, as it is
static int place(int v, int low, int high, int size)           // to the nearest pixel
{
    return high > low ? (int)(((long)(v - low) * (size - 1) + (high - low) / 2) / (high - low)) : 0;
}

static void rounding(void)
{
    static const int sizes[] = { 1, 2, 480, 800, 1080, 1366, 1920, 2160, 3840 };
    static const int ranges[] = { 1, 2, 3, 100, 1023, 4095, 9600, 11263, 32767, 65535, 1000000, INT_MAX - 1, INT_MAX };
    long long tried = 0, other = 0, far = 0;
    for (size_t s = 0; s < sizeof sizes / sizeof *sizes; s++) for (size_t r = 0; r < sizeof ranges / sizeof *ranges; r++) {
        int size = sizes[s], max = ranges[r], step = max / 5000 + 1;
        for (int64_t v = 0; v <= max; v += step, tried++) {
            struct mouse m = in_the_middle(size, size);
            mouse_placed(&m, (int)v, max, max - (int)v, max, 0, 0, 0);
            other += m.x != place((int)v, 0, max, size) || m.y != place(max - (int)v, 0, max, size);
            far += 2 * llabs(m.x * (long long)max - v * (size - 1)) > max;       // more than half a pixel from the exact place
        }
    }
    if (!other && !far) printf("ok %lld places: the same as in rpi-vnc-boot, and the nearest pixels\n", tried);
    else printf("FAILED places: got %lld other than in rpi-vnc-boot, %lld too far, wanted none\n", other, far), failed = 1;
}

// Whatever comes: the pointer is on the monitor, no message moves and presses at the same time, and after a flush the server
// knows everything
static void anything(void)
{
    struct mouse m = in_the_middle(1024, 768);
    int x = -1, y = -1, down = 0, outside = 0, both = 0, unknown = 0;
    for (int i = 0; i < 200000; i++) {
        int by[2] = { rand() % 101 - 50, rand() % 101 - 50 }, held = rand() % 4 ? m.buttons : rand() % 8;
        int up = rand() % 8 ? 0 : rand() % 5 - 2, right = rand() % 8 ? 0 : rand() % 5 - 2;
        if (rand() % 3) mouse_moved(&m, by[0], by[1], held, up, right);
        else mouse_placed(&m, rand() % 1100 - 38, 1023, rand() % 800 - 16, 767, held, up, right);
        bool flush = rand() % 2;
        if (flush) mouse_flush(&m);
        for (int k = 0; k < count; k++) {
            outside += sent[k].x < 0 || sent[k].x >= 1024 || sent[k].y < 0 || sent[k].y >= 768;
            both += (sent[k].x != x || sent[k].y != y) && sent[k].buttons != down;
            x = sent[k].x, y = sent[k].y, down = sent[k].buttons;
        }
        count = 0;
        unknown += (flush && x >= 0 && (x != m.x || y != m.y)) || down != m.buttons;
    }
    expect_number("messages with a place outside of the monitor", outside, 0);
    expect_number("messages that move and press at the same time", both, 0);
    expect_number("times when the server did not know everything", unknown, 0);
}

static void is_there(void)                                     // whether somebody wants to see a pointer
{
    struct mouse m = in_the_middle(1920, 1080);
    expect_number("no pointer before a mouse has moved", m.there, false);
    mouse_moved(&m, 0, 0, 0, 0, 0);
    expect_number("... also not for a report of nothing", m.there, false);
    mouse_moved(&m, 1, 0, 0, 0, 0);
    expect_number("it moves: there it is", m.there, true);
    mouse_unplugged(&m, 0);
    expect_number("unplugged: gone", m.there, false);
    mouse_placed(&m, 5, 10, 5, 10, 1, 0, 0);
    expect_number("a finger", m.there, true);
    m.ctx = &m;
    mouse_placed(&m, 6, 10, 6, 10, 1, 0, 0);                   // a move that waits
    count = 0;
    mouse_unplugged(&m, 0);
    expect_number("unplugged with a button down: it goes up", count && !sent[count - 1].buttons, true);
    expect_number("... and by then the pointer is gone, so that is no click", there, false);
}

int main(void)
{
    moves();
    buttons();
    two_devices();
    wheel();
    too_much_wheel();
    edges();
    places();
    rounding();
    anything();
    is_there();
    return failed;
}
