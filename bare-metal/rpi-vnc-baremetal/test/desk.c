// The desktop on monitors of any size: nothing is drawn outside of the canvas (the sanitizers watch that), what moves leaves nothing
// behind, and the words are there. How it looks can only be judged by eye: just prove takes pictures.
#include "../src/core/desk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef RASPBERRY_PI_OS                                         // one program for the cable and the Wi-Fi, and with its own words for them
#define NET .wireless = step & 1, .online = step, .network = { longest[0], longest[1], trouble == STUCK ? "" : "vnc.txt" }
#elif defined WIFI                                             // for a Pi without a network port
#define NET .wifi = step ? WIFI_JOINED : trouble == STUCK ? WIFI_NO_FILES : WIFI_REFUSED, .network = "MMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMM"
#else
#define NET .port = step || trouble != STUCK, .cable = step
#endif

#ifdef RASPBERRY_PI_OS
#define AT(a, b, c, d) #a "." #b "." #c "." #d
#else
#define AT(a, b, c, d) { a, b, c, d }
#endif

static int failed;

static void check(const char *what, bool good, int w, int h)
{
    if (!good) printf("FAILED %s, on %dx%d\n", what, w, h);
    failed |= !good;
}

static struct canvas make(int w, int h) { return (struct canvas){ calloc((size_t)w * h, 4), w, h }; }

static bool inside(const struct canvas *c, struct rect r)
{
    return !r.w || (r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= c->w && r.y + r.h <= c->h);
}

static long different(const struct canvas *a, const struct canvas *b, const struct rect *r, int count)  // outside of these
{
    long n = 0;
    for (int y = 0; y < a->h; y++)
        for (int x = 0; x < a->w; x++) {
            bool in = false;
            for (int i = 0; i < count; i++) in |= x >= r[i].x && x < r[i].x + r[i].w && y >= r[i].y && y < r[i].y + r[i].h;
            if (!in) n += a->px[(size_t)y * a->w + x] != b->px[(size_t)y * a->w + x];
        }
    return n;
}

int main(void)
{
    static const int sizes[][2] = { { 640, 400 }, { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1920, 1080 }, { 1080, 1920 },
                                    { 3840, 2160 }, { 100, 60 }, { 1, 1 }, { 37, 900 }, { 2000, 50 } };
    static char longest[2][200];
    memset(longest[0], 'M', 159);
    for (int i = 0; i < 199; i++) longest[1][i] = i % 9 == 8 ? ' ' : 'W';
    static const struct found servers[] = { { "Demo", AT(192, 0, 2, 20), 5900 }, { "MMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMM", AT(198, 51, 100, 254), 65535 } };
    int seen = 0;
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        const int w = sizes[i][0], h = sizes[i][1];
        struct canvas still = make(w, h), behind = make(w, h), c = make(w, h), before = make(w, h);
        const size_t n = (size_t)w * h * 4;
        for (unsigned ms = 0; ms < 7000; ms += 700) desk_start(&c, ms, !ms);
        for (int step = 0; step <= 4; step++) {
            for (int trouble = NO_TROUBLE; trouble <= STUCK; trouble++) {
                struct desk d = { NULL, { "Waiting for the remote screen", { longest[0], "", longest[1], "vnc.txt", "\xff\xc3" }, 5, step, trouble },
                                  step ? "198.51.100.254" : "", 4294967295, NET, .servers = servers, .count = step == 3 ? 2 : 0, .current = -1 };
                struct shell s;
                shell_start(&s, w, h);
                if (trouble == AGAIN) for (int n = 0; n < WINDOWS; n++) shell_open(&s, n);
                desk_draw(&still, &behind, &d, &s);
                memcpy(c.px, still.px, n);
                struct rect r[DESK_MOVES];
                desk_move(&c, &still, &d, &s, 1550, r);
                for (int i = 0; i < DESK_MOVES; i++) check("what moves is on the canvas", inside(&c, r[i]), w, h);
                check("nothing else changes", !different(&c, &still, r, DESK_MOVES), w, h);
                check("something moves unless it is stuck, or all is done", w < 640 || h < 400 || (trouble == STUCK || step == 4) == !different(&c, &still, NULL, 0), w, h);
                memcpy(before.px, c.px, n);
                for (unsigned ms = 0; ms < 5000; ms += 370) desk_move(&c, &still, &d, &s, ms, r);
                desk_move(&c, &still, &d, &s, 1550, r);
                check("the same moment looks the same", !different(&c, &before, NULL, 0), w, h);

                s.pointer = true;
                for (int i = 0; i < 30; i++) {                 // the pointer goes over all that moves
                    s.x = i * w / 30, s.y = h - 1 - i * h / 60;
                    desk_move(&c, &still, &d, &s, i * 50, r);
                    check("the pointer is on the canvas", inside(&c, r[3]) && (r[3].w || w < 640), w, h);
                }
                s.pointer = false;
                desk_move(&c, &still, &d, &s, 1550, r);
                check("the pointer leaves no trail", !different(&c, &before, NULL, 0), w, h);
                seen++;
            }
        }
        struct load l = { .cpu = 100, .celsius = 4294967295, .used = 4294967295, .memory = 0, .rate = 4294967295 };
        const struct rect r = desk_panel_place(&c);
        check("the panel is on the canvas", w < 100 || h < 100 || inside(&c, r), w, h);
        memcpy(before.px, c.px, n);
        desk_panel(&c, &l);
        check("the panel stays in its place", !different(&c, &before, &r, 1), w, h);
#ifdef RASPBERRY_PI_OS
        for (l.gpu = -1; l.gpu < 200; l.gpu += 67) desk_panel(&c, &l);
        check("also with the line of the 3D engine", !different(&c, &before, &r, 1), w, h);
#endif
        free(still.px), free(behind.px), free(c.px), free(before.px);
    }
    if (!failed) printf("ok %d desktops, on monitors from 1x1 to 3840x2160\n", seen);
    return failed;
}
