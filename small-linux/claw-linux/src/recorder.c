// The first program of all. It writes down what the kernel and we say (/dev/kmsg), from the first line on, in these places:
//   - in the memory above that of Linux (the words of the plan say mem=446M, the Pi has 448): it outlives a restart, though not a pulled plug. The next start of this system finds
//     it, and so do we, if claw-pi has run in between: neither it nor the loader comes up here
//   - by UDP to the computer that has given out this system ("server" in boot.txt), as soon as there is an address: first the last run, then this one. tools/hear.py listens there
//   - on trial, on the monitor in large letters, until there is an address or a minute has gone by. Then the terminal gets the screen
//   - on the serial port, our steps only
// A step of ours is a line that begins with "claw: ". It touches no driver but the screen, and needs nobody
#include <arpa/inet.h>
#include <errno.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <sched.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include "trial.h"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

enum { BOX = 446 << 20, SLOT = 512 << 10, HEAD = 32, ROOM = SLOT - HEAD, PORT = 6483, STEPS = 11, LONG = 90 };
struct head { char what[8]; uint32_t run, id, n, spare[3]; };
_Static_assert(sizeof(struct head) == HEAD, "in words");
static volatile uint32_t *box;                                 // two slots: the last run, and this one
static struct head head = { .what = "CLAWLOG" };
static char now_text[ROOM], last_text[ROOM];
static struct head last;
static int slot;

static int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static void to_box(size_t at, const void *from, size_t n)      // whole words: this memory takes nothing else
{
    for (size_t i = at / 4; box && i * 4 < at + n; i++) { uint32_t w; memcpy(&w, (const char *)from + i * 4 - at, 4); box[(size_t)slot * SLOT / 4 + i] = w; }
}
static void from_box(int s, size_t at, void *to, size_t n) { for (size_t i = 0; i < n / 4; i++) ((uint32_t *)to)[i] = box[((size_t)s * SLOT + at) / 4 + i]; }

static void box_open(void)
{
    char words[12];
    uint8_t memory[8] = { 0 };
    int fd = open("/proc/device-tree/memory@0/reg", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { if (read(fd, memory, 8) != 8) memset(memory, 0, 8); close(fd); }
    // Above what the Pi has lies the memory of its graphics chip. And below 446 MB is the memory of Linux
    if (!word(" mem=", words, sizeof words) || strcmp(words, "446M") || ((uint32_t)memory[4] << 24 | memory[5] << 16) < 448u << 20) return;
    if ((fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC)) < 0) return;
    void *const at = mmap(NULL, 2 * SLOT, PROT_READ | PROT_WRITE, MAP_SHARED, fd, BOX);
    close(fd);
    if (at == MAP_FAILED) return;
    box = at;
    for (int s = 0; s < 2; s++) {
        struct head h;
        from_box(s, 0, &h, sizeof h);
        if (!memcmp(h.what, head.what, 8) && h.n <= ROOM && h.run >= last.run) last = h, slot = !s;
    }
    if (last.run) from_box(!slot, HEAD, last_text, (last.n + 3) & ~3u);
    for (size_t i = 0; i < last.n; i++) if ((last_text[i] < ' ' && last_text[i] != '\n') || last_text[i] == 127) last_text[i] = '?';
}
static void add(const char *text, size_t n)
{
    if (n > ROOM - head.n) return;                             // half a megabyte is full: the beginning tells more than the end of so much
    memcpy(now_text + head.n, text, n);
    const size_t from = head.n & ~3u;
    to_box(HEAD + from, now_text + from, head.n + n - from);
    head.n += (uint32_t)n;
    to_box(0, &head, sizeof head);
}

// ---- the monitor

static char steps[STEPS][LONG], before[LONG + 40];
static int64_t step_at[STEPS];
static int n_steps;
static unsigned char *screen;
static int W, H, pitch, tty = -1;
static bool turned;
static stbtt_fontinfo font;

static void step(const char *text, int64_t at)
{
    if (n_steps == STEPS) memmove(steps, steps + 1, sizeof steps - sizeof *steps), memmove(step_at, step_at + 1, sizeof step_at - sizeof *step_at), n_steps--;
    snprintf(steps[n_steps], LONG, "%s", text), step_at[n_steps++] = at;
}
static bool screen_open(void)
{
    static unsigned char file[400000];
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    const int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC), ttf = open("/usr/share/fonts/JetBrainsMono-Bold.ttf", O_RDONLY | O_CLOEXEC);
    const long n = ttf < 0 ? 0 : read(ttf, file, sizeof file);
    if (ttf >= 0) close(ttf);
    if (fb < 0 || n < 1000 || n == sizeof file || !stbtt_InitFont(&font, file, 0) || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 32) return false;
    void *const at = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    close(fb);
    if (at == MAP_FAILED || (size_t)f.line_length * v.yres > f.smem_len) return false;
    screen = at, W = (int)v.xres, H = (int)v.yres, pitch = (int)f.line_length, turned = v.red.offset == 0;
    if ((tty = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC)) >= 0) ioctl(tty, KDSETMODE, KD_GRAPHICS);        // the kernel writes no more letters between ours
    return true;
}
static void line(int y, int size, uint32_t color, const char *text)                // clears its own row. All letters are as wide as each other
{
    static unsigned char px[200 * 200];
    const float s = stbtt_ScaleForPixelHeight(&font, (float)size);
    int up, down, gap, wide, side;
    stbtt_GetFontVMetrics(&font, &up, &down, &gap), stbtt_GetCodepointHMetrics(&font, 'M', &wide, &side);
    const int cw = (int)((float)wide * s + .5f);
    for (int j = y; j < y + size && j < H; j++) memset(screen + (size_t)j * (size_t)pitch, 0, (size_t)W * 4);
    for (int x = W / 40; *text && x + cw < W; text++, x += cw) {
        int x0, y0, x1, y1;
        stbtt_GetCodepointBitmapBox(&font, (unsigned char)*text, s, s, &x0, &y0, &x1, &y1);
        const int w = x1 - x0, h = y1 - y0, top = y + (int)((float)up * s) + y0;
        if (w <= 0 || h <= 0 || w > 200 || h > 200) continue;
        stbtt_MakeCodepointBitmap(&font, px, w, h, w, s, s, (unsigned char)*text);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            const uint32_t a = px[j * w + i], r = (color >> 16 & 255) * a / 255, g = (color >> 8 & 255) * a / 255, b = (color & 255) * a / 255;
            if (a && top + j >= 0 && top + j < H && x + x0 + i >= 0 && x + x0 + i < W) ((uint32_t *)(void *)(screen + (size_t)(top + j) * (size_t)pitch))[x + x0 + i] = turned ? b << 16 | g << 8 | r : r << 16 | g << 8 | b;
        }
    }
}
static void draw(int64_t now, bool all)                        // each second the clock and the last step, which shows how long it has been at it
{
    char text[LONG + 40];
    const int big = H / 9, row = H / 15;
    static int was;
    snprintf(text, sizeof text, "%s  %d s", our_name(), (int)(now / 1000)), line(H / 40, big, 0xffa040, text);
    if (all) line(H / 40 + big, row * 2 / 3, 0x9090ff, before);
    for (int i = all || was != n_steps ? 0 : n_steps - 1; i < n_steps; i++) {
        const int64_t took = (i + 1 < n_steps ? step_at[i + 1] : now) - step_at[i];
        snprintf(text, sizeof text, "%3d.%d  %.60s%s", (int)(step_at[i] / 1000), (int)(step_at[i] / 100 % 10), steps[i], "");
        if (took >= 2000) snprintf(text + strlen(text), sizeof text - strlen(text), "  (%d s)", (int)(took / 1000));
        line(H / 40 + big + row + i * row, row * 5 / 6, i + 1 < n_steps ? 0xc0c0c0 : took >= 5000 ? 0xff5050 : 0xffffff, text);
    }
    was = n_steps;
}

// ---- the network

static int out = -1;
static size_t sent, last_sent;
static int rounds;                                             // of the last run: nobody says that a packet has come, so all of it goes out twice
static bool packet(const struct head *h, const char *text, size_t *at)
{
    char p[1200];
    if (*at >= h->n) return false;
    const int l = snprintf(p, sizeof p, "claw-linux log 1 %08x %u %zu\n", h->id, h->run, *at);
    const size_t n = h->n - *at < 1000 ? h->n - *at : 1000;
    memcpy(p + l, text + *at, n);
    if (send(out, p, (size_t)l + n, MSG_DONTWAIT) < 0) return false;
    return *at += n, true;
}
static void talk(void)
{
    char ip[40] = "";
    if (access("/run/address", F_OK)) { if (out >= 0) close(out), out = -1; return; }
    if (out < 0) {
        struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(PORT) };
        const int fd = open("/run/state/home", O_RDONLY | O_CLOEXEC);          // the keeper has it from boot.txt
        if (fd < 0) return;
        if (read(fd, ip, sizeof ip - 1) < 0) *ip = 0;
        close(fd), ip[strcspn(ip, "\n")] = 0;
        if (inet_pton(AF_INET, ip, &to.sin_addr) != 1 || (out = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0)) < 0) return;
        if (connect(out, (struct sockaddr *)&to, sizeof to)) { close(out), out = -1; return; }
    }
    for (int i = 0; i < 8; i++) {
        if (rounds < 2 && last.run) { if (!packet(&last, last_text, &last_sent)) { if (last_sent >= last.n) last_sent = 0, rounds++; else return; } }
        else if (!packet(&head, now_text, &sent)) return;
    }
}

// ---- what each of the four does with a line

static _Noreturn void follow(void (*line_)(int64_t ms, const char *text), void (*rest)(void))
{
    const int log = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    static char in[8192];
    for (;; usleep(50000)) {
        for (long l; (l = read(log, in, sizeof in - 1)) > 0 || (l < 0 && errno == EPIPE);) {           // EPIPE: some were lost, it goes on behind them
            if (l < 0) continue;
            in[l] = 0;
            unsigned long long us = 0;
            char *what = strchr(in, ';');
            if (!what || sscanf(in, "%*u,%*u,%llu", &us) != 1) continue;
            what++, what[strcspn(what, "\n")] = 0;             // behind it stand words for programs
            line_((int64_t)(us / 1000), what);
        }
        if (rest) rest();
    }
}
static int as_row(char row[1100], int64_t ms, const char *text) { return snprintf(row, 1100, "[%5d.%03d] %.1000s\n", (int)(ms / 1000), (int)(ms % 1000), text); }
static void to_memory(int64_t ms, const char *text) { char row[1100]; add(row, (size_t)as_row(row, ms, text)); }
static void to_network(int64_t ms, const char *text) { box = NULL, to_memory(ms, text); }              // its own copy of the same text, from which the packets are cut

// With claw.text=1 among the words every line of the log runs over the monitor until the terminal comes, and not only ours: small letters, the newest at the bottom
enum { ROWS = 80, WIDE = 200, SMALL = 16, KEPT = 24 };
static char rows[ROWS][WIDE], kept[KEPT][140];                 // kept: ours and those of procd, for the page Debug
static unsigned n_rows, n_kept;
static bool whole;
static void draw_rows(void)
{
    static unsigned char px[95][24 * 24];
    static struct { int x, y, w, h; } is[95];
    static uint32_t one[SMALL * 1920];
    static int cw;
    if (W > 1920) return;
    if (!cw) {
        const float s = stbtt_ScaleForPixelHeight(&font, SMALL);
        int up, down, gap, wide, side;
        stbtt_GetFontVMetrics(&font, &up, &down, &gap), stbtt_GetCodepointHMetrics(&font, 'M', &wide, &side);
        cw = (int)((float)wide * s + .5f);
        for (int c = 0; c < 95; c++) {
            int x1, y1;
            stbtt_GetCodepointBitmapBox(&font, c + 32, s, s, &is[c].x, &is[c].y, &x1, &y1);
            is[c].w = x1 - is[c].x, is[c].h = y1 - is[c].y, is[c].y += (int)((float)up * s);
            if (is[c].w > 0 && is[c].w <= 24 && is[c].h > 0 && is[c].h <= 24) stbtt_MakeCodepointBitmap(&font, px[c], is[c].w, is[c].h, is[c].w, s, s, c + 32); else is[c].w = 0;
        }
    }
    const unsigned fit = H / SMALL < ROWS ? (unsigned)(H / SMALL) : ROWS, first = n_rows > fit ? n_rows - fit : 0;
    for (unsigned i = 0; i < fit; i++) {
        memset(one, 0, (size_t)W * SMALL * 4);
        const char *const t = first + i < n_rows ? rows[(first + i) % ROWS] : "";
        const uint32_t color = strstr(t, "] claw: ") ? 0xffa040 : strstr(t, "] procd: ") ? 0x9090ff : 0xc0c0c0;
        for (int k = 0, x = 8; t[k] && x + cw < W; k++, x += cw) {
            const int c = t[k] < 32 || t[k] > 126 ? '?' - 32 : t[k] - 32;
            for (int b = 0; b < is[c].h; b++) for (int a = 0; a < is[c].w; a++) {
                const int to_x = x + is[c].x + a, to_y = is[c].y + b;
                const uint32_t v = px[c][b * is[c].w + a], r = (color >> 16) * v / 255, g = (color >> 8 & 255) * v / 255, l = (color & 255) * v / 255;
                if (v && to_x >= 0 && to_x < W && to_y >= 0 && to_y < SMALL) one[to_y * W + to_x] = turned ? l << 16 | g << 8 | r : r << 16 | g << 8 | l;
            }
        }
        for (int y = 0; y < SMALL; y++) memcpy(screen + ((size_t)i * SMALL + (size_t)y) * (size_t)pitch, one + y * W, (size_t)W * 4);
    }
}
static void keep_start(void)                                   // the start, for the page Debug. Only for "pi": the cage has another user
{
    const int fd = open("/run/state/start", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0400);
    FILE *const f = fd < 0 ? NULL : fdopen(fd, "w");
    for (unsigned i = n_kept > KEPT ? n_kept - KEPT : 0; f && i < n_kept; i++) fprintf(f, "%s\n", kept[i % KEPT]);
    if (f) { fflush(f); if (fchown(fd, 1000, 1000)) {} fclose(f); }
}

static bool anew, ours, torn;                                  // torn: not all of the system was unpacked
static int64_t drawn = -1000, there;
static void to_monitor(int64_t ms, const char *text)
{
    const bool mine = !strncmp(text, "claw: ", 6);
    if (mine) step(text + 6, ms);
    const bool often = mine && (!strncmp(text + 6, "driver ", 7) || !strncmp(text + 6, "STATE: ", 7));                  // many, and they say little afterwards
    if ((mine && !often) || !strncmp(text, "procd: ", 7)) snprintf(kept[n_kept++ % KEPT], sizeof *kept, "%d.%d %.120s", (int)(ms / 1000), (int)(ms / 100 % 10), mine ? text + 6 : text);
    snprintf(rows[n_rows++ % ROWS], WIDE, "[%5d.%03d] %.180s", (int)(ms / 1000), (int)(ms % 1000), text);
    if (mine || whole) anew = true;
}
static void monitor_rest(void)
{
    static bool tried, tried_text;
    if (!tried) { tried = true, ours = (trial_seconds() || torn) && screen_open(); if (ours) memset(screen, 0, (size_t)pitch * (size_t)H); }
    if (!tried_text) { char is[4]; tried_text = true, whole = word(" claw.text=", is, sizeof is) && *is == '1'; }
    const int64_t now = now_ms();
    there = access("/run/address", F_OK) ? 0 : there ? there : now;
    if (ours && whole) { if (anew && now - drawn >= 150) draw_rows(), drawn = now, anew = false; }
    else if (ours && (now - drawn >= 1000 || anew)) draw(now, anew || drawn < 0), drawn = now, anew = false;
    if (access("/run/state/screen", F_OK) && (!ours || now > 60000 || (!torn && there && now - there > 4000))) keep_start(), ours = false, close(open("/run/state/screen", O_WRONLY | O_CREAT | O_CLOEXEC, 0444));
}

static int console = -1;
static void to_console(int64_t ms, const char *text)
{
    char row[1100];
    if (!strncmp(text, "claw: ", 6)) if (write(console, row, (size_t)as_row(row, ms, text + 6))) {}
}
static _Noreturn void to_serial_port(void)                     // the only one who writes there, and nobody waits for it
{
    if ((console = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC)) < 0) _exit(0);
    follow(to_console, NULL);
}

int main(void)
{
    const mode_t old = umask(0);
    mount("proc", "/proc", "proc", 0, NULL), mount("sys", "/sys", "sysfs", 0, NULL), mount("dev", "/dev", "devtmpfs", 0, NULL);
    umask(old);
    mount("run", "/run", "tmpfs", MS_NOSUID | MS_NODEV, "size=8m,mode=755");       // the root itself has no limit (rootfstype=ramfs): what grows has to lie in something that has one
    mkdir("/run/state", 0755);
    char mine[40] = "";
    const int end = open("/unpacked", O_RDONLY | O_CLOEXEC);   // the last file of all
    if (end >= 0) { if (read(end, mine, sizeof mine - 1)) {} close(end); }
    mine[strcspn(mine, "\n")] = 0;
    torn = strcmp(mine, VERSION) != 0;
    if (torn) close(open("/run/state/torn", O_WRONLY | O_CREAT | O_CLOEXEC, 0444));
    if (fork()) return 0;                                      // init goes on at once
    setsid();
    const int null = open("/dev/null", O_RDWR);                // no word to the serial port, not even by mistake
    dup2(null, 0), dup2(null, 1), dup2(null, 2);
    const int me = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (me >= 0) { if (write(me, "-1000", 5)) {} close(me); }
    box_open();
    head.run = last.run + 1;
    if (getrandom(&head.id, sizeof head.id, GRND_NONBLOCK) != sizeof head.id) head.id = (uint32_t)now_ms();
    to_box(0, &head, sizeof head);
    if (last.run) {                                            // where it ended the last time: for the one who stands before the monitor
        size_t at = 0, end = 0, own = 0;
        for (size_t i = 0; i < last.n; i++) if (last_text[i] == '\n') { if (memmem(last_text + at, i - at, "] claw: ", 8)) own = at; end = at, at = i + 1; }
        snprintf(before, sizeof before, "LAST TIME: to %.8s s, %.80s", last_text + end + 1, (char *)memchr(last_text + own, ']', ROOM - own) + 2);
        before[strcspn(before, "\n")] = 0;
    }
    // Each in a process of its own, and each reads the log for itself: one that gets stuck takes nobody along. On the real board, 29 December 2026, whoever wrote to the serial port stood still
    if (!fork()) follow(to_monitor, monitor_rest);
    if (!fork()) follow(to_network, talk);
    if (!fork()) to_serial_port();
    mlockall(MCL_CURRENT | MCL_FUTURE);
    const struct sched_param first = { .sched_priority = 5 };
    sched_setscheduler(0, SCHED_FIFO, &first);
    const int log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    char text[300];
    int n = snprintf(text, sizeof text, "<5>claw: run %u, %s%s\n", head.run, box ? "written down in the memory" : "NOT written down: the memory is another one", last.run ? "" : ", nothing there of a run before");
    if (write(log, text, (size_t)n)) {}
    if (torn) { static const char says[] = "<5>claw: NOT ALL OF THIS SYSTEM IS HERE: the memory was full while it was unpacked\n"; if (write(log, says, sizeof says - 1)) {} }
    if (last.run) { n = snprintf(text, sizeof text, "<5>claw: %s\n", before); if (write(log, text, (size_t)n)) {} }
    follow(to_memory, NULL);
}
