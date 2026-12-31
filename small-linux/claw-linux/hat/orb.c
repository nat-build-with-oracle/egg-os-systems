// The orb of Flow OS on the monitor of Linux: in a rectangle that belongs to it alone, beside the terminal, or as the page Flow, large and with large words over it (words.h).
//
//   orb SHOW X Y WIDTH HEIGHT [SMALLER]          SHOW: what hat --show writes, see show.h. SMALLER 0.2: a fifth smaller while it burns, so the flames have room
//   beside SHOW lie "view", a letter: F the page Flow, on all of the monitor; D the page Debug, rows of text and the orb at the side; T, or no such file: the rectangle.
//   And "words" for Flow, "debug" for Debug
//   ORB_TO=FILE:PITCH:HEIGHT:PICTURES            into a file in the place of /dev/fb0, for the tests
//
// flow.c, sound.c and how the orb moves (calm.h, bars.h, fire.h) are those of claw-pi as they are. It draws in its own memory and copies the picture when the monitor begins a new one.
// One core, the lowest priority but one, and never more than 30 pictures a second: the ears and the desk come first.
//
// Built with CHIP it is orb-chip: the graphics chip draws the orb (../openwrt-gpu/src/chip.h), as often as the monitor shows a picture, and over it lie the words and the arrow as a layer of
// their own. All else is the same. If the chip or the monitor does not take it, it ends with 3, and the orb on the cores has its place back.
#define _GNU_SOURCE
#include <stdbool.h>
#include "bars.h"
#include "calm.h"
#include "fire.h"
#include "flow.h"
#include "show.h"
#include "sound.h"
#include "words.h"
#include "../src/power.h"
#include <fcntl.h>
#include <grp.h>
#include <linux/fb.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#ifdef CHIP
#include "chip.h"
// What the plate and the arrow do to a picture, as colour and alpha: once over black and once over white, the difference says how much shines through
static void see_through(uint32_t *restrict to, size_t row, const uint32_t *restrict black, const uint32_t *restrict white, int w, int y0, int y1)
{
    for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) {
        const uint32_t b = black[(size_t)y * w + x] & 0xffffff, a = 255 - ((white[(size_t)y * w + x] >> 8 & 255) - (b >> 8 & 255));
        to[(size_t)y * row + x] = a << 24 | b;
    }
}
#endif

static volatile sig_atomic_t over;
static void ends(int s) { (void)s; over = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
#ifndef CHIP
static void rest(double s) { if (s > 0) nanosleep(&(struct timespec){ (time_t)s, (long)(fmod(s, 1) * 1e9) }, NULL); }

// The orb is drawn at half the size, as in claw-pi, and doubled: what lies between two pixels is their mean
static uint32_t mean(uint32_t a, uint32_t b) { return (a & b) + ((a ^ b) >> 1 & 0x7f7f7f); }
static void doubled(const uint32_t *restrict from, int w, int h, uint32_t *restrict to)
{
    for (int y = 0; y < h; y++) {
        const uint32_t *r = from + (size_t)y * w, *s = y + 1 < h ? r + w : r;
        uint32_t *up = to + (size_t)y * 4 * w, *down = up + 2 * w;
        for (int x = 0; x + 1 < w; x++) {
            const uint32_t p = r[x], q = r[x + 1], u = s[x], over = mean(p, q), under = mean(p, u);
            up[2 * x] = p, up[2 * x + 1] = over, down[2 * x] = under, down[2 * x + 1] = mean(over, mean(u, s[x + 1]));
        }
        up[2 * w - 2] = up[2 * w - 1] = r[w - 1], down[2 * w - 2] = down[2 * w - 1] = mean(r[w - 1], s[w - 1]);
    }
}
static struct flow *orb_of(int w, int h)
{
    void *room;
    struct flow *f = posix_memalign(&room, 64, flow_size(w, h)) ? NULL : flow_start(room, w, h);
    if (f) flow_quality(f, w > 400 ? 8 : 2);                   // as in claw-pi
    return f;
}
#endif

int main(int n, char **a)
{
    if (n < 6 || n > 7) { fprintf(stderr, "orb SHOW X Y WIDTH HEIGHT [SMALLER]\n"); return 2; }
    const int x = atoi(a[2]), y = atoi(a[3]), w = atoi(a[4]), h = atoi(a[5]); const float smaller = n > 6 ? (float)atof(a[6]) : 0;
    signal(SIGTERM, ends); signal(SIGINT, ends); setpriority(PRIO_PROCESS, 0, 15);

    char to[200] = "/dev/fb0"; int pitch = 0, high = 0, wide = 0, pictures = 0; bool paper = false;
    if (getenv("ORB_TO")) paper = sscanf(getenv("ORB_TO"), "%199[^:]:%d:%d:%d", to, &pitch, &high, &pictures) == 4, wide = pitch / 4;
    const int fb = open(to, O_RDWR | O_CLOEXEC);
    struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
    if (fb >= 0 && !paper && !ioctl(fb, FBIOGET_VSCREENINFO, &v) && !ioctl(fb, FBIOGET_FSCREENINFO, &f) && v.bits_per_pixel == 32) pitch = f.line_length, high = v.yres, wide = v.xres;
    if (fb < 0 || !pitch || x < 0 || y < 0 || w < 64 || h < 64 || x + w > pitch / 4 || y + h > high) { fprintf(stderr, "orb: no monitor, or it is too small\n"); return 1; }
    char *page = mmap(NULL, (size_t)pitch * high, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    for (int i = 0; !paper && i < 900 && access("/run/state/screen", F_OK); i++) usleep(100000);                      // on trial the recorder has the monitor first, as in term.c
#ifdef CHIP
    static struct chip chip; static char shader[32768]; const char *text = getenv("ORB_SHADER"); FILE *t_ = fopen(text ? text : "/usr/share/orb.frag", "r");
    if (paper || !t_ || !fread(shader, 1, sizeof shader - 1, t_) || !chip_open(&chip, shader, w, h, 768, 432, 480, 270)) { fprintf(stderr, "orb: the chip does not draw: %s\n", chip.why ? chip.why : "no shader"); return 3; }
    fclose(t_), fprintf(stderr, "orb: drawn by %s; large it is %dx%d, with flames %dx%d, because those take %.1f ms\n", chip_name(), chip.large.w, chip.large.h, chip.slow ? chip.fewer.w : chip.large.w, chip.slow ? chip.fewer.h : chip.large.h, chip.flames);
    double burns = 0, longest = 0, shown = now(); long licks = 0;
    bool news = true, had = false; struct spot at_top = { 0 }; int top_x = -1; bool top_full = false;
#endif
    if (!getuid() && !paper && (setgroups(0, NULL) || setgid(102) || setuid(102) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_PDEATHSIG, SIGTERM))) return 1;      // "screen", as term
    const bool turned = !paper && v.red.offset == 0;           // red and blue the other way round
    const int lw = wide / 2, lh = high / 2;                    // the large one; its memory only when the page is there for the first time
#ifdef CHIP
    struct words *words = NULL; uint32_t *half = NULL, *whole = NULL;
    if (page == MAP_FAILED)
#else
    struct flow *const small = orb_of(w, h), *large = NULL; struct words *words = NULL; uint32_t *ink = malloc((size_t)w * h * 4), *half = NULL, *whole = NULL;
    if (page == MAP_FAILED || !ink || !small)
#endif
        { fprintf(stderr, "orb: no memory\n"); return 1; }

    const struct show *show = NULL; const volatile char *is = NULL; char name[220]; snprintf(name, sizeof name, "%s.is", a[1]);
    char view[220], said[220], steps[220], where[220]; struct spot at_old = { 0 }; struct words *rows = NULL; uint32_t *paper_ = NULL; bool debug = false; const int rw = wide - w - 24;        // the rows end where the orb begins, at the right side
    const char *slash = strrchr(a[1], '/'); const int folder = slash ? (int)(slash - a[1]) + 1 : 0;
    snprintf(view, sizeof view, "%.*sview", folder, a[1]), snprintf(said, sizeof said, "%.*swords", folder, a[1]), snprintf(steps, sizeof steps, "%.*sdebug", folder, a[1]), snprintf(where, sizeof where, "%.*spointer", folder, a[1]); bool full = false;
    static struct sound sound; static struct sound_frame heard; static struct bars bars; static struct calm calm; static struct fire fire;
    static float window[SOUND_WINDOW]; static unsigned char raised[SOUND_BARS];
    sound_start(&sound, 48000);
    double last = now(), seconds = 0, spent = 0, begun = last; long drawn = 0, since = 0;
    for (; !over && (!pictures || drawn < pictures); drawn++) {
        const double start = now(); const float dt = paper ? 1 / 30.f : (float)fmin(start - last, .1);
        last = start;
        if (!(drawn % 30)) {                                   // they may come later, and anew
            struct stat_ { int fd; } s;
            if (!show && (s.fd = open(a[1], O_RDONLY | O_CLOEXEC)) >= 0) { if (lseek(s.fd, 0, SEEK_END) >= (off_t)sizeof *show) { void *m = mmap(NULL, sizeof *show, PROT_READ, MAP_SHARED, s.fd, 0); if (m != MAP_FAILED) show = m; } close(s.fd); }
            if (!is && (s.fd = open(name, O_RDONLY | O_CLOEXEC)) >= 0) { if (lseek(s.fd, 0, SEEK_END) >= 1) { void *m = mmap(NULL, 1, PROT_READ, MAP_SHARED, s.fd, 0); if (m != MAP_FAILED) is = m; } close(s.fd); }
        }
        if (!(drawn % 3)) {                                    // ten times a second: which page, and what stands there
            char which = 'T'; const int fd = open(view, O_RDONLY | O_CLOEXEC); if (fd >= 0) { if (read(fd, &which, 1)) {} close(fd); }
            if (which == 'F' && !words) {
#ifdef CHIP
                half = malloc((size_t)lw * lh * 16), whole = malloc((size_t)lw * lh * 16);              // the words over white, and over black
                if (!half || !whole || !(words = words_start(2 * lw, 2 * lh))) { fprintf(stderr, "orb: no memory for the large one\n"); return 1; }
#else
                half = malloc((size_t)lw * lh * 4), whole = malloc((size_t)lw * lh * 16);
                if (!half || !whole || !(large = orb_of(lw, lh)) || !(words = words_start(2 * lw, 2 * lh))) { fprintf(stderr, "orb: no memory for the large one\n"); return 1; }
#endif
            }
            if (which == 'D' && !rows && (!(rows = rows_start(wide, high, rw)) || !(paper_ = malloc((size_t)wide * high * 4)))) { fprintf(stderr, "orb: no memory for the page Debug\n"); return 1; }
            const bool begins = which == 'D' && !debug; debug = which == 'D';
            if (begins) for (int i = 0; i < high; i++) memset(page + (size_t)i * pitch, 0, (size_t)wide * 4);              // the other page is gone
            if (debug && (rows_look(rows, steps) || begins)) {
                memset(paper_, 0, (size_t)wide * high * 4), words_over(rows, paper_, wide);
                for (int i = 0; turned && i < wide * high; i++) paper_[i] = (paper_[i] & 0xff00) | (paper_[i] >> 16 & 255) | (paper_[i] & 255) << 16;
                for (int i = 0; i < high; i++) memcpy(page + (size_t)i * pitch, paper_ + (size_t)i * wide, (size_t)(i >= y && i < y + h ? rw : wide) * 4);      // not over the orb
                at_old = (struct spot){ 0 };
            }
            if (full != (which == 'F')) full = which == 'F', spent = 0, begun = start, since = drawn;
            const bool other = full && words_look(words, said);
#ifdef CHIP
            news |= other;
#else
            (void)other;
#endif
        }
        struct spot at_ = { 0 }; { char t[20] = ""; int on = 0; const int fd = open(where, O_RDONLY | O_CLOEXEC); if (fd >= 0) { if (read(fd, t, sizeof t - 1) > 0 && sscanf(t, "%d %d %d", &at_.x, &at_.y, &on) == 3) at_.on = on == 1; close(fd); } }        // the mouse
        const struct part small_ = { debug ? wide - w - 12 : x, y, w, h }, whole_ = { 0, 0, wide, high };
        if (debug && paper_ && (at_.on != at_old.on || at_.x != at_old.x || at_.y != at_old.y)) {                    // the rows stand still: what was under the arrow comes back from the paper
            for (int j = at_old.y; at_old.on && j < at_old.y + ARROW_H && j < high; j++) for (int i = at_old.x; i < at_old.x + ARROW_W && i < wide; i++) if (!in_part(&small_, i, j)) ((uint32_t *)(void *)(page + (size_t)j * pitch))[i] = paper_[(size_t)j * wide + i];
            arrow_over((uint32_t *)(void *)page, (size_t)pitch / 4, whole_, &small_, at_), at_old = at_;
        }
        const char state = is ? *is : 'L';
        const uint32_t at = show ? __atomic_load_n(&show->n, __ATOMIC_ACQUIRE) : 0;
        for (int i = 0; i < SOUND_WINDOW; i++) window[i] = show && state != 'M' ? show->sound[(at - SOUND_WINDOW + i) % SHOWN] / 32768.f : 0;
        sound_hear(&sound, window, dt, &heard);

        struct flow_look l = { .level = heard.level, .peak = heard.peak, .bass = heard.bass, .voice = heard.voice };
        memcpy(raised, heard.spectrum, sizeof raised);
        const float width = 48000.f / SOUND_WINDOW, sure = bars_raise(&bars, raised, dt, (int)(120 / width) + 1, (int)(3800 / width), heard.speaking, 3), works = fire_moves(&fire, state == 'T', dt);
        if (sure > l.voice) l.voice = sure;
        seconds += dt * (1 + works * (0.6 - 1)), l.time = (float)fmod(seconds, FLOW_AGAIN), l.power = works, l.smaller = (full ? 0.2f : smaller) * works;
        calm_moves(&calm, raised, (float *const[4]){ &l.level, &l.peak, &l.bass, &l.voice }, dt, 220, 800);
        l.shorter = 0.2f / 0.9f, l.spectrum = raised;          // the lines get 80 % as long as they could
#ifdef CHIP
        const int x_ = full ? 0 : small_.x, y_ = full ? 0 : y;
        const struct orb_look c = { .time = l.time, .level = l.level, .peak = l.peak, .bass = l.bass, .voice = l.voice, .power = l.power > .001f ? l.power : 0, .smaller = l.smaller, .reach = .2f * (1 - .9f * l.shorter), .spectrum = raised, .grey = state == 'M' };
        if (!chip_draw(&chip, full, &c)) { fprintf(stderr, "orb: the chip does not go on: %s\n", chip.why); chip_close(&chip); return 3; }
        const struct part mine = full ? whole_ : small_; bool arrow = false;                            // letters lie only over the large one; the arrow, where it is on what belongs to the orb
        for (int k = 0; k < 4 && at_.on; k++) arrow |= in_part(&mine, at_.x + (k & 1) * (ARROW_W - 1), at_.y + (k >> 1) * (ARROW_H - 1));
        const bool top = full || arrow;
        if (top && (!had || news || top_full != full || top_x != x_ || at_.on != at_top.on || at_.x != at_top.x || at_.y != at_top.y)) {
            uint32_t *to_ = chip_top(&chip);                   // two of them take turns, so all of it is written each time
            if (full) {
                memset(whole, 0, (size_t)lw * lh * 16), memset(half, 255, (size_t)lw * lh * 16);
                words_over(words, whole, 2 * lw), words_over(words, half, 2 * lw), arrow_over(whole, (size_t)(2 * lw), whole_, NULL, at_), arrow_over(half, (size_t)(2 * lw), whole_, NULL, at_);
                see_through(to_, chip.pitch / 4, whole, half, 2 * lw, 0, 2 * lh);
            } else {
                for (int i = 0; i < h; i++) memset(to_ + (size_t)(y + i) * chip.pitch / 4 + x_, 0, (size_t)w * 4);
                arrow_over(to_ + (size_t)y * chip.pitch / 4 + x_, chip.pitch / 4, small_, NULL, at_);
            }
            at_top = at_, top_full = full, top_x = x_, news = false;
        }
        had = top;
        spent += now() - start;
        if (!chip_show(&chip, full, x_, y_, top)) { fprintf(stderr, "orb: the chip does not go on: %s\n", chip.why); chip_close(&chip); return 3; }
        if (drawn - since == 299) fprintf(stderr, "orb: chip, %s, %.1f pictures a second, %.1f ms each for the processor%s\n", full ? "large" : "small", 300 / (now() - begun), spent / 300 * 1000, power());
        const double at_now = now(), took = at_now - shown; shown = at_now;
        if (c.power > 0 && full) { if (licks++) burns += took, longest = fmax(longest, took); }
        else { if (licks > 60) fprintf(stderr, "orb: chip, large, flames: %.1f pictures a second, the longest %.0f ms\n", (double)(licks - 1) / burns, longest * 1000); licks = 0, burns = longest = 0; }
        continue;
#else
        uint32_t *const orb = full ? half : ink; const int ow = full ? lw : w, oh = full ? lh : h;
        flow_one(full ? large : small, &l, orb, (size_t)ow * 4);
        if (state == 'M') for (int i = 0; i < ow * oh; i++) { const uint32_t p = orb[i], g = ((p >> 16 & 255) * 77 + (p >> 8 & 255) * 150 + (p & 255) * 29) >> 9; orb[i] = g * 0x10101; }        // grey, and darker
        if (full) doubled(half, lw, lh, whole), words_over(words, whole, 2 * lw);
        uint32_t *const out = full ? whole : ink; const int x_ = full ? 0 : debug ? wide - w - 12 : x, y_ = full ? 0 : y, w_ = full ? 2 * lw : w, h_ = full ? 2 * lh : h;
        if (turned) for (int i = 0; i < w_ * h_; i++) out[i] = (out[i] & 0xff00) | (out[i] >> 16 & 255) | (out[i] & 255) << 16;
        arrow_over(out, (size_t)w_, (struct part){ x_, y_, w_, h_ }, NULL, at_);
        spent += now() - start;
        if (!paper) ioctl(fb, FBIO_WAITFORVSYNC, &(uint32_t){ 0 });
        for (int i = 0; i < h_; i++) memcpy(page + (size_t)(y_ + i) * pitch + (size_t)x_ * 4, out + (size_t)i * w_, (size_t)w_ * 4);
        if (drawn - since == 299) fprintf(stderr, "orb: %s, %.1f pictures a second, %.1f ms each%s\n", full ? "large" : "small", 300 / (now() - begun), spent / 300 * 1000, power());
        if (!paper) rest(start + 1 / 30. - now() - .004);      // the rest of the time goes by while it waits for the monitor
#endif
    }
#ifdef CHIP
    chip_close(&chip);
#endif
    return 0;
}
