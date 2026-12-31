// Thai and English letters: any bytes do no harm, everything stands where it belongs, lines break between words, and the rows of a
// picture can come in any pieces. Whether the letters look like those of the font, all of them, is the matter of thai-judge.py.
//   thai               the test
//   thai DIRECTORY     and texts for fuzz-thai.c to begin with
#include "../src/core/thai.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST = 400, BACK = 0x406080, EMPTY = 0x7e7e7e7e };
static int failed;

static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok" : "FAILED", what);
    failed |= !ok;
}

static struct thai t[MOST];
static int read_all(const char *text) { return thai_read(t, MOST, text, strlen(text)); }

// ---- bytes

static bool same_letters(const char *a, const char *b)
{
    static struct thai u[MOST];
    int n = thai_read(u, MOST, a, strlen(a)), m = read_all(b);
    for (int i = 0; i < n && n == m; i++)
        if (u[i].letter != t[i].letter || memcmp(u[i].above, t[i].above, 2) || u[i].below != t[i].below || u[i].x != t[i].x)
            return false;
    return n == m;
}

static void test_bytes(void)
{
    check(same_letters("น้ำ", "นํ้า") && same_letters("น้ำ", "น้ํา"), "sara am, in all three ways that it is written");
    check(same_letters("ที่นี้ปุ้", "ท่ีน้ีปุ้"), "a tone mark stands on top of a vowel, in whatever order they come");
    check(read_all("้ก") == 2 && thai_code(&t[0]) == 0x25cc && t[0].above[0], "a sign at the beginning gets a circle");
    check(read_all("ก ี") == 3 && thai_code(&t[2]) == 0x25cc && t[2].above[0], "and one after a space");
    check(read_all("กี้้") == 2 && t[0].above[1] && thai_code(&t[1]) == 0x25cc && read_all("กุุ") == 2,
          "no letter has more than two above and one below");
    check(read_all("เ้ d์") == 4 && thai_code(&t[1]) == 0x25cc && t[3].above[0] && thai_code(&t[3]) == 'd',
          "English letters carry signs, sara e does not");
    check(same_letters("a b", "  a \t\r\n b") && read_all("a b ") == 4 && thai_width(t, 0, 4) == thai_width(t, 0, 3), "spaces");
    check(same_letters("ab", "a\u200d\ufeff\u0301\u00ad\x7f" "b") && read_all("กข") == 2 && t[1].cut != THAI_SPACE
          && read_all("ก\u200bข") == 2 && t[1].cut == THAI_SPACE, "characters that nobody sees; a line may break at a space without width");
    int bad = read_all("\u3042");
    const unsigned unknown = thai_code(&t[0]);
    check(bad == 1 && unknown == 0xfffd && read_all("กé€“ł”ñΩжệ") == 10 && thai_code(&t[9]) == 0x1ec7,
          "what the fonts do not have becomes a box");
    static const char *const broken[] = { "\xff", "\x80", "\xe0\xb8", "\xe0", "\xf0\x9f\x98", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                                          "\xf8\x88\x80\x80\x80", "\xe0\xb8g" };
    bool ok = true;
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        int n = read_all(broken[i]);
        ok &= n >= 1 && thai_code(&t[0]) == 0xfffd && t[n].x > 0 && (i < 8 || thai_code(&t[1]) == 'g');
    }
    check(ok, "broken UTF-8");
    for (int max = 1; max < 12; max++) {                       // the sanitizer sees who writes or reads too far
        const char *text = "ก้ำเป็นที่น้ำ";
        struct thai *little = malloc((size_t)max * sizeof *little);
        for (size_t bytes = 0; bytes <= strlen(text); bytes++) {
            char *copy = malloc(bytes ? bytes : 1);
            memcpy(copy, text, bytes);
            int n = thai_read(little, max, copy, bytes);
            ok &= n < max && little[n].x >= 0;
            free(copy);
        }
        free(little);
    }
    check(ok, "little room, and texts that are cut anywhere");
}

// ---- places

static void test_places(void)
{
    static const struct { const char *text; int n, x[12]; } from_harfbuzz[] = {
        { "ที่นี่", 2, { 0, 720, 1429 } },
        { "ปี่ฟ้าฝั่ง", 5, { 0, 703, 1482, 2001, 2746, 3320 } },
        { "ญาญูฐานฐุ", 7, { 0, 978, 1497, 2461, 3098, 3617, 4306, 4943 } },
        { "น้ำท่ำ", 4, { 0, 689, 1208, 1918, 2437 } },
        { "โป้ไฟใฝ่", 6, { 0, 401, 1148, 1526, 2336, 2732, 3477 } },
        { "กฎฎุฏู", 4, { 0, 689, 1397, 2105, 2813 } },
        { "ทฤษฎี", 4, { 0, 720, 1420, 2163, 2871 } },
        { "เปี๊ยะๆ", 5, { 0, 362, 1065, 1701, 2254, 2891 } },
        { "ก็กี้กื้", 3, { 0, 689, 1378, 2067 } },
        { "ฬาฬิฬุ", 4, { 0, 777, 1296, 2073, 2850 } },
        { "ก์ก์ป์", 3, { 0, 689, 1378, 2081 } },
        { "A4 100%", 7, { 0, 672, 1272, 1508, 2108, 2708, 3308, 4268 } },
        { "AVTo“ก”", 7, { 0, 622, 1264, 1779, 2301, 2818, 3507, 4024 } },
        { "(ฝุ่น) 2.5", 8, { 0, 337, 1082, 1791, 2128, 2364, 2964, 3262, 3862 } },
        { "ฯลฯ ๒๕๖๙", 8, { 0, 605, 1241, 1846, 2082, 2890, 3529, 4180, 4917 } },
    };
    bool ok = true;
    for (size_t i = 0; i < sizeof from_harfbuzz / sizeof *from_harfbuzz; i++) {
        int n = read_all(from_harfbuzz[i].text);
        bool right = n == from_harfbuzz[i].n;
        for (int k = 0; k <= n && right; k++) right = t[k].x == from_harfbuzz[i].x[k];
        if (!right) printf("FAILED %s\n", from_harfbuzz[i].text);
        ok &= right;
    }
    check(ok, "letters stand where HarfBuzz puts them");
}

// ---- lines

static void test_lines(void)
{
    // Lines may only begin where there is a bar, or after a space
    static const char *const words[] = {
        "วันนี้|อากาศ|ดี|มาก| เรา|จะ|ไป|เที่ยว|ทะเล|กัน|พรุ่งนี้|เช้า",
        "กรุงเทพมหานคร|เป็น|เมืองหลวง|ของ|ประเทศ|ไทย| มี|ประชากร|มาก|ที่สุด|ใน|ประเทศ",
        "โรงเรียน|ของ|เรา|เปิด|สอน|ตั้งแต่|ปี| 2540| มี|นักเรียน| 1,250| คน| และ|ครู| 80| คน",
        "เครื่อง|ปรับ|อากาศ|กิน|ไฟ| 1,200| วัตต์| ต่อ|ชั่วโมง| (ประมาณ| 5| บาท)| ถ้า|เปิด|ทั้ง|คืน",
        "เขา|พูด|ว่า|“ไม่|เป็นไร”| แล้ว|ก็|เดิน|กลับ|บ้าน|ไป|พร้อม|กับ|เพื่อน| ๆ| ของ|เขา",
        "Raspberry| Pi| 4| ทำงาน|ได้|โดย|ไม่|ต้อง|มี| Linux| ใช้| Circle| กับ| C++",
    };
    int all = 0, wrong = 0;
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        char text[1000];
        bool may[MOST] = { true };
        size_t bytes = 0;
        for (const char *c = words[i]; *c; c++) {
            text[bytes] = 0;
            if (*c == '|') may[thai_read(t, MOST, text, bytes)] = true;
            else text[bytes++] = *c;
        }
        int n = thai_read(t, MOST, text, bytes), begin[MOST];
        for (int width = 9000; width < 40000; width += 500) {
            int lines = thai_lines(t, n, width, begin, MOST - 1);
            for (int l = 1; l < lines; l++, all++) {
                if (may[begin[l]] || thai_code(&t[begin[l] - 1]) == ' ') continue;
                if (!wrong++) printf("a line of \"%s\" begins at letter %d\n", text, begin[l]);
            }
        }
    }
    printf("%d of %d lines do not begin with a word\n", wrong, all);
    check(all > 300 && !wrong, "lines begin with a word");

    // For any width: nothing lost, nothing twice, no line too wide, and no letter without its vowel
    bool order = true, wide = true, together = true;
    static const char *const texts[] = { "เรานำพืชมาสร้างบ้านและทำเป็นเสื้อผ้า อาหารที่เรากินส่วนใหญ่มักเป็นพืช",
                                         "wwwwwwwwwwwwwwwwwwwwwwwwwwwwww", "\u4f60\u597d\u4f60\u597d\u4f60\u597d",
                                         "ก ก ก ก ก", "เเเเเเเ", "ะะะะะะ", "", " " };
    for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) {
        int n = read_all(texts[i]), begin[MOST + 1];
        for (int width = -5000; width < 30000; width += 370) {
            int lines = thai_lines(t, n, width, begin, MOST);
            order &= n ? lines > 0 && begin[0] == 0 : lines == 0;
            order &= begin[lines] == n;
            for (int l = 0; l < lines; l++) {
                order &= begin[l] < begin[l + 1];
                wide &= begin[l + 1] == begin[l] + 1 || thai_width(t, begin[l], begin[l + 1]) <= width;
                unsigned first = thai_code(&t[begin[l]]), before = l ? thai_code(&t[begin[l] - 1]) : 0;
                together &= width < 4000 || i > 0
                         || !(first == 0xe30 || first == 0xe32 || (before >= 0xe40 && before <= 0xe44) || first == ' ');
            }
        }
        for (int max = 0; max < 4; max++) order &= thai_lines(t, n, 3000, begin, max) <= max;
    }
    check(order, "lines hold each letter once, in their order");
    check(wide, "no line is too wide");
    check(together, "vowels stay with their letters");
    int n = read_all("a-wwwwwwwwwwwwwwwwwwww"), begin[4], width = thai_width(t, 2, n) + 100;
    check(thai_lines(t, n, width, begin, 3) == 2 && begin[1] == 2, "a word keeps together, however short the line before it gets");
}

// ---- pixels

static struct plate ready(const char *text, int size, int w, int h, int x, int y, uint32_t colour)     // x, y in pixels
{
    struct plate p = { x, y, w, h, { colour, 0xffd257, 0x9ee6ff, 0x8fa9c8 }, calloc((size_t)(w * h), sizeof(uint16_t)) };
    void *work = malloc(thai_work(size));
    int n = read_all(text);
    for (int i = 0; i < n; i++) t[i].tone = (uint8_t)(i % 4);
    thai_ink(&p, work, size, size * 128, size * 5 / 4 * 256, t, 0, n);
    free(work);
    return p;
}

static void halo(struct plate *p, int reach, int strength, int rows)                   // rows at a time, the last ones first
{
    for (int y0 = (p->h - 1) / rows * rows; y0 >= 0; y0 -= rows) {
        void *work = malloc(thai_halo_work(p->w, rows, reach));
        thai_halo(p, work, reach, strength, y0, y0 + rows);
        free(work);
    }
}

static uint32_t back(int x, int y) { return BACK + (uint32_t)(y * 0x30201 ^ x) % 0x100000; }                  // a picture under the letters

static uint32_t *draw(const struct plate *p, int w, int h, int rows, int strength)     // over a grey picture, "rows" at a time
{
    int pitch = w + 3;
    uint32_t *all = malloc((size_t)(w * h) * 4 + 1);
    for (int y0 = 0; y0 < h; y0 += rows) {
        int n = y0 + rows < h ? rows : h - y0;
        uint32_t *to = malloc((size_t)(pitch * n) * 4);
        for (int i = 0; i < pitch * n; i++) to[i] = i % pitch < w ? back(i % pitch, y0 + i / pitch) : EMPTY;
        thai_draw(p, to, (size_t)pitch * 4, w, y0, y0 + n, strength);
        for (int i = 0; i < pitch * n; i++) {
            if (i % pitch < w) all[(y0 + i / pitch) * w + i % pitch] = to[i];
            else if (to[i] != EMPTY) check(false, "wrote behind the end of a row");
        }
        free(to);
    }
    return all;
}

static uint32_t slowly(const struct plate *p, int x, int y, uint32_t under, int strength)              // one pixel, the way thai.h says it
{
    if (x < p->x || y < p->y || x >= p->x + p->w || y >= p->y + p->h) return under;
    unsigned v = p->px[(y - p->y) * p->w + x - p->x], cover = ((v >> 8 & 63) * 65 + 8) >> 4, dark = v & 255, out = 0;
    if (!v) return under;
    if (dark < cover) dark = cover;
    unsigned keep = 256 - (dark * (unsigned)strength >> 8);
    for (int k = 0; k < 24; k += 8)
        out |= ((under >> k & 255) * keep + (p->colour[v >> 14] >> k & 255) * (cover * (unsigned)strength >> 8)) >> 8 << k;
    return out;
}

static uint32_t sum(const struct plate *p)                     // of all pixels, a number that hardly any other picture has
{
    uint32_t s = 2166136261u;
    for (int i = 0; i < p->w * p->h; i++) s = (s ^ (p->px[i] >> 8 & 63)) * 16777619u;
    return s;
}

static void test_pixels(void)
{
    static const char text[] = "ปี่ญู ฐุ น้ำ ที่ ฬิ Ag 2é";
    struct plate p = ready(text, 40, 420, 90, 13, 7, 0xf4ecd8), large;
    const uint32_t drawn = sum(&p);
    check(drawn == 0xe5e9bc58u, "the letters look as they did when they agreed with HarfBuzz and FreeType");
    if (drawn != 0xe5e9bc58u) printf("their sum is 0x%08xu now\n", drawn);

    bool ok = true;                                            // every part of a picture is the same, wherever the plate ends
    large = ready(text, 40, 420, 90, 0, 0, 0);
    int n = read_all(text);
    void *work = malloc(thai_work(40));
    for (int cut = 0; cut < 420; cut += 7) {
        struct plate q = { 0, 0, 1 + cut * 3 % 100, 1 + cut * 5 % 60, { 0 }, NULL };
        int x0 = cut - 20, y0 = cut * 11 % 80 - 10;
        q.px = calloc((size_t)(q.w * q.h), sizeof *q.px);
        for (int i = 0; i < n; i++) t[i].tone = (uint8_t)(i % 4);
        thai_ink(&q, work, 40, 40 * 128 - x0 * 256, 50 * 256 - y0 * 256, t, 0, n);
        for (int y = 0; y < q.h; y++)
            for (int x = 0; x < q.w; x++) {
                bool in = x + x0 >= 0 && x + x0 < large.w && y + y0 >= 0 && y + y0 < large.h;
                if (in) ok &= q.px[y * q.w + x] == large.px[(y + y0) * large.w + x + x0];
            }
        free(q.px);
    }
    check(ok, "letters get cut off at the borders of a plate");
    ok = true;
    thai_ink(&large, work, 40, 1 << 30, -(1 << 30), t, 0, n);  // far away
    thai_ink(&large, work, 40, -(1 << 30), 1 << 30, t, 0, n);
    check(sum(&large) == drawn, "and are left out if they are far away");
    free(work);

    for (int rows = 1; rows < 100; rows = rows * 2 + 1) {      // the halo in pieces, against all at once
        struct plate one = ready(text, 40, 420, 90, 13, 7, 0xf4ecd8), many = ready(text, 40, 420, 90, 13, 7, 0xf4ecd8);
        halo(&one, 11, 200, 90);
        halo(&many, 11, 200, rows);
        ok &= !memcmp(one.px, many.px, 420 * 90 * 2);
        free(one.px);
        free(many.px);
    }
    check(ok, "a halo can be made in any pieces");
    static const int strengths[4][2] = { { 256, 257 }, { 256, 65536 + 3 }, { 0, -1 }, { 0, -300 } };
    for (int k = 0; k < 4; k++) {
        struct plate end = ready(text, 40, 420, 90, 13, 7, 0), beyond = ready(text, 40, 420, 90, 13, 7, 0);
        halo(&end, 11, strengths[k][0], 90);
        halo(&beyond, 11, strengths[k][1], 90);
        ok &= !memcmp(end.px, beyond.px, 420 * 90 * 2);
        free(end.px);
        free(beyond.px);
    }
    check(ok, "a strength that is too large is as strong as can be, and one below 0 is none");
    ok = true;
    halo(&p, 11, 200, 32);
    bool darkens = true, outside = false;
    for (int i = 0; i < p.w * p.h; i++) {
        unsigned cover = ((p.px[i] >> 8 & 63) * 65 + 8) >> 4, dark = p.px[i] & 255;
        darkens &= dark + 1 >= cover;
        outside |= dark > 60 && !cover;
    }
    check(darkens && outside, "it is dark under the letters, and around them");
    struct plate spot = { 0, 0, 100, 100, { 0 }, calloc(100 * 100, sizeof(uint16_t)) };
    for (int side = 6; side <= 26; side += 20) {               // the large one is so dense that its halo is as dark as can be
        memset(spot.px, 0, 100 * 100 * sizeof(uint16_t));
        for (int y = 50 - side; y < 50 + side; y++) for (int x = 50 - side; x < 50 + side; x++) spot.px[y * 100 + x] = 63 << 8;
        halo(&spot, 22, 256, 16);
        for (int y = 0; y < 100; y++)
            for (int x = 0; x < 100; x++) {
                const int dark = spot.px[y * 100 + x] & 255, dx = x < 50 ? 49 - x : x - 50, dy = y < 50 ? 49 - y : y - 50;
                const int far = (dx > dy ? dx : dy) - side;    // from the edge
                ok &= dark == (spot.px[y * 100 + 99 - x] & 255) && dark == (spot.px[(99 - y) * 100 + x] & 255);
                ok &= abs(dark - (spot.px[x * 100 + y] & 255)) <= 2 && (far > 24 ? dark == 0 : far >= 0 || dark == 255);
                ok &= !x || x > 49 || dark >= (spot.px[y * 100 + x - 1] & 255);    // never darker further out
            }
        ok &= (spot.px[50 * 100 + 40 - side] & 255) > 8;
    }
    check(ok, "a halo is the same on all sides");
    memset(spot.px, 0, 100 * 100 * sizeof(uint16_t));
    for (int y = 40; y < 60; y++) for (int x = 0; x < 20; x++) spot.px[y * 100 + x] = 63 << 8;
    halo(&spot, 22, 256, 16);
    ok = (spot.px[50 * 100 + 25] & 255) > 50;
    for (int x = 50; x < 100; x++) ok &= !(spot.px[50 * 100 + x] & 255);
    check(ok, "and of a letter at the edge");
    free(spot.px);

    // Rows in any pieces, plates that lie partly outside, any strength: against the simple way
    static const int at[][2] = { { 13, 7 }, { -30, -20 }, { 200, 60 }, { -500, 0 }, { 0, -100 }, { 400, 10 }, { 0, 0 } };
    for (size_t k = 0; k < sizeof at / sizeof *at; k++)
        for (int strength = 0; strength <= 256; strength += 64)
            for (int w = 290; w < 294; w++) {
                p.x = at[k][0], p.y = at[k][1];
                uint32_t *a = draw(&p, w, 100, 100, strength), *b = draw(&p, w, 100, 1 + (int)k * 3, strength);
                ok &= !memcmp(a, b, (size_t)(w * 100) * 4);
                for (int i = 0; i < w * 100; i++) {
                    ok &= a[i] == slowly(&p, i % w, i / w, back(i % w, i / w), strength);
                }
                free(a);
                free(b);
            }
    check(ok, "the rows of a picture can come in any pieces");
    ok = true;
    free(p.px);
    free(large.px);
    p = ready(text, 40, 420, 90, 0, 0, 0xffffff);              // no halo
    uint32_t *a = draw(&p, 420, 90, 90, 256);
    for (int i = 0; i < 420 * 90; i++) ok &= a[i] == slowly(&p, i % 420, i / 420, back(i % 420, i / 420), 256);
    check(ok, "letters without a halo do not add up to more than white");
    free(a);
    free(p.px);
    for (int size = -3; size < 200; size += size < 12 ? 1 : 47) {
        p = ready("ที่ฐู Wg", size, 300, 120, 0, 0, 0xffffff);
        free(p.px);
    }
    check(true, "any size");
}

int main(int argc, char **argv)
{
    test_bytes();
    test_places();
    test_lines();
    test_pixels();
    static const char *const seeds[] = { "เรานำพืชมาสร้างบ้านและทำเป็นเสื้อผ้า", "น้ำ ปี่ ฟ้า ญู ฐุ ฎุ ฬิ ก็ เปี๊ยะ", 
                                         "ASUS Eee PC ปี 2007 (100%)", "a\nกี้\nx\nd์", "\xe0\xb8\xff้้้ เ\u200bก" };
    for (size_t i = 0; argc > 1 && i < sizeof seeds / sizeof *seeds; i++) {
        char name[1000];
        snprintf(name, sizeof name, "%s/thai-%zu", argv[1], i);
        FILE *f = fopen(name, "wb");
        if (f) fputs(seeds[i], f), fclose(f);
    }
    return failed;
}
