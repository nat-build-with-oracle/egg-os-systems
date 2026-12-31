// frames: what "herdr terminal session observe" writes, on standard input, becomes a picture in this terminal. If the pane there is larger than this one, the left
// part is shown, down to the last line that is not empty: that is where an agent works. Nothing goes back; any key or the end of the input ends it, with 0 or 1
#define _GNU_SOURCE
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <vterm.h>

enum { LARGEST = 4 << 20, MOST = 500 };
static struct termios before;
static int tty = -1;
static void leave(void) { if (tty >= 0) tcsetattr(tty, TCSANOW, &before); if (write(1, "\033[0m\033[?25h\033[2J\033[H", 17)) {} }
static void out(int s) { (void)s; exit(1); }

static size_t decode(char *s, size_t n)                        // base64, in its place
{
    size_t o = 0;
    uint32_t v = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        const char c = s[i];
        const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) break;
        v = v << 6 | (uint32_t)d, bits += 6;
        if (bits >= 8) bits -= 8, s[o++] = (char)(v >> bits);
    }
    return o;
}

static int number(const char *in, const char *name) { const char *p = strstr(in, name); return p ? atoi(p + strlen(name)) : 0; }

static void colour(VTermScreen *s, VTermColor c, int kind)     // 38 or 48
{
    if (VTERM_COLOR_IS_DEFAULT_FG(&c) || VTERM_COLOR_IS_DEFAULT_BG(&c)) { printf("\033[%dm", kind + 1); return; }
    if (VTERM_COLOR_IS_INDEXED(&c)) { printf("\033[%d;5;%dm", kind, c.indexed.idx); return; }
    (void)s;
    printf("\033[%d;2;%d;%d;%dm", kind, c.rgb.red, c.rgb.green, c.rgb.blue);
}

static void show(VTerm *vt, VTermScreen *s)
{
    struct winsize z = { 0 };
    int h, w;
    vterm_get_size(vt, &h, &w);
    if (ioctl(1, TIOCGWINSZ, &z) || !z.ws_row) z.ws_row = 24, z.ws_col = 80;
    int used = h;                                              // the last row with something in it
    for (bool empty = true; used > z.ws_row && empty; used -= empty)
        for (int x = 0; x < w && empty; x++) { VTermScreenCell c; vterm_screen_get_cell(s, (VTermPos){ used - 1, x }, &c); empty = !c.chars[0] || c.chars[0] == ' '; }
    const int from = used > z.ws_row ? used - z.ws_row : 0, columns = w < z.ws_col ? w : z.ws_col;
    printf("\033[?2026h\033[?25l");
    for (int y = 0; y < z.ws_row; y++) {
        printf("\033[%d;1H\033[0m\033[K", y + 1);
        VTermScreenCell last;
        memset(&last, 0, sizeof last);
        for (int x = 0; y + from < h && x < columns;) {
            VTermScreenCell c;
            vterm_screen_get_cell(s, (VTermPos){ y + from, x }, &c);
            if (!x || memcmp(&c.attrs, &last.attrs, sizeof c.attrs) || memcmp(&c.fg, &last.fg, sizeof c.fg) || memcmp(&c.bg, &last.bg, sizeof c.bg)) {
                printf("\033[0%s%s%s%sm", c.attrs.bold ? ";1" : "", c.attrs.italic ? ";3" : "", c.attrs.underline ? ";4" : "", c.attrs.reverse ? ";7" : "");
                colour(s, c.fg, 38), colour(s, c.bg, 48);
                last = c;
            }
            char text[VTERM_MAX_CHARS_PER_CELL * 4 + 1];
            int n = 0;
            for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && c.chars[i]; i++) {
                const uint32_t v = c.chars[i];
                if (v < 32 || (v >= 127 && v < 160) || v > 0x10ffff) continue;          // only letters come through, never a code
                if (v < 0x80) text[n++] = (char)v;
                else if (v < 0x800) text[n++] = (char)(0xc0 | v >> 6), text[n++] = (char)(0x80 | (v & 63));
                else if (v < 0x10000) text[n++] = (char)(0xe0 | v >> 12), text[n++] = (char)(0x80 | (v >> 6 & 63)), text[n++] = (char)(0x80 | (v & 63));
                else text[n++] = (char)(0xf0 | v >> 18), text[n++] = (char)(0x80 | (v >> 12 & 63)), text[n++] = (char)(0x80 | (v >> 6 & 63)), text[n++] = (char)(0x80 | (v & 63));
            }
            if (n) fwrite(text, 1, (size_t)n, stdout);
            else putchar(' ');
            x += c.width > 1 ? 2 : 1;
        }
    }
    printf("\033[0m\033[?2026l");
    fflush(stdout);
}

int main(void)
{
    char *line = malloc(LARGEST);
    size_t n = 0;
    VTerm *const vt = vterm_new(24, 80);
    VTermScreen *const s = vterm_obtain_screen(vt);
    vterm_set_utf8(vt, 1), vterm_screen_enable_altscreen(s, 1), vterm_screen_reset(s, 1);
    tty = open("/dev/tty", O_RDWR | O_CLOEXEC);
    if (!line) return 1;
    if (tty >= 0) {
        tcgetattr(tty, &before);
        struct termios raw = before;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        tcsetattr(tty, TCSANOW, &raw);
    }
    signal(SIGINT, out), signal(SIGTERM, out), signal(SIGHUP, out);
    atexit(leave);
    for (;;) {
        struct pollfd p[] = { { 0, POLLIN, 0 }, { tty, POLLIN, 0 } };
        if (poll(p, 2, -1) < 0) return 1;
        if (p[1].revents) return 0;
        if (!p[0].revents) continue;
        const long got = read(0, line + n, LARGEST - 1 - n);
        if (got <= 0) return 1;
        n += (size_t)got, line[n] = 0;
        bool new = false;
        char *l = line;
        for (char *e; (e = memchr(l, '\n', (size_t)(line + n - l))); l = e + 1) {
            *e = 0;
            char *const b = strstr(l, "\"bytes\":\"");
            if (!b || !strstr(l, "terminal.frame")) continue;
            const char *const rest = strchr(b + 9, '"');       // the other fields may stand before or behind
            const int h = rest ? number(rest, "\"height\":") : 0, w = rest ? number(rest, "\"width\":") : 0;
            if (h < 1 || w < 1 || h > MOST || w > MOST) continue;
            int oh, ow;
            vterm_get_size(vt, &oh, &ow);
            if (h != oh || w != ow) vterm_set_size(vt, h, w);
            const size_t m = decode(b + 9, (size_t)(rest - b - 9));
            vterm_input_write(vt, b + 9, m), new = true;
        }
        n -= (size_t)(l - line);
        memmove(line, l, n);
        if (n >= LARGEST - 1) return 1;
        if (new) show(vt, s);
    }
}
