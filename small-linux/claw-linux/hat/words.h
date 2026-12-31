// The large words of the page Flow, over the orb: as in claw-pi (draw_flow in ../../../bare-metal/claw-pi/src/claw.cpp), with the letters of Flow OS (thai.h).
// talk writes them into a file, a line each, and a line with a dot when all of it is there:
//     N1text        a small note above      A0text        the question, or what is going on      L1text        large: the answer, or what somebody says
// The number is the colour: 0 blue, 1 cream, 2 grey, 3 yellow
#pragma once
#include "../src/arrow.h"
#include "thai.h"
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { WORDS_LETTERS = 2000, WORDS_LINES = 6, WORDS_ROWS = 16, WORDS_BYTES = 8192 };
struct words {
    struct plate p; int high, text; void *work;                // text: so wide are the rows of the page Debug
    struct thai letter[WORDS_LETTERS + 1]; int begin[WORDS_LINES + 1];
    char is[WORDS_BYTES];                                      // what stands on the plate
};

static struct words *words_start(int w, int h)                 // the monitor. NULL: no memory
{
    struct words *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->high = h, s->p = (struct plate){ .x = w * 6 / 100, .y = h * 45 / 100, .colour = { 0x8fd3ff, 0xfff3d6, 0xe0e0e0, 0xffd75f } };
    s->p.w = w - 2 * s->p.x, s->p.h = h - s->p.y;
    const size_t ink = thai_work(50 * h / 720), halo = thai_halo_work(s->p.w, WORDS_ROWS, 14 * h / 720);
    s->p.px = calloc((size_t)s->p.w * (size_t)s->p.h, sizeof *s->p.px), s->work = aligned_alloc(64, ((ink > halo ? ink : halo) + 63) / 64 * 64);
    return s->p.px && s->work ? s : NULL;
}
static int words_lines(struct words *s, const char *t, size_t n, int size, int tone, int most)
{
    const int letters = thai_read(s->letter, WORDS_LETTERS, t, n);
    for (int i = 0; i < letters; i++) s->letter[i].tone = (uint8_t)(tone & 3);
    const int lines = letters ? thai_lines(s->letter, letters, s->p.w * THAI_EM / size, s->begin, WORDS_LINES) : 0;
    return lines < most ? lines : most;
}
static void words_put(struct words *s, int n, int size, int base)                       // the last of so many lines stands at "base"
{
    for (int i = 0; i < n; i++) {
        const int a = s->begin[i], e = s->begin[i + 1];
        thai_ink(&s->p, s->work, size, (s->p.w - thai_width(s->letter, a, e) * size / THAI_EM) * 128, (base - (n - 1 - i) * (size * 145 / 100)) * 256, s->letter, a, e);
    }
}
static bool words_look(struct words *s, const char *file)      // true: there is something new on the plate
{
    static char now[WORDS_BYTES];
    const int fd = open(file, O_RDONLY | O_CLOEXEC);
    const ssize_t n = fd < 0 ? -1 : read(fd, now, sizeof now - 1);
    if (fd >= 0) close(fd);
    if (n < 2 || memcmp(now + n - 2, ".\n", 2)) return false;  // talk is just writing it
    now[n] = 0;
    if (!strcmp(now, s->is)) return false;
    memcpy(s->is, now, (size_t)n + 1), memset(s->p.px, 0, (size_t)s->p.w * (size_t)s->p.h * sizeof *s->p.px);
    const char *part[3] = { "", "", "" }; size_t len[3] = { 0 }; int tone[3] = { 0 };   // large, above, note
    for (const char *l = s->is, *e; (e = strchr(l, '\n')); l = e + 1) {
        const char *which = strchr("LAN", *l);
        if (*l && which && e - l > 2) part[which - "LAN"] = l + 2, len[which - "LAN"] = (size_t)(e - l - 2), tone[which - "LAN"] = l[1] - '0';
    }
    static const int sizes[] = { 50, 42, 35, 28 };             // up to three lines, longer ones smaller. The smallest may have six
    int base = s->high * 90 / 100 - s->p.y, size = 0, lines = 0;
    for (int i = 0; i < 4; i++) if ((lines = words_lines(s, part[0], len[0], size = sizes[i] * s->high / 720, tone[0], WORDS_LINES)) <= 3) break;
    words_put(s, lines, size, base);
    base -= (lines > 0 ? lines - 1 : 0) * (size * 145 / 100) + size * 14 / 10, size = 30 * s->high / 720;
    if (len[1] && (lines = words_lines(s, part[1], len[1], size, tone[1], 2))) words_put(s, lines, size, base), base -= lines * (size * 145 / 100);
    size = 20 * s->high / 720;
    if (len[2] && words_lines(s, part[2], len[2], size, tone[2], 1)) words_put(s, 1, size, base);
    for (int y = 0; y < s->p.h; y += WORDS_ROWS) thai_halo(&s->p, s->work, 14 * s->high / 720, 160, y, y + WORDS_ROWS < s->p.h ? y + WORDS_ROWS : s->p.h);
    return true;
}

// ---- the page Debug: rows, each "TIME<tab>WHAT<tab>NUMBER TEXT", the number is the colour of the text. At the end a line with a dot, as above
enum { ROW_SIZE = 19, ROW_MOST = 3 };                          // of 720 rows of the monitor; a text has so many lines at most
static struct words *rows_start(int w, int h, int text)
{
    struct words *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->high = h, s->text = text, s->p = (struct plate){ .w = w, .h = h, .colour = { 0x8fd3ff, 0xfff3d6, 0xa0a0a0, 0xffd75f } };
    s->p.px = calloc((size_t)w * (size_t)h, sizeof *s->p.px), s->work = aligned_alloc(64, (thai_work(ROW_SIZE * h / 720) + 63) / 64 * 64);
    return s->p.px && s->work ? s : NULL;
}
static int rows_put(struct words *s, const char *t, size_t n, int tone, int x, int y, int w, int most)      // how many lines it took
{
    const int size = ROW_SIZE * s->high / 720, letters = thai_read(s->letter, WORDS_LETTERS, t, n), step = size * 145 / 100;
    for (int i = 0; i < letters; i++) s->letter[i].tone = (uint8_t)(tone & 3);
    int lines = letters ? thai_lines(s->letter, letters, w * THAI_EM / size, s->begin, WORDS_LINES) : 0, i = 0;
    for (; i < lines && i < most && y + i * step < s->p.h - size / 2; i++) thai_ink(&s->p, s->work, size, x * 256, (y + i * step) * 256, s->letter, s->begin[i], s->begin[i + 1]);
    return i;
}
static bool rows_look(struct words *s, const char *file)       // true: there is something new on the plate
{
    static char now[WORDS_BYTES];
    const int fd = open(file, O_RDONLY | O_CLOEXEC);
    const ssize_t n = fd < 0 ? -1 : read(fd, now, sizeof now - 1);
    if (fd >= 0) close(fd);
    if (n < 2 || memcmp(now + n - 2, ".\n", 2)) return false;
    now[n] = 0;
    if (!strcmp(now, s->is)) return false;
    memcpy(s->is, now, (size_t)n + 1), memset(s->p.px, 0, (size_t)s->p.w * (size_t)s->p.h * sizeof *s->p.px);
    const int w = s->text, size = ROW_SIZE * s->high / 720, step = size * 145 / 100; int y = size * 2;
    for (const char *l = s->is, *e; (e = strchr(l, '\n')) && y < s->p.h; l = e + 1) {
        const char *a = memchr(l, '\t', (size_t)(e - l)), *c = a ? memchr(a + 1, '\t', (size_t)(e - a - 1)) : NULL;
        if (!c || e - c < 2) continue;
        rows_put(s, l, (size_t)(a - l), 2, w * 2 / 100, y, w / 8, 1), rows_put(s, a + 1, (size_t)(c - a - 1), 0, w * 11 / 100, y, w / 8, 1);
        const int lines = rows_put(s, c + 2, (size_t)(e - c - 2), c[1] - '0', w * 21 / 100, y, w - w * 23 / 100, ROW_MOST);
        y += (lines ? lines : 1) * step + step / 5;
    }
    for (int i = 0; i < MENU_ITEMS; i++) rows_put(s, menu[i].name, strlen(menu[i].name), menu[i].page == 'D' ? 3 : 0, w + 36, s->high * (MENU_AT + i * MENU_STEP + MENU_STEP * 2 / 3) / 720, s->p.w - w - 36, 1);
    return true;
}
static void words_over(const struct words *s, uint32_t *picture, int w) { thai_draw(&s->p, picture + (size_t)s->p.y * w, (size_t)w * 4, w, s->p.y, s->p.y + s->p.h, 256); }
