// The texts of several engines: every page gets ready, stands inside of the screen and does not touch what belongs to others; the golden
// words are those that differ; and nothing jumps when another text comes in
//   said                       the test
//   said DIRECTORY WIDTHxHEIGHT      and a page as a picture, without the orb
#include "../src/core/said.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TOP = 64, BOTTOM = 44 };
static int failed;
static struct said page, before;
static void *memory;

static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok" : "FAILED", what);
    failed |= !ok;
}

static int make(int w, int h, const struct said_row *row, int rows, float seconds, const struct said *old)      // returns the steps
{
    int steps = 1;
    free(memory);
    memory = malloc(said_size(w, h));                          // not one byte more, and full of rubbish
    memset(memory, 0xa5, said_size(w, h));
    said_begin(&page, memory, w, h, TOP, BOTTOM, row, rows, seconds, old);
    while (said_step(&page) && steps < 5000) steps++;
    return steps;
}

static const char *const texts[] = {
    "ไม่มีคำจำกัดความสากลมาชี้ว่าสิ่งของที่มีการผลิตขึ้นมาสิ่งไหนเป็นโบราณวัตถุ "
    "หน่วยงานด้านภาษีบางแห่งจะกำหนดให้สินค้าที่มีอายุเกินหนึ่งร้อยปีเป็นโบราณวัตถุ",
    "สวัสดีครับ", "",
    "ASUS Eee PC (2007) wwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwwww",
    "ญู ปี่ ฎุ ฐุ ฬิ" };

// Where letters are: x0, y0, x1, y1 on the screen
static bool box(int at[4])
{
    const struct plate *p = &page.plate;
    at[0] = page.w, at[1] = page.h, at[2] = at[3] = -1;
    for (int y = 0; y < p->h; y++)
        for (int x = 0; x < p->w; x++) {
            if (!(p->px[y * p->w + x] >> 8 & 63)) continue;
            if (x < at[0]) at[0] = x;
            if (x > at[2]) at[2] = x;
            if (y + p->y < at[1]) at[1] = y + p->y;
            at[3] = y + p->y;
        }
    return at[2] >= 0;
}

static bool gap(int w)                                         // nothing stands between the names and the texts
{
    const int text = page.left + page.column, wide = page.em / 6;
    bool clear = true;
    for (int y = 0; y < page.plate.h && page.column; y++)
        for (int x = text - page.em * 3 / 10; x < text - page.em * 3 / 10 + wide; x++) clear &= !(page.plate.px[y * w + x] >> 8 & 63);
    return clear;
}

static void test_places(void)
{
    static const int screens[][2] = { { 640, 400 }, { 800, 480 }, { 1024, 768 }, { 1280, 720 }, { 1920, 1080 }, { 1920, 1200 },
                                      { 1080, 1920 }, { 720, 1280 }, { 640, 1200 } };
    char *endless = malloc(20001);
    for (int i = 0; i < 20001; i++) endless[i] = "ที่นี่ "[i % 19];
    endless[20000 - 20000 % 19] = 0;
    bool ready = true, inside = true, apart = true, large = true, dark = true, seen = true, clear = true;
    int pages = 0, steps = 0;
    for (size_t s = 0; s < sizeof screens / sizeof *screens; s++)
        for (int k = 0; k < 40; k++, pages++) {
            const int w = screens[s][0], h = screens[s][1], rows = 1 + k % 4;
            struct said_row row[4];
            for (int i = 0; i < 4; i++)
                row[i] = (struct said_row){ i % 3 ? "GPU" : "Pi large", k % 5 ? "2.9 s" : NULL,
                                            k == 39 || k == 13 ? endless : texts[(k / 4 + i * (k % 3)) % 5],
                                            (enum said_state)(k < 12 ? SAID_DONE : (k + i) % 3), k * 31 % 1100 - 50 };
            int n = make(w, h, row, rows, (float)(k % 7) * 3, NULL), at[4];
            steps = n > steps ? n : steps;
            ready &= n < 1000 && !said_step(&page);
            const int side = w < h ? w : h, up = page.row[0].y - (w > h ? 109 : 204) * page.em / 100;     // the block begins there
            large &= page.em * 40 >= side;
            seen &= page.em == side * 30 / 1000 || up >= h * 44 / 100 - BOTTOM - side * 23 / 1000 - 3;
            // Only names and notes may reach a little below the last line
            if (box(at)) inside &= at[0] >= 3 && at[2] < w - 3 && at[1] >= TOP - page.em / 3 && at[3] < h - BOTTOM;
            clear &= gap(w);
            for (int i = 1; i < rows; i++)
                apart &= page.row[i].y - page.row[i - 1].y >= (page.row[i - 1].lines * 15 + 4) * page.em / 10 - 2;
            for (int i = 0; i < page.plate.w * page.plate.h; i++) {
                unsigned v = page.plate.px[i];
                dark &= (v & 255) + 1 >= ((v >> 8 & 63) * 65 + 8) >> 4;
            }
        }
    static char full[3 * SAID_LETTERS + 4];                    // the longest text there is, without a space, and one letter more
    for (int i = 0; i < 3 * SAID_LETTERS + 3; i++) full[i] = "ก"[i % 3];
    bool dots[2];
    for (int k = 0; k < 2; k++) {
        const struct said_row row = { "Pi", "", full + 6 * k, SAID_DONE, 0 };
        make(1920, 1080, &row, 1, 0, NULL);
        dots[k] = false;
        for (int i = 0; i < page.plate.w * page.plate.h; i++) dots[k] |= page.plate.px[i] >> 14 == 3 && page.plate.px[i] >> 8 & 63;
    }
    check(dots[0] && !dots[1], "a text that is too long ends with three dots");
    bool ends = true;
    for (int w = 1; w < 200; w += 21)                          // whoever asks for that, it does no harm
        for (int h = 1; h < 200; h += 33) {
            const struct said_row row[4] = { { "Pi", "2.9 s", endless, SAID_DONE, 0 }, { "GPU", NULL, full, SAID_DONE, 0 },
                                             { "ANE", "", full, SAID_DONE, 0 }, { "", "", NULL, SAID_WAITS, 500 } };
            ends &= make(w, h, row, 4, 3, NULL) < 5000;
            uint32_t *to = malloc((size_t)(w * h) * 4);
            memset(to, 0, (size_t)(w * h) * 4);
            said_draw(&page, to, (size_t)w * 4, w, 0, h, 200);
            free(to);
        }
    check(ends, "small screens, and odd ones");
    free(endless);
    printf("%d pages, at most %d steps\n", pages, steps);
    check(ready, "every page gets ready");
    check(inside, "it stands inside of the screen, and leaves alone what belongs to others");
    check(apart, "the texts have room between them");
    check(clear, "no name and no note touches a text");
    check(large, "the letters are at least 1/40 of the screen's height");
    check(seen, "larger letters than the smallest leave the upper part of the picture free");
    const struct said_row one = { "Pi", "1 s", texts[1], SAID_DONE, 0 };
    make(1920, 1080, &one, 1, 0, NULL);
    const int wide = page.em;
    make(1080, 1920, &one, 1, 0, NULL);
    check(wide == 64 && page.em == 64, "a short text has large letters");
    check(dark, "it is dark under all letters");
    make(1280, 720, NULL, 0, 0, NULL);
    uint32_t px[64] = { 0x123456 };
    said_draw(&page, px, 256, 64, 0, 1, 256);
    check(px[0] == 0x123456, "a page without rows changes nothing");
    bool empty = true;
    for (int side = 0; side < 70; side += side < 3 ? 1 : 11) {
        const struct said_row one = { "Pi", "1.0 s", "\u0e01", SAID_DONE, 0 };
        for (int k = 0; k < 2; k++) {
            const int w = k ? 640 : side, h = k ? side : 640;
            void *place = malloc(said_size(w, h));
            said_begin(&page, place, w, h, 9, 9, &one, 1, 3, NULL);
            int steps = 0;
            while (said_step(&page) && steps < 1000) steps++;
            empty &= steps < 1000 && (side >= 64) == (page.rows == 1) && page.em >= 8 && page.left >= 0;
            said_draw(&page, px, 4, 1, 0, 1, 256);
            empty &= page.rows || px[0] == 0x123456;
            free(place);
        }
    }
    check(empty, "nor does one on a screen that is too small for it, or that is none");
    void *place = malloc(said_size(640, 480));
    said_begin(&page, place, 640, 480, 9, 9, NULL, 0, 3, NULL);
    check(!page.rows && page.em >= 8 && page.left > 0 && page.left + page.column < 640,
          "a page without texts has a size and a place as well");
    free(place);
}

// Texts as they should come out: [golden words], and | where there is less than the others have
static void differ(const char *what, const char *a, const char *b, const char *c, const char *d)
{
    const char *all[4] = { a, b, c, d };
    static char plain[4][1000];
    static bool gold[4][SAID_LETTERS + 1], less[4][SAID_LETTERS + 1];
    struct said_row row[4];
    struct thai t[SAID_LETTERS + 1];
    int rows = 0, wrong = 0;
    memset(gold, 0, sizeof gold), memset(less, 0, sizeof less);
    for (; rows < 4 && all[rows]; rows++) {
        size_t n = 0;
        bool on = false;
        for (const char *k = all[rows]; *k; k++) {
            if (*k == '[' || *k == ']' || *k == '|') {
                int at = thai_read(t, SAID_LETTERS + 1, plain[rows], n);
                if (*k == '|') less[rows][at] = true;
                else on = *k == '[';
                for (int i = at; i <= SAID_LETTERS; i++) gold[rows][i] = on;
            } else {
                plain[rows][n++] = *k;
            }
        }
        plain[rows][n] = 0;
        row[rows] = (struct said_row){ "Pi", "1 s", plain[rows], SAID_DONE, 0 };
    }
    make(1920, 1080, row, rows, 0, NULL);
    for (int r = 0; r < rows; r++)
        for (int i = 0; i <= page.row[r].n; i++) {
            bool golden = i < page.row[r].n && page.row[r].text[i].tone == 1, fewer = 2 * page.row[r].more[i] > rows - 1;
            if ((golden == gold[r][i] || thai_code(&page.row[r].text[i]) == ' ') && fewer == less[r][i]) continue;
            if (!wrong++) printf("text %d, letter %d: golden %d, less %d\n", r + 1, i + 1, golden, fewer);
        }
    check(!wrong, what);
}

static void test_differences(void)
{
    differ("the same but for spaces, commas and capitals: no gold", "วันนี้อากาศดีมาก Hello", "วันนี้ อากาศดีมาก, hello", NULL, NULL);
    differ("two texts: both are golden where they differ", "สินค้าที่มีอายุเกิน[หนึ่งร้อย]ปี", "สินค้าที่มีอายุเกิน [100] ปี", NULL, NULL);
    differ("three: only the one that is alone", "สินค้าที่มีอายุเกินหนึ่งร้อยปี", "สินค้าที่มีอายุเกิน [100] ปี",
           "สินค้าที่มีอายุเกินหนึ่งร้อยปี", NULL);
    differ("four, two against two: all", "ราคา [50] บาท", "ราคา [50] บาท", "ราคา [ห้าสิบ] บาท", "ราคา [ห้าสิบ] บาท");
    differ("a tone mark is a difference too", "เขาไป[ไก่]", "เขาไป[ไก้]", NULL, NULL);
    differ("over a vowel as well, between words of one letter", "ที่ [นี่] ที่", "ที่ [นี้] ที่", NULL, NULL);
    differ("and so is a sign below", "เขา [ดุ] มาก", "เขา [ดู] มาก", NULL, NULL);
    differ("a word that one engine has not", "สายการบินอีกแห่งหนึ่ง", "สายการบิน|แห่งหนึ่ง", "สายการบินอีกแห่งหนึ่ง", NULL);
    differ("at the beginning and at the end", "|อากาศดี|", "วันนี้อากาศดีมาก", "วันนี้อากาศดีมาก", NULL);
    differ("an empty text", "|", "วันนี้อากาศดี", "วันนี้อากาศดี", NULL);
    differ("one alone has nobody to compare with", "วันนี้อากาศดี", NULL, NULL, NULL);
    const struct said_row row[3] = { { "Pi", "", "เขา ดุ มาก", SAID_DONE, 0 }, { "GPU", "", "เขา ดู มาก", SAID_DONE, 0 },
                                     { "ANE", "", "เขา ดู มาก", SAID_WAITS, 900 } };
    make(1280, 720, row, 3, 0, NULL);
    check(page.row[0].text[4].tone == 1 && page.row[1].text[4].tone == 1, "a text that is not ready counts for nobody");

    const char *const whole = "สายการบินอีกแห่งหนึ่ง", *const less = "สายการบินแห่งหนึ่ง";
    const struct said_row three[3] = { { "", "", whole, SAID_DONE, 0 }, { "", "", less, SAID_DONE, 0 }, { "", "", whole, SAID_DONE, 0 } };
    make(1280, 720, three, 3, 0, NULL);
    bool ok = true;
    for (int r = 0; r < 3; r++) {
        const struct said_text *t = &page.row[r];
        const int gap = page.left + page.column + t->text[8].x * page.em / THAI_EM;        // of the letter after the gap
        long golden = 0;
        for (int y = t->y - page.em; y < t->y + page.em / 3; y++)
            for (int x = 0; x < 1280; x++) {
                const unsigned v = page.plate.px[(y - page.plate.y) * 1280 + x];
                if (v >> 14 == 1 && v >> 8 & 63) golden += r == 1 && abs(x - gap) < page.em / 8 ? 1 : 1000000;
            }
        ok &= r == 1 ? golden > page.em / 2 && golden < 1000000 : golden == 0;
    }
    check(ok, "a golden bar stands where words are missing, and nowhere else");
    int before = 0, all = 0;                                   // at the left edge, far from all letters
    for (int y = 0; y < page.plate.h; y++) {
        const int dark = page.plate.px[y * 1280] & 255;
        all += dark < before || dark > before + 4;
        before = dark;
    }
    check(!all && !(page.plate.px[0] & 255) && before > 130 && before < 170, "the picture gets darker towards the texts, without an edge");
}

// As it goes on a Pi: at first there are only bars, and nobody knows how long anything takes. Then one text after the other comes
static const char *const words[2] = {
    "เฉพาะการกลายพันธุ์ในเซลล์ถ่ายทอดสารพันธุกรรมเท่านั้นที่จะสามารถถ่ายทอดไปยังบุตรหลานได้"
    "ในขณะที่การกลายพันธุ์ที่อื่นอาจทำให้เกิดเซลล์ตายหรือกลายเป็นเซลล์มะเร็ง",
    "เฉพาะการกลายพันธุ์ในเซลล์ ถ่ายทอดสารพันธุกรรมเท่านั้น ที่จะสามารถถ่ายทอดไปยังบุตรหลานได้ "
    "ในขณะที่การกลายพันธุ์ที่อื่น อาจทำให้เกิดเซลล์ตายหรือกลายเป็นเซลล์มะเร็ง" };

static bool same_place(const struct said *old)                 // of all texts that were there, and of what waited
{
    bool same = page.em == old->em && page.left + page.column == old->left + old->column;
    for (int i = 0; i < page.rows; i++) {
        const struct said_text *t = &page.row[i], *o = &old->row[i];
        same &= t->y == o->y && (!o->n || !memcmp(t->begin, o->begin, sizeof t->begin));
    }
    return same;
}

static bool ends_well(const struct said_text *t)               // the last line is not a single word
{
    int widest = 1, last = 0;
    for (int l = 0; l < SAID_LINES && t->begin[l] < t->n; l++) {
        last = thai_width(t->text, t->begin[l], t->begin[l + 1]);
        widest = last > widest ? last : widest;
    }
    return last * 4 > widest;
}

static void test_order(void)
{
    static const int screens[3][2] = { { 1280, 720 }, { 1920, 1080 }, { 1080, 1920 } };
    bool still = true, clear = true, inside = true, whole = true;
    for (int k = 0; k < 6 * 3; k++) {
        const int w = screens[k % 3][0], h = screens[k % 3][1];
        struct said_row row[3] = { { "Pi", "", NULL, SAID_WAITS, 0 }, { "GPU", NULL, "", SAID_WAITS, 0 },
                                   { "ANE", "", NULL, SAID_WAITS, -1 } };
        make(w, h, row, 3, 8.4f, NULL);
        for (int i = 0; i < 3; i++) {
            const int r = (k / 3 + i * (k % 6 < 3 ? 1 : 2)) % 3;               // the order in which they come
            before = page;
            row[r] = (struct said_row){ row[r].name, i == 2 ? "no answer" : i ? "13.8 s" : "1.2 s",
                                        i < 2 ? words[(i + k) % 2] : "ครับ", SAID_DONE, 0 };
            make(w, h, row, 3, 8.4f, &before);
            still &= !i || (same_place(&before) && (i == 2 || page.left == before.left));
            clear &= gap(w);
            int at[4];
            inside &= box(at) && at[0] >= 3 && at[2] < w - 3;
            const struct said_text *t = &page.row[r];
            whole &= !page.column || thai_width(t->note, 0, t->notes) * page.em / 2000 <= page.column - page.em * 3 / 10;
        }
    }
    check(still, "what one reads does not move when a text comes that is a little longer, or a wider note");
    check(whole, "and that note can be read to its end");
    struct said_row far[4] = { { "Pi", "", texts[0], SAID_DONE, 0 }, { "GPU", "", NULL, SAID_WAITS, 0 },
                               { "ANE", "", NULL, SAID_WAITS, 0 }, { "", "", NULL, SAID_WAITS, 0 } };
    make(1280, 720, far, 4, 12, NULL);
    before = page;
    far[1] = (struct said_row){ "WWWWWWWWWWWWWWWWWWWWWWWW", "WWWWWWWWWWWWWWWWWWWWWWWW", words[0], SAID_DONE, 0 };
    make(1280, 720, far, 4, 12, &before);
    int at[4];
    clear &= gap(1280), inside &= box(at) && at[0] >= 3 && at[2] < 1277;
    make(1280, 720, far + 1, 1, 0, NULL);
    clear &= gap(1280);
    far[0].text = "ครับ", far[1] = far[2];                    // one word, and then endless texts
    make(1280, 720, far, 4, 0, NULL);
    before = page;
    static char endless[3 * SAID_LETTERS + 1];
    for (int i = 0; i < 3 * SAID_LETTERS; i++) endless[i] = "ก"[i % 3];
    for (int i = 1; i < 4; i++) far[i].text = endless, far[i].state = SAID_DONE;
    make(1280, 720, far, 4, 0, &before);
    inside &= box(at) && at[1] >= TOP - page.em / 3;
    check(page.em < before.em, "texts for which there is no room get smaller letters");
    check(clear, "no name and no note touches a text, however long it is");
    check(inside, "and nothing leaves the screen");

    // Texts of all lengths, and then one that is a little different
    static const char *const start[2][2] = { { "เฉพาะการกลายพันธุ์ในเซลล์", "เฉพาะ การกลายพันธุ์ ในเซลล์ " },
                                             { "เฉพาะการกลายพันธุ์ในเซลล์", "เฉพาะกานกายพันในเซลล์" } };
    static const char *const rest = "ถ่ายทอดสารพันธุกรรมเท่านั้นที่จะสามารถถ่ายทอดไปยังบุตรหลานได้"
                                    "ในขณะที่การกลายพันธุ์ที่อื่นอาจทำให้เกิดเซลล์ตายหรือกลายเป็นเซลล์มะเร็ง";
    char some[2][600];
    int moved = 0, bad = 0, lengths = 0, breaks = 0, same = 0, within = 0;
    static const int wide[3] = { 1280, 1920, 1080 }, high[3] = { 720, 1080, 1920 };
    for (int kind = 0; kind < 6; kind++)
        for (int n = 1; n <= (int)strlen(rest) / 3; n++, lengths++) {
            const int pair = kind % 2, w = wide[kind / 2], h = high[kind / 2];
            for (int k = 0; k < 2; k++) snprintf(some[k], sizeof some[k], "%s%.*s", start[pair][k], 3 * n, rest);
            struct said_row two[2] = { { "Pi", "2 s", some[0], SAID_DONE, 0 }, { "GPU", "", NULL, SAID_WAITS, 0 } };
            said_begin(&page, memory, w, h, TOP, BOTTOM, two, 2, 0, NULL);
            before = page;
            two[1] = (struct said_row){ "GPU", "3 s", some[1], SAID_DONE, 0 };
            said_begin(&page, memory, w, h, TOP, BOTTOM, two, 2, 0, &before);
            const struct said_text *a = &page.row[0], *b = &page.row[1];
            moved += !same_place(&before), bad += !ends_well(a) + !ends_well(b);
            for (int l = 1; l < SAID_LINES && a->begin[l] < a->n && b->begin[l] < b->n; l++) {
                const struct thai *u = &a->text[a->begin[l]], *v = &b->text[b->begin[l]];
                within += (u->cut < THAI_WORD) + (v->cut < THAI_WORD);
                if (pair) breaks++, same += u[0].letter == v[0].letter && u[1].letter == v[1].letter && u[2].letter == v[2].letter;
            }
        }
    printf("%d lengths: %d times the first text had to move, %d last lines with a single word; %d breaks, %d the same, %d not sure\n",
           lengths, moved, bad, breaks, same, within);
    check(moved * 40 < lengths, "a text that is a little longer finds its room, nearly always");
    check(!bad, "no last line is a single word");
    check(breaks > 50 && same * 10 > breaks * 9, "nearly all lines of both begin with the same word");
    // A sentence whose lines would be more equal if one of them began within a word
    const struct said_row one = { "Pi", "2.9 s",
                                  "โมซาซอรัสคือสุดยอดสัตว์นักล่าแห่งยุค มันจึงไม่หวาดเกรงสิ่งใดนอกจากโมซาซอร์ตัวอื่น", SAID_DONE, 0 };
    make(1080, 1920, &one, 1, 0, NULL);
    for (int l = 1; l < page.row[0].lines; l++) within += page.row[0].text[page.row[0].begin[l]].cut < THAI_WORD;
    check(page.row[0].lines > 1 && !within, "and never where no word begins");
}

static double light(double r, double g, double b)               // what the eye takes a colour for
{
    const double c[3] = { r / 255, g / 255, b / 255 }, much[3] = { 0.2126, 0.7152, 0.0722 };
    double sum = 0.05;
    for (int i = 0; i < 3; i++) sum += much[i] * (c[i] <= 0.04045 ? c[i] / 12.92 : pow((c[i] + 0.055) / 1.055, 2.4));
    return sum;
}

// Letters have to stand out from what is right beside them, also if the picture under them is pure white: the worst that the orb can do
static void test_contrast(void)
{
    static const struct said_row row[4] = {
        { "Pi", "2.9 s", "สายการบินอีกแห่งหนึ่งชนเข้ากับกำแพงจนทำให้มีผู้เสียชีวิต", SAID_DONE, 0 },
        { "ANE", "0.2 s", "สายการบินอีกแห่งหนึ่งวิ่งเลยกำแพงจนทำให้มีผู้เสียชีวิต", SAID_DONE, 0 },
        { "GPU", "no", "timeout", SAID_FAILED, 0 },
        { "GPU large", "1.1 s", "สายการบินอีกแห่งหนึ่งชนเข้ากับกำแพงจนทำให้มีผู้เสียชีวิต", SAID_DONE, 0 } };
    static const int screens[3][2] = { { 1280, 720 }, { 1920, 1080 }, { 1080, 1920 } }, enough[4] = { 45, 45, 30, 30 };      // tenths
    bool out = true, all = true;
    for (int k = 0; k < 3; k++) {
        const int w = screens[k][0], h = screens[k][1];
        make(w, h, row, 4, 6, NULL);
        long inside[4] = { 0 }, weak[4] = { 0 };
        const int by = page.em / 12;
        for (int y = by; y < page.plate.h - by; y++) for (int x = by; x < w - by; x++) {
            const uint16_t px = page.plate.px[y * w + x];
            const int tone = px >> 14;
            if ((px >> 8 & 63) < 60) continue;                                    // not the inside of a stroke
            int white = -1;
            for (int b = -by; b <= by; b += by) for (int a = -by; a <= by; a += by) {
                const uint16_t beside = page.plate.px[(y + b) * w + x + a];
                const int left = 255 * (256 - (beside & 255)) / 256;
                if (!(beside >> 8 & 63) && left > white) white = left;
            }
            if (white < 0) continue;
            const uint32_t c = page.plate.colour[tone];
            inside[tone]++;
            weak[tone] += light(c >> 16 & 255, c >> 8 & 255, c & 255) * 10 < light(white, white, white) * enough[tone];
        }
        for (int t = 0; t < 4; t++) out &= weak[t] * 100 <= inside[t], all &= inside[t] > 100;
    }
    check(all && out, "letters stand out from a white picture: texts 4.5 to 1, names and notes 3 to 1");
}

static void test_growing(void)                                 // an engine may show what it has while it is still writing
{
    static const int screens[3][2] = { { 1280, 720 }, { 1920, 1080 }, { 1080, 1920 } };
    static char some[600];
    const int whole = (int)strlen(words[0]) / 3;
    bool calm = true;
    for (int k = 0; k < 12; k++) {
        struct said_row row[2] = { { "Pi", "1 s", some, SAID_WAITS, 0 }, { "GPU", "", NULL, SAID_WAITS, 0 } };
        for (int n = 1 + k; n < whole + 20; n += 20) {
            snprintf(some, sizeof some, "%.*s", 3 * (n < whole ? n : whole), words[0]);
            if (n >= whole) row[0].state = SAID_DONE;
            before = page;
            said_begin(&page, memory, screens[k % 3][0], screens[k % 3][1], TOP, BOTTOM, row, k % 2 + 1, 16, n < 20 ? NULL : &before);
            if (n < 20) continue;
            // Only the last word may still go to another line: it was not complete
            for (int l = 1; l < SAID_LINES && before.row[0].begin[l] + 12 < before.row[0].n; l++)
                calm &= page.row[0].begin[l] == before.row[0].begin[l];
            calm &= page.em == before.em && page.left == before.left && page.row[0].y == before.row[0].y;
        }
    }
    check(calm, "a text that grows stays where it is, and so do its lines");
    // Sentences of all lengths, spoken quickly and slowly, alone or beside others that come later: nobody knows how long a text will be
    static const int all[6][2] = { { 1280, 720 }, { 640, 400 }, { 1920, 1080 }, { 1920, 1200 }, { 1080, 1920 }, { 800, 600 } };
    int lines = 0, over = 0, sideways = 0;
    for (int k = 0; k < 6 * 3 * 4; k++) {
        const int w = all[k % 6][0], h = all[k % 6][1], margin = (w < h ? w : h) * 45 / 1000;
        for (int n = 10; n <= whole; n += 7) {
            struct said_row row[3] = { { "Pi", "1 s", some, SAID_WAITS, 0 }, { "GPU", "", NULL, SAID_WAITS, 0 }, { "ANE", "", NULL, SAID_WAITS, 0 } };
            for (int m = 1; ; m = m + 9 < n ? m + 9 : n) {
                snprintf(some, sizeof some, "%.*s", 3 * m, words[k / 18 % 2]);
                if (m == n) row[0].state = SAID_DONE;
                if (m > n / 2) row[1] = (struct said_row){ "GPU", "0.4 s", words[1 - k / 18 % 2], SAID_DONE, 0 };
                before = page;
                said_begin(&page, memory, w, h, TOP, BOTTOM, row, k / 6 % 3 + 1, (float)n / (8 + 5 * (float)(k / 18)), m > 1 ? &before : NULL);
                sideways += m > 1 && page.em == before.em && page.left + page.column != before.left + before.column;
                for (int r = 0; r < page.rows; r++) {
                    const struct said_text *t = &page.row[r];
                    for (int l = 0; l < t->lines && t->begin[l] < t->n; l++, lines++)
                        over += page.left + page.column + thai_width(t->text, t->begin[l], t->begin[l + 1]) * page.em / THAI_EM > w - margin;
                }
                if (m == n) break;
            }
        }
    }
    printf("%d lines: %d too far to the right, %d times a text moved sideways\n", lines, over, sideways);
    check(lines > 10000 && !over, "and no line of it leaves the screen, however long it gets");
    check(!sideways, "nor does it move sideways");
    const struct said_row two[2] = { { "GPU", "1 s", "ครับ", SAID_DONE, 0 }, { "Pi", "", words[0], SAID_WAITS, 0 } };
    said_begin(&page, memory, 1280, 720, TOP, BOTTOM, two, 2, 0, NULL);
    check(page.row[1].begin[page.row[1].lines] == page.row[1].n, "it has all of its lines, also when the others are short");
}

static void test_calm(void)
{
    static const char *const one = "ขากรรไกรที่ยาวของมันเต็มไปด้วยฟันแหลมคมดุจใบมีดมากกว่าเจ็ดสิบซี่ พร้อมด้วยฟันชุดพิเศษที่อยู่บนเพดานปาก",
                      *const two = "ขากรรไกรที่ยาวของมันเต็มไปด้วยฟันแหลมคม ดุจใบมีดมากกว่า 70 ซี่ พร้อมด้วยฟันชุดพิเศษที่อยู่บนเพดานปาก";
    struct said_row row[3] = { { "Pi", "", NULL, SAID_WAITS, 100 }, { "ANE", "0.2 s", one, SAID_DONE, 0 },
                               { "GPU", "", NULL, SAID_WAITS, -1 } };
    bool calm = true;
    make(1280, 720, row, 3, 9.5f, NULL);
    for (int k = 0; k < 3; k++) {
        before = page;
        if (k == 0) row[0].part = 700;
        if (k == 1) row[2] = (struct said_row){ "GPU", "0.4 s", two, SAID_DONE, 0 };
        if (k == 2) row[0] = (struct said_row){ "Pi", "3.1 s", one, SAID_DONE, 0 };
        make(1280, 720, row, 3, 9.5f, &before);
        calm &= page.em == before.em && page.left == before.left && page.column == before.column;
        for (int i = 0; i < 3; i++) calm &= page.row[i].y == before.row[i].y;
    }
    check(calm, "nothing moves while the texts come in");
    make(1280, 720, row, 3, 0, NULL);
    before = page;
    row[0].text = texts[0];
    make(1920, 1080, row, 3, 0, &before);
    check(page.em != before.em, "on another screen it begins anew");

    make(1280, 720, row, 3, 0, NULL);                          // row 0 has its text: nothing to move there
    struct said_row bar[2] = { { "Pi", "", NULL, SAID_WAITS, 250 }, { "GPU", "", texts[0], SAID_DONE, 0 } };
    bool same = true;
    static uint16_t moved[1280 * 720];
    for (int to = -100; to < 1200; to += 90) {
        bar[0].part = 250;
        make(1280, 720, bar, 2, 0, NULL);
        for (int i = 0; i < page.plate.w * page.plate.h; i++) moved[i] = page.plate.px[i] & 255;
        for (int r = -1; r < 6; r++) said_part(&page, r, to);
        for (int i = 0; i < page.plate.w * page.plate.h; i++) {
            same &= moved[i] == (page.plate.px[i] & 255);      // the dark around it stays
            moved[i] = page.plate.px[i] >> 8;
        }
        bar[0].part = to;
        make(1280, 720, bar, 2, 0, NULL);
        for (int i = 0; i < page.plate.w * page.plate.h; i++) same &= moved[i] == page.plate.px[i] >> 8;
        const int line = (page.row[0].y - page.em * 3 / 10 + 1 - page.plate.y) * 1280, long_ = page.em * 6;
        int blue = 0;
        for (int x = page.left + page.column; x < 1280; x++) blue += moved[line + x] == (2 << 6 | 63);
        same &= abs(blue - (to < 0 ? 0 : to > 1000 ? 1000 : to) * long_ / 1000) <= 1;
    }
    check(same, "a bar has the right length, and moves on a page that is ready");

    static const char part[] = "สายการบินอีกแห่งหนึ่งชนเข้า";     // of a text that will need more lines: they stay empty until then
    struct said_row grows[2] = { { "GPU", "", part, SAID_WAITS, 500 }, { "Pi", "", texts[0], SAID_DONE, 0 } };
    bool empty = true, dots = false;
    for (float seconds = 0; seconds < 40; seconds += 7) {
        make(1280, 720, grows, 2, seconds, NULL);
        const struct said_text *r = &page.row[0];
        int last = 0;
        while (r->begin[last + 1] < r->n) last++;
        const int line = r->y + last * page.em * 3 / 2, right = thai_width(r->text, r->begin[last], r->n) * page.em / THAI_EM;
        for (int y = line - page.em; y < page.row[1].y - page.em * 14 / 10; y++)
            for (int x = page.left + page.column; x < 1280; x++) {
                const unsigned v = page.plate.px[(y - page.plate.y) * 1280 + x], cover = v >> 8 & 63;
                if (y > line + page.em * 45 / 100) empty &= !cover;
                else dots |= cover && v >> 14 == 3 && x > page.left + page.column + right;
            }
    }
    check(empty && dots, "a text that is not complete ends with three dots, and nothing is below them");
}

int main(int argc, char **argv)
{
    test_places();
    test_differences();
    test_order();
    test_growing();
    test_contrast();
    test_calm();
    int w, h;
    if (argc > 2 && sscanf(argv[2], "%dx%d", &w, &h) == 2) {
        struct said_row row[3] = { { "Pi", "2.9 s", texts[0], SAID_DONE, 0 }, { "GPU", "", NULL, SAID_WAITS, 400 },
                                   { "ANE", "no answer", "timeout", SAID_FAILED, 0 } };
        char name[1000];
        snprintf(name, sizeof name, "%s/said.ppm", argv[1]);
        FILE *f = fopen(name, "wb");
        uint32_t *px = calloc((size_t)(w * h), 4);
        make(w, h, row, 3, 0, NULL);
        for (int i = 0; i < w * h; i++) px[i] = 0x16233c;
        said_draw(&page, px, (size_t)w * 4, w, 0, h, 256);
        fprintf(f, "P6 %d %d 255\n", w, h);
        for (int i = 0; i < w * h; i++) fputc(px[i] >> 16 & 255, f), fputc(px[i] >> 8 & 255, f), fputc(px[i] & 255, f);
        fclose(f);
        free(px);
    }
    free(memory);
    return failed;
}
