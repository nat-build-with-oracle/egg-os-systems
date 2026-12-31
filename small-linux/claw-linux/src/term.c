// The terminal on the monitor: /dev/fb0 and the keyboard of tty1, with Thai. In it runs /usr/bin/desk, as the user "pi" and in a network that leads nowhere.
//   term                               on the Pi
//   term --run COMMAND ...             a command as this user in this network, for root
//   term --left N                                      the first N pixels of each line stay free: the orb is drawn there
//   term --picture W H [STATUS] < TEXT > FILE.ppm      what the monitor would show, for tests on any computer
// libvterm knows what the escape codes mean, stb_truetype draws the letters. The last row is ours: the address, the door, black, the language of the keyboard
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <poll.h>
#include <pty.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <vterm.h>
#include "arrow.h"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

enum { PI_USER = 1000, SCREEN_USER = 102, ROWS = 36, FONTS = 4, KEPT = 4096, INK = 0x1e1e2e, PAPER = 0xcdd6f4, BAR = 0x313244, BAR_TEXT = 0xa6adc8 };
#ifndef FONT_FOLDER
#define FONT_FOLDER "/usr/share/fonts/"
#endif

static uint8_t *screen;                                        // the memory of the monitor
static size_t pitch;
static int W, H, cw, ch, cols, rows;                           // rows: without ours
static bool turned;                                            // red first
static VTerm *vt;
static VTermScreen *vs;
static bool *dirty;
static VTermPos cursor;
static bool cursor_shown = true;

// ---- letters

static struct font { stbtt_fontinfo f; float sx, sy; int base; bool there; } fonts[FONTS];     // 0: Latin, 1: Latin, bold, 2: Thai, 3: what the others have not
static struct glyph { uint32_t c; uint8_t bold, wide, used; uint8_t *px; } *glyphs;            // px: 2 cells wide, a cell high

static bool font_open(struct font *f, const char *name, float share)            // share: how much of the cell's height the letters take
{
    char path[200];
    snprintf(path, sizeof path, FONT_FOLDER "%s", name);
    FILE *file = fopen(path, "re");
    if (!file) return fprintf(stderr, "no font %s\n", path), false;
    fseek(file, 0, SEEK_END);
    const long n = ftell(file);
    unsigned char *all = malloc((size_t)n);
    rewind(file);
    const bool good = all && fread(all, 1, (size_t)n, file) == (size_t)n && stbtt_InitFont(&f->f, all, stbtt_GetFontOffsetForIndex(all, 0));
    fclose(file);
    if (!good) return false;
    int up, down, gap, advance, side;
    stbtt_GetFontVMetrics(&f->f, &up, &down, &gap);
    f->sy = stbtt_ScaleForPixelHeight(&f->f, (float)ch * share);
    const int probe = stbtt_FindGlyphIndex(&f->f, 'M') ? 'M' : 0xe01;
    stbtt_GetCodepointHMetrics(&f->f, probe, &advance, &side);
    f->sx = (float)cw / (float)advance;
    if (f->sx > f->sy * 1.12f) f->sx = f->sy * 1.12f;
    f->base = (int)((float)ch * .5f + ((float)up + (float)down) * f->sy * .5f + .5f);
    return f->there = true;
}

static bool thai_above(uint32_t c) { return c == 0xe31 || (c >= 0xe34 && c <= 0xe37) || c == 0xe47 || c == 0xe4d; }
static bool thai_tone(uint32_t c) { return (c >= 0xe48 && c <= 0xe4c) || c == 0xe4e; }
static bool thai_on_top(uint32_t c) { return thai_above(c) || thai_tone(c) || (c >= 0xe38 && c <= 0xe3a); }

static void box_part(uint8_t *px, int x0, int y0, int x1, int y1, uint8_t v)
{
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < ch; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < cw; x++) px[y * 2 * cw + x] = v;
}

static bool drawn_by_hand(uint8_t *px, uint32_t c)             // lines and blocks have to touch the next cell exactly
{
    const int l = ch / 16 + (ch < 24), mx = (cw - l) / 2, my = (ch - l) / 2;
    int a = 0, b = 0, u = 0, d = 0;                            // left, right, up, down: thickness in units of l
    switch (c) {
    case 0x2500: case 0x2504: case 0x2508: case 0x254c: a = b = 1; break;
    case 0x2501: case 0x2505: case 0x2509: case 0x254d: a = b = 2; break;
    case 0x2502: case 0x2506: case 0x250a: case 0x254e: u = d = 1; break;
    case 0x2503: case 0x2507: case 0x250b: case 0x254f: u = d = 2; break;
    case 0x250c: case 0x256d: b = d = 1; break;
    case 0x2510: case 0x256e: a = d = 1; break;
    case 0x2514: case 0x2570: b = u = 1; break;
    case 0x2518: case 0x256f: a = u = 1; break;
    case 0x250f: b = d = 2; break;
    case 0x2513: a = d = 2; break;
    case 0x2517: b = u = 2; break;
    case 0x251b: a = u = 2; break;
    case 0x251c: b = u = d = 1; break;
    case 0x2524: a = u = d = 1; break;
    case 0x252c: a = b = d = 1; break;
    case 0x2534: a = b = u = 1; break;
    case 0x253c: a = b = u = d = 1; break;
    case 0x2574: a = 1; break;
    case 0x2575: u = 1; break;
    case 0x2576: b = 1; break;
    case 0x2577: d = 1; break;
    default:
        if (c >= 0x2800 && c <= 0x28ff) {                      // braille: agents turn it while they think
            static const uint8_t where[8][2] = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 1, 0 }, { 1, 1 }, { 1, 2 }, { 0, 3 }, { 1, 3 } };
            const int r = cw / 5 < 2 ? 2 : cw / 5;
            for (int i = 0; i < 8; i++) if (c >> i & 1) { const int x = cw / 4 + where[i][0] * cw / 2 - r / 2, y = ch / 8 + where[i][1] * ch / 4 - r / 2; box_part(px, x, y, x + r, y + r, 255); }
            return true;
        }
        if (c == 0x2580) { box_part(px, 0, 0, cw, ch / 2, 255); return true; }
        if (c >= 0x2581 && c <= 0x2588) { box_part(px, 0, ch - (int)(c - 0x2580) * ch / 8, cw, ch, 255); return true; }
        if (c >= 0x2589 && c <= 0x258f) { box_part(px, 0, 0, (int)(0x2590 - c) * cw / 8, ch, 255); return true; }
        if (c == 0x2590) { box_part(px, cw / 2, 0, cw, ch, 255); return true; }
        if (c >= 0x2591 && c <= 0x2593) { box_part(px, 0, 0, cw, ch, (uint8_t)((c - 0x2590) * 64)); return true; }
        if (c == 0x2594) { box_part(px, 0, 0, cw, ch / 8, 255); return true; }
        if (c == 0x2595) { box_part(px, cw - cw / 8 - 1, 0, cw, ch, 255); return true; }
        return false;
    }
    const int grow = (a == 2 || b == 2 || u == 2 || d == 2) ? l / 2 + 1 : 0;
    if (a) box_part(px, 0, my - grow, mx + l + grow, my + l + grow, 255);
    if (b) box_part(px, mx - grow, my - grow, cw, my + l + grow, 255);
    if (u) box_part(px, mx - grow, 0, mx + l + grow, my + l + grow, 255);
    if (d) box_part(px, mx - grow, my - grow, mx + l + grow, ch, 255);
    return true;
}

static const uint8_t *glyph(uint32_t c, bool bold, bool wide, bool raised)      // raised: a tone above another sign
{
    const uint32_t key = c | (raised ? 1u << 31 : 0);
    struct glyph *g = &glyphs[(key * 2654435761u ^ (bold ? 977u : 0) ^ (wide ? 3571u : 0)) % KEPT];
    if (g->used && g->c == key && g->bold == bold && g->wide == wide) return g->px;
    if (!g->px && !(g->px = malloc((size_t)(2 * cw * ch)))) return NULL;
    memset(g->px, 0, (size_t)(2 * cw * ch));
    g->c = key, g->bold = bold, g->wide = wide, g->used = 1;
    c = c == 0x23fa ? 0x25cf : c == 0x23bf ? 0x2514 : c;       // signs of coding agents that these fonts have not
    if (drawn_by_hand(g->px, c)) return g->px;
    int which = c >= 0xe00 && c < 0xe80 ? 2 : bold ? 1 : 0;
    if (!fonts[which].there || !stbtt_FindGlyphIndex(&fonts[which].f, (int)c)) which = 3;
    const struct font *f = &fonts[which];
    if (!f->there) return g->px;
    int w, h, x, y, advance, side;
    float sx = f->sx;
    stbtt_GetCodepointHMetrics(&f->f, (int)c, &advance, &side);
    const int room = wide ? 2 * cw : cw;
    if ((float)advance * sx > (float)room + .5f) sx = (float)room / (float)advance;
    unsigned char *px = stbtt_GetCodepointBitmap(&f->f, sx, f->sy, (int)c, &w, &h, &x, &y);
    if (!px) return g->px;
    if (which == 2 && thai_on_top(c)) {                        // these fonts draw them to the left of the pen, over the letter before
        if (x < 0) x += cw;
        if (x + w > cw) x = cw - w;
    }
    y += f->base;
    if (thai_tone(c) && !raised) y += ch / 9;                  // nothing below it: it comes down to the letter
    if (y < 0 && which == 2) y = 0;
    for (int j = 0; j < h; j++) {
        if (y + j < 0 || y + j >= ch) continue;
        for (int i = 0; i < w; i++) {
            if (x + i < 0 || x + i >= room) continue;
            uint8_t *const to = &g->px[(y + j) * 2 * cw + x + i];
            int v = px[j * w + i];
            if (which == 2) v = v * 7 / 5 > 255 ? 255 : v * 7 / 5;     // a thin font, beside the others
            if (bold && which >= 2 && i) v = v + px[j * w + i - 1] > 255 ? 255 : v + px[j * w + i - 1];
            if (v > *to) *to = (uint8_t)v;
        }
    }
    stbtt_FreeBitmap(px, NULL);
    return g->px;
}

// ---- the picture

static uint32_t *line;                                         // one row of cells, before it goes to the monitor

static void cell(int col, const uint32_t *chars, int most, bool bold, int width, uint32_t fg, uint32_t bg)
{
    const int x0 = col * cw, room = width > 1 ? 2 * cw : cw;
    for (int y = 0; y < ch; y++) for (int x = 0; x < room && x0 + x < W; x++) line[y * W + x0 + x] = bg;
    bool above = false;
    for (int i = 0; i < most && chars[i]; i++) {
        if (chars[i] == ' ') continue;
        const uint8_t *px = glyph(chars[i], bold, width > 1, above && thai_tone(chars[i]));
        above = above || thai_above(chars[i]);
        for (int y = 0; px && y < ch; y++)
            for (int x = 0; x < room && x0 + x < W; x++) {
                const uint32_t v = px[y * 2 * cw + x], n = 255 - v;
                if (!v) continue;
                uint32_t *const to = &line[y * W + x0 + x], o = *to;
                *to = (((fg >> 16 & 255) * v + (o >> 16 & 255) * n) / 255) << 16 | (((fg >> 8 & 255) * v + (o >> 8 & 255) * n) / 255) << 8 | ((fg & 255) * v + (o & 255) * n) / 255;
            }
    }
}

static void show_line(int row)
{
    for (int y = 0; y < ch && row * ch + y < H; y++) {
        uint32_t *const to = (uint32_t *)(void *)(screen + (size_t)(row * ch + y) * pitch), *const from = line + y * W;
        for (int x = 0; x < W; x++) to[x] = 0xff000000 | (turned ? (from[x] & 0xff00) | from[x] >> 16 | (from[x] & 0xff) << 16 : from[x]);
    }
}

static uint32_t rgb(VTermColor c, uint32_t instead)
{
    if (VTERM_COLOR_IS_DEFAULT_FG(&c) || VTERM_COLOR_IS_DEFAULT_BG(&c)) return instead;
    vterm_screen_convert_color_to_rgb(vs, &c);
    return (uint32_t)(c.rgb.red << 16 | c.rgb.green << 8 | c.rgb.blue);
}

static void draw_row(int row)
{
    for (int i = 0; i < W * ch; i++) line[i] = INK;
    for (int col = 0; col < cols;) {
        VTermScreenCell c, next;
        vterm_screen_get_cell(vs, (VTermPos){ row, col }, &c);
        const int width = c.width > 1 ? 2 : 1;
        uint32_t chars[VTERM_MAX_CHARS_PER_CELL + 2] = { 0 };
        int n = 0;
        for (; n < VTERM_MAX_CHARS_PER_CELL && c.chars[n] && c.chars[n] != (uint32_t)-1; n++) chars[n] = c.chars[n];
        // SARA AM: its ring belongs above the letter before, below a tone
        if (chars[0] == 0xe33) chars[0] = 0xe32;
        if (n && chars[0] >= 0xe01 && chars[0] <= 0xe2e && col + 1 < cols && vterm_screen_get_cell(vs, (VTermPos){ row, col + 1 }, &next) && next.chars[0] == 0xe33) {
            memmove(chars + 2, chars + 1, (size_t)(n - 1) * sizeof *chars), chars[1] = 0xe4d, n++;
        }
        uint32_t fg = rgb(c.fg, PAPER), bg = rgb(c.bg, INK);
        if (c.attrs.reverse) { const uint32_t t = fg; fg = bg, bg = t; }
        if (c.attrs.conceal) fg = bg;
        if (cursor_shown && cursor.row == row && cursor.col == col) { const uint32_t t = fg; fg = bg, bg = t; }
        cell(col, chars, n, c.attrs.bold, width, fg, bg);
        if (c.attrs.underline || c.attrs.strike) {
            const int y = c.attrs.underline ? ch - 2 : ch / 2;
            for (int x = col * cw; x < (col + width) * cw && x < W; x++) line[y * W + x] = fg;
        }
        col += width;
    }
    show_line(row);
}

static int letter(const char **p)                              // UTF-8
{
    const unsigned char *s = (const unsigned char *)*p;
    const int n = *s < 0x80 ? 1 : *s < 0xe0 ? 2 : *s < 0xf0 ? 3 : 4;
    int c = n == 1 ? *s : *s & (0x7f >> n);
    for (int i = 1; i < n; i++) { if ((s[i] & 0xc0) != 0x80) { *p += 1; return '?'; } c = c << 6 | (s[i] & 0x3f); }
    *p += n;
    return c;
}

static void draw_bar(const char *text, const char *right)
{
    for (int i = 0; i < W * ch; i++) line[i] = BAR;
    for (int side = 0; side < 2; side++) {
        const char *p = side ? right : text;
        int col = 1;
        if (side) { int n = 0; for (const char *q = p; *q;) n += !thai_on_top((uint32_t)letter(&q)); col = cols - n - 1; }
        while (*p && col < cols) {
            uint32_t chars[4] = { (uint32_t)letter(&p) };
            for (int n = 1; n < 3; n++) { const char *q = p; const uint32_t c = *q ? (uint32_t)letter(&q) : 0; if (!thai_on_top(c)) break; chars[n] = c, p = q; }
            cell(col++, chars, 4, side, 1, side ? PAPER : BAR_TEXT, BAR);
        }
    }
    show_line(rows);
}

// One line in the free part at the left, below the orb: how things stand with ears and mouth. talk writes it down as one letter (hat/show.h)
static void draw_menu(int left)                                // below the orb and the words
{
    uint8_t *const all = screen; const int wide = W, high = (rows + 1) * ch;
    screen -= left * 4, W = left;
    for (int i = 0; i < MENU_ITEMS; i++) {
        for (int k = 0; k < W * ch; k++) line[k] = 0;
        int col = 3;
        for (const char *p = menu[i].name; *p; p++) cell(col++, (const uint32_t[4]){ (uint32_t)*p }, 4, menu[i].page == 'T', 1, menu[i].page == 'T' ? 0xffd75f : 0x8fd3ff, 0);
        show_line((high * MENU_AT / 720 + i * high * MENU_STEP / 720 + ch / 2) / ch);
    }
    screen = all, W = wide;
}
static void draw_state(int left, bool anew)                    // left: so wide is that part
{
    static char was = 0;
    if (anew) was = 0;
    char is = 'L';
    const int fd = open("/run/talk/show.is", O_RDONLY | O_CLOEXEC);
    if (fd < 0 || read(fd, &is, 1) != 1) is = '-';
    if (fd >= 0) close(fd);
    if (strchr("LT", is) && access("/run/address", F_OK)) is = 'N';                     // it hears, and nobody can answer
    if (is == was) return;
    was = is;
    draw_menu(left);
    const char *const text = is == 'L' ? "ฟังอยู่" : is == 'H' ? "กำลังฟัง" : is == 'W' ? "กำลังเขียน" : is == 'T' ? "กำลังคิด" : is == 'S' ? "กำลังพูด" : is == 'M' ? "ปิดเสียงอยู่" : is == 'N' ? "ไม่มีเครือข่าย" : "";
    uint8_t *const all = screen; const int wide = W;
    screen -= left * 4, W = left;                              // the same tools, in that part
    for (int i = 0; i < W * ch; i++) line[i] = 0;
    int n = 0;
    for (const char *q = text; *q;) n += !thai_on_top((uint32_t)letter(&q));
    int col = (W / cw - n) / 2;
    bool am = false;                                           // SARA AM: its ring stands on the letter before, as in draw_row
    for (const char *p = text; *p;) {
        uint32_t chars[5] = { (uint32_t)letter(&p) };
        int k = 1;
        if (am) chars[0] = 0xe32;
        for (; k < 3; k++) { const char *q = p; const uint32_t c = *q ? (uint32_t)letter(&q) : 0; if (!thai_on_top(c)) break; chars[k] = c, p = q; }
        const char *q = p;
        am = *q && letter(&q) == 0xe33;
        if (am) chars[k] = 0xe4d;
        cell(col++, chars, 5, false, 1, is == 'N' ? 0xf38ba8 : is == 'L' ? BAR_TEXT : PAPER, 0);
    }
    show_line((248 + ch - 1) / ch);                            // the orb ends there: SHOWS in talk.rs
    screen = all, W = wide;
}

// ---- what libvterm says

static int on_damage(VTermRect r, void *u) { (void)u; for (int y = r.start_row; y < r.end_row && y < rows; y++) dirty[y] = true; return 1; }
static int on_cursor(VTermPos now, VTermPos old, int visible, void *u) { (void)u, (void)visible; if (old.row < rows) dirty[old.row] = true; if (now.row < rows) dirty[now.row] = true; cursor = now; return 1; }
static int on_prop(VTermProp p, VTermValue *v, void *u) { (void)u; if (p == VTERM_PROP_CURSORVISIBLE) cursor_shown = v->boolean, dirty[cursor.row] = true; return 1; }
static const VTermScreenCallbacks callbacks = { .damage = on_damage, .movecursor = on_cursor, .settermprop = on_prop };
static int child_tty = -1;
static void on_answer(const char *s, size_t n, void *u) { (void)u; if (child_tty >= 0 && write(child_tty, s, n)) {} }

static bool open_all(void)
{
    static const uint32_t sixteen[] = { 0x45475a, 0xf38ba8, 0xa6e3a1, 0xf9e2af, 0x89b4fa, 0xf5c2e7, 0x94e2d5, 0xbac2de, 0x585b70, 0xf38ba8, 0xa6e3a1, 0xf9e2af, 0x89b4fa, 0xf5c2e7, 0x94e2d5, 0xa6adc8 };
    ch = H / ROWS < 14 ? 14 : H / ROWS;
    cw = ch / 2;
    cols = W / cw, rows = H / ch - 1;
    glyphs = calloc(KEPT, sizeof *glyphs), dirty = calloc((size_t)rows + 1, sizeof *dirty), line = malloc((size_t)(W * ch) * sizeof *line);
    if (!glyphs || !dirty || !line || !font_open(&fonts[0], "JetBrainsMono-Regular.ttf", 1.08f)) return false;
    font_open(&fonts[1], "JetBrainsMono-Bold.ttf", 1.08f);
    font_open(&fonts[2], "TlwgMono.ttf", 1.0f);
    font_open(&fonts[3], "DejaVuSansMono.ttf", .98f);
    vt = vterm_new(rows, cols);
    vterm_set_utf8(vt, 1);
    vterm_output_set_callback(vt, on_answer, NULL);
    vs = vterm_obtain_screen(vt);
    vterm_screen_set_callbacks(vs, &callbacks, NULL);
    vterm_screen_enable_altscreen(vs, 1);
    vterm_screen_set_damage_merge(vs, VTERM_DAMAGE_ROW);
    VTermState *state = vterm_obtain_state(vt);
    for (int i = 0; i < 16; i++) { VTermColor c; vterm_color_rgb(&c, (uint8_t)(sixteen[i] >> 16), (uint8_t)(sixteen[i] >> 8), (uint8_t)sixteen[i]); vterm_state_set_palette_color(state, i, &c); }
    VTermColor fg, bg;
    vterm_color_rgb(&fg, PAPER >> 16, PAPER >> 8 & 255, PAPER & 255), vterm_color_rgb(&bg, INK >> 16, INK >> 8 & 255, INK & 255);
    vterm_screen_set_default_colors(vs, &fg, &bg);
    vterm_screen_reset(vs, 1);
    return true;
}

static void draw_all(void) { vterm_screen_flush_damage(vs); for (int y = 0; y < rows; y++) if (dirty[y]) dirty[y] = false, draw_row(y); }

// ---- the keyboard: what Linux makes of the keys, with Kedmanee behind Ctrl and the space bar

#include "thai.h"
static bool thai_keys;
static char wish;                                              // F1: the terminal, F2: the page Flow, F3: Debug. As in claw-pi
static size_t keys(const char *from, size_t n, char *to)       // to: 4 times as long
{
    size_t out = 0;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)from[i];
        if (!c) { thai_keys = !thai_keys; continue; }
        if (c == 27 && i + 3 < n && from[i + 1] == '[' && from[i + 2] == '[' && from[i + 3] >= 'A' && from[i + 3] <= 'E') {
            if (from[i + 3] <= 'C') { wish = "TFD"[from[i + 3] - 'A'], i += 3; continue; }
            // F4 and F5 as a console says them, for xterm
            static const char *const f[] = { "\033OP", "\033OQ", "\033OR", "\033OS", "\033[15~" };
            out += (size_t)sprintf(to + out, "%s", f[from[i + 3] - 'A']), i += 3;
            continue;
        }
        if (c == 27) {                                         // other codes, as they are
            to[out++] = (char)c;
            if (i + 1 < n && from[i + 1] == '[') for (to[out++] = from[++i]; i + 1 < n;) { to[out++] = from[++i]; if (from[i] >= '@' && from[i] <= '~') break; }
            else if (i + 1 < n) to[out++] = from[++i];
            continue;
        }
        if (thai_keys && c > ' ' && c < 127) { out += (size_t)sprintf(to + out, "%s", kedmanee[c - '!']); continue; }
        to[out++] = (char)c;
    }
    return out;
}

// ---- on the Pi

static void become_pi(char **command)                          // the user "pi", in the network that leads nowhere
{
    const int net = open("/run/netns/pi", O_RDONLY | O_CLOEXEC);
    if (net < 0 || setns(net, CLONE_NEWNET)) _exit(111);       // never with the real network
    if (setgroups(0, NULL) || setgid(PI_USER) || setuid(PI_USER) || chdir("/home/pi")) _exit(112);
    char *const around[] = { "HOME=/home/pi", "USER=pi", "PATH=/usr/bin:/bin", "TERM=xterm-256color", "COLORTERM=truecolor", "LANG=C.UTF-8", "SHELL=/bin/sh", NULL };
    execve(*command, command, around);
    _exit(127);
}

static pid_t desk(void)
{
    struct winsize size = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols, .ws_xpixel = (unsigned short)W, .ws_ypixel = (unsigned short)(rows * ch) };
    const pid_t p = forkpty(&child_tty, NULL, NULL, &size);
    if (p) return fcntl(child_tty, F_SETFD, FD_CLOEXEC), p;
    signal(SIGPIPE, SIG_DFL);
    char *command[] = { "/usr/bin/desk", NULL };
    become_pi(command);
    return 0;
}

// ---- the mouse: /dev/input/mice, three bytes for each step, whatever mouse it is and whenever it is plugged in

static struct spot pointer = { -1, -1, false };
static int64_t moved;                                          // when, in ms
static char clicked;                                           // l or r: a button has just gone down
static void mouse(int fd, int wide, int high, int64_t now)
{
    static uint8_t some[3]; static int have, down;
    uint8_t got[96];
    const long n = read(fd, got, sizeof got);
    if (pointer.x < 0) pointer = (struct spot){ wide / 2, high / 2, false };
    for (long i = 0; i < n; i++) {
        if (!have && !(got[i] & 8)) continue;                  // not the first of three
        some[have++] = got[i];
        if (have < 3) continue;
        have = 0, pointer.x += some[1] - ((some[0] & 16) << 4), pointer.y -= some[2] - ((some[0] & 32) << 3), moved = now, pointer.on = true;
        pointer.x = pointer.x < 0 ? 0 : pointer.x >= wide ? wide - 1 : pointer.x, pointer.y = pointer.y < 0 ? 0 : pointer.y >= high ? high - 1 : pointer.y;
        if (some[0] & ~down & 3) clicked = some[0] & ~down & 1 ? 'l' : 'r';
        down = some[0] & 3;
    }
}
static void tell_pointer(void)                                 // for hat/orb.c
{
    char text[40];
    const int n = snprintf(text, sizeof text, "%5d %5d %d\n", pointer.x, pointer.y, pointer.on), fd = open("/run/talk/pointer", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) { if (pwrite(fd, text, (size_t)n, 0)) {} close(fd); }
}

static int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }

// What is under the arrow, as on every page: a name of the menu. On Flow there is none, and all of it leads back to the terminal
static char under(char page, int left, int wide, int high)
{
    if (page == 'F') return 'T';
    const int x = pointer.x - (page == 'T' ? 0 : wide - left), y = pointer.y - high * MENU_AT / 720, step = high * MENU_STEP / 720;
    return x >= 0 && x < left && y >= 0 && y < step * MENU_ITEMS ? menu[y / step].page : 0;
}

// Which page: talk makes the file, and turns the page when the button is held. On the pages Flow and Debug all of the monitor belongs to hat/orb.c
static char page_is = 'T';
static bool other_page(void)
{
    char is = 'T';
    const int fd = open("/run/talk/view", O_RDWR | O_CLOEXEC);
    if (fd >= 0) { if (wish ? pwrite(fd, &wish, 1, 0) : 0) {} if (pread(fd, &is, 1, 0)) {} close(fd); }
    wish = 0;
    page_is = is;
    return is == 'F' || is == 'D';
}

// What is typed on the page Flow is an order: talk keeps the line, and ends it with Enter. First the keyboard, T or E
static void to_flow(const char *text, size_t n)
{
    char all[2000];
    if (n > sizeof all - 2 || memchr(text, '\n', n)) return;
    all[0] = thai_keys ? 'T' : 'E', memcpy(all + 1, text, n), all[n + 1] = '\n';
    const int fd = open("/run/talk/typed", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) { if (write(fd, all, n + 2)) {} close(fd); }
}

static void right_click(void)                                  // as the button of the HAT, short. talk knows what that means now
{
    const int fd = open("/run/talk/typed", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) { if (write(fd, "R\n", 2)) {} close(fd); }
}

static void bar_text(char *to, size_t size)                    // what the keeper has written
{
    const int fd = open("/run/state/line", O_RDONLY | O_CLOEXEC);
    const long n = fd < 0 ? -1 : read(fd, to, size - 1);
    if (fd >= 0) close(fd);
    to[n > 0 ? n : 0] = 0;
    to[strcspn(to, "\n")] = 0;
}

static void write_whole(const char *s, size_t n)               // libvterm wants whole letters: what a read has cut in two waits for its rest
{
    static char all[8192 + 4];
    static size_t left;
    while (n) {
        const size_t m = n < sizeof all - left ? n : sizeof all - left;
        memcpy(all + left, s, m), s += m, n -= m, left += m;
        size_t end = left, back = 0;
        while (back < 3 && back < left && ((unsigned char)all[left - 1 - back] & 0xc0) == 0x80) back++;
        if (back < left) {
            const unsigned char c = (unsigned char)all[left - 1 - back];
            const size_t needs = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
            if (needs > back + 1) end = left - 1 - back;
        }
        vterm_input_write(vt, all, end);
        memmove(all, all + end, left - end), left -= end;
    }
}

static int picture(int argc, char **argv)
{
    W = atoi(argv[2]), H = atoi(argv[3]), pitch = (size_t)W * 4, screen = calloc((size_t)H, pitch);
    if (W < 200 || H < 200 || !screen || !open_all()) return 1;
    char text[65536];
    const char *const cut = getenv("CUT");                      // in pieces of so many bytes, for the tests
    for (size_t n; (n = fread(text, 1, cut ? (size_t)atoi(cut) : sizeof text, stdin)) > 0;) write_whole(text, n);
    draw_all();
    draw_bar(argc > 4 ? argv[4] : "", "EN");
    printf("P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) { const uint32_t v = ((uint32_t *)(void *)screen)[i]; putchar(v >> 16 & 255), putchar(v >> 8 & 255), putchar(v & 255); }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "--picture")) return picture(argc, argv);
    if (argc >= 3 && !strcmp(argv[1], "--run")) become_pi(argv + 2);
    const int log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);   // never to the serial port: keeper.c, say()
    if (log >= 0) dup2(log, 2);
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    const int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC), tty = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fb < 0 || tty < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 32) return fprintf(stderr, "<5>claw: TERM: no screen with 32 bits\n"), sleep(5), 1;
    void *at = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (at == MAP_FAILED || (size_t)f.line_length * v.yres > f.smem_len) return 1;
    screen = at, pitch = f.line_length, W = (int)v.xres, H = (int)v.yres, turned = v.red.offset == 0;
    struct termios t;
    tcgetattr(tty, &t), cfmakeraw(&t), tcsetattr(tty, TCSANOW, &t);
    ioctl(tty, KDSKBMODE, K_UNICODE), ioctl(tty, KDSETMODE, KD_GRAPHICS);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) ((uint32_t *)(void *)(screen + (size_t)y * pitch))[x] = 0xff000000;
    int free_ = argc >= 3 && !strcmp(argv[1], "--left") ? atoi(argv[2]) : 0;
    char there = '0';                                          // /etc/hat writes it. Without the HAT there is no orb, and the terminal has all of the monitor
    for (int i = 0, fd; free_ && i < 200; i++, usleep(100000)) if ((fd = open("/run/state/hat", O_RDONLY | O_CLOEXEC)) >= 0) { if (read(fd, &there, 1)) {} close(fd); break; }
    if (there != '1') {
        free_ = 0;                                             // and that holds for the others as well: if nobody has answered yet, the answer is no
        const int no = open("/run/state/hat", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (no >= 0) { if (write(no, "0\n", 2)) {} close(no); }
    }
    if (free_ < 0 || free_ > W / 2) free_ = 0;
    if (free_) screen += free_ * 4, W -= free_;               // for the orb (hat/orb.c)
    const int mice = open("/dev/input/mice", O_RDONLY | O_NONBLOCK | O_CLOEXEC);               // as long as it may still be opened
    if (!open_all()) return sleep(5), 1;
    while (access("/run/netns/ready", F_OK)) usleep(100000);
    for (int i = 0; i < 900 && access("/run/state/screen", F_OK); i++) usleep(100000);         // on trial the recorder has the screen first
    ioctl(tty, KDSETMODE, KD_GRAPHICS);
    pid_t child = desk();
    // From here on nothing needs a right any more. The desk has begun, and a new one comes with a new terminal: init starts it
    if (setgroups(0, NULL) || setgid(SCREEN_USER) || setuid(SCREEN_USER) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) return 1;
    fprintf(stderr, "<5>claw: TERM: %dx%d, %d columns, %d rows\n", W + free_, H, cols, rows);

    char text[8192], typed[1024], bar[400] = "", was[400] = "?";
    bool was_thai = false;
    int64_t drawn = 0, looked = 0, back = 0;                   // back: when the terminal has come back
    bool away = false, swept = true;
    for (;;) {
        struct pollfd p[] = { { child_tty, POLLIN, 0 }, { tty, POLLIN, 0 }, { mice, POLLIN, 0 } };
        poll(p, 3, 100);
        if (p[2].revents & POLLIN) {
            mouse(mice, W + free_, H, now_ms());
            if (clicked == 'r') right_click();
            else if (clicked && free_) { const char to = under(page_is, free_, W + free_, H); if (to) wish = to; }
            clicked = 0;
        }
        if (p[1].revents & POLLIN) { const long n = read(tty, typed, sizeof typed / 4); if (n > 0) { const size_t m = keys(typed, (size_t)n, text); if (away) to_flow(text, m); else if (m && write(child_tty, text, m)) {} } }
        if (p[0].revents & (POLLIN | POLLHUP)) {
            const long n = read(child_tty, text, sizeof text);
            if (n > 0) write_whole(text, (size_t)n);
            else if (n == 0 || (errno != EAGAIN && errno != EINTR)) { int how = 0; waitpid(child, &how, 0); fprintf(stderr, "<5>claw: TERM: the desk has ended (%d)\n", WIFEXITED(how) ? WEXITSTATUS(how) : -WTERMSIG(how)); sleep(1); return 0; }
        }
        const int64_t now = now_ms();
        if (now - drawn < 25) continue;                        // 40 pictures a second at most
        drawn = now;
        static struct spot shown;                              // where the arrow stands on the monitor
        if (pointer.on && now - moved > 3000) pointer.on = false;
        const bool goes = shown.on != pointer.on || shown.x != pointer.x || shown.y != pointer.y;
        if (goes && free_) tell_pointer();
        const struct spot old = shown;
        shown = pointer;
        if (free_ > 0) {
            const bool other = other_page();
            if (away && !other) back = now, swept = false;
            away = other;
            if (away) continue;                                // what the desk writes is kept, and stands there later
            // The orb may still be at its last large picture: so all of it is drawn after 0.3 s, and once more after 1 s
            if (!swept && now - back >= 300) {
                static bool twice;
                for (int y = 0; y < H; y++) for (int x = -free_; x < W; x++) if (x < 0 ? x < -free_ + 20 || x >= -free_ + 228 || y < 40 || y >= 248 : false) ((uint32_t *)(void *)(screen + (size_t)y * pitch))[x] = 0xff000000;
                for (int y = 0; y < rows; y++) dirty[y] = true;
                *was = 0, was_thai = !thai_keys, draw_state(free_, true), swept = twice, back = now + 400, twice = !twice;
            }
            if (!swept && !back) continue;
        }
        const struct part mine = { 0, 0, W + free_, H }, orb = { 20, 40, 208, 208 };               // SHOWS in talk.rs: there the arrow is drawn by hat/orb.c
        if (goes && old.on) {                                  // what was under it comes back
            for (int y = old.y / ch; y <= (old.y + ARROW_H) / ch; y++) if (y < rows) dirty[y] = true; else *was = 0, was_thai = !thai_keys;
            if (old.x < free_) {
                for (int y = old.y; y < old.y + ARROW_H && y < H; y++) for (int x = old.x; x < old.x + ARROW_W && x < free_; x++) if (!in_part(&orb, x, y)) ((uint32_t *)(void *)(screen + (size_t)y * pitch))[x - free_] = 0xff000000;
                draw_state(free_, true);
            }
        }
        draw_all();
        if (now - looked > 500) looked = now, bar_text(bar, sizeof bar);
        if (free_ > 0) draw_state(free_, false);
        if (strcmp(bar, was) || thai_keys != was_thai) strcpy(was, bar), was_thai = thai_keys, draw_bar(bar, thai_keys ? "ไทย" : "EN");
        if (shown.on) arrow_over((uint32_t *)(void *)(screen - free_ * 4), pitch / 4, mine, free_ ? &orb : NULL, shown);          // each time: a row may have been drawn over it
    }
}
