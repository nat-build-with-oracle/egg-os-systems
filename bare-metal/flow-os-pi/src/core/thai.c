// Thai and English over the picture. What the font wants is in tables (thai-font.h); here it is only looked up.
#include "thai.h"
#include "thai-font.h"
#include <stdbool.h>
#include <string.h>

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

// ---- bytes become letters

// The next character of a text in UTF-8. A byte that belongs to none counts as an unknown one
static unsigned next(const unsigned char **text, const unsigned char *end)
{
    const unsigned char *t = *text;
    unsigned c = *t++;
    int more = c < 0xc0 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c < 0xf8 ? 3 : 0;
    if (more) c &= 0x3f >> more;
    else if (c >= 0x80) c = 0xfffd;
    for (; more; more--, t++) {
        if (t == end || (*t & 0xc0) != 0x80) {
            c = 0xfffd;
            break;
        }
        c = c << 6 | (*t & 0x3f);
    }
    *text = t;
    return c;
}

static int sign_above(unsigned c)                              // its number, 0: this is none
{
    static const uint8_t vowels[] = { 1, 0, 0, 2, 3, 4, 5 }, others[] = { 6, 8, 9, 10, 11, 12, 7, 13 };
    return c >= 0xe31 && c <= 0xe37 ? vowels[c - 0xe31] : c >= 0xe47 && c <= 0xe4e ? others[c - 0xe47] : 0;
}

static int sign_below(unsigned c) { return c == 0xe3a ? 1 : c == 0xe38 || c == 0xe39 ? (int)c - 0xe38 + 2 : 0; }

static bool blank(unsigned c) { return c <= ' ' || c == 0xa0 || (c >= 0x2000 && c < 0x200b) || c == 0x202f || c == 0x3000; }

static bool nothing(unsigned c)                                // accents that stand alone, marks for joining and direction, and the like
{
    return (c >= 0x7f && c < 0xa0) || c == 0xad || (c >= 0x300 && c < 0x370) || (c >= 0x200b && c < 0x2010) || (c >= 0x202a && c < 0x202f)
        || (c >= 0x2060 && c < 0x2070) || (c >= 0xfe00 && c < 0xfe10) || c == 0xfeff;
}

static int find(unsigned c)
{
    int low = 0, high = thai_count - 1;
    while (low < high) {
        int middle = (low + high) / 2;
        if (thai_letters[middle].code < c) low = middle + 1;
        else high = middle;
    }
    return thai_letters[low].code == c ? low : thai_unknown;
}

// Puts a sign on a letter. Whatever the order is in which they come, a tone mark stands on top of a vowel.
static bool carry(struct thai *t, int above, int below)
{
    if (thai_letters[t->letter].kind == 2 || (below && t->below) || (above && t->above[1])) return false;
    if (below) {
        t->below = (uint8_t)below;
    } else if (!t->above[0]) {
        t->above[0] = (uint8_t)above;
    } else {
        bool under = above < FIRST_TONE && t->above[0] >= FIRST_TONE;
        t->above[1] = under ? t->above[0] : (uint8_t)above;
        if (under) t->above[0] = (uint8_t)above;
    }
    return true;
}

static int after(const struct thai *t)
{
    unsigned c = (unsigned)(t->letter - thai_consonants);
    return c < 46 ? thai_after[c][thai_after_signs[t->above[0]][t->above[1]]] : thai_letters[t->letter].after;
}

static int before(const struct thai *t)
{
    unsigned c = (unsigned)(t->letter - thai_consonants);
    return c < 46 ? thai_before[c][thai_before_signs[t->above[0]][t->above[1]]] : thai_letters[t->letter].before;
}

static int gap(const struct thai *left, const struct thai *right)
{
    int row = after(left), class = before(right);
    for (int i = thai_gap_rows[row]; i < thai_gap_rows[row + 1]; i++)
        if (thai_gaps[i][0] == class) return thai_gaps[i][1];
    return 0;
}

// ---- where a line may begin. Thai has no spaces between words

enum { NEVER = THAI_NEVER, SURE = THAI_SURE };                 // 16 less than SURE: e times less sure

unsigned thai_code(const struct thai *t) { return thai_letters[t->letter].code; }
static bool is_thai(unsigned c) { return c >= 0xe01 && c < 0xe5c; }
static bool is_digit(unsigned c) { return (c >= '0' && c <= '9') || (c >= 0xe50 && c <= 0xe59); }

static bool within(unsigned c, const uint16_t *list)
{
    while (*list && *list != c) list++;
    return *list != 0;
}

// What a letter is for the table of words: itself with its signs. All that is not Thai is the same, and so are a space and the end
static uint32_t symbol(const struct thai *t, int i, int n)
{
    unsigned c = i < 0 || i >= n ? ' ' : thai_code(&t[i]);
    if (!is_thai(c)) return c == ' ' ? 1 : 2;
    return (c - 0xe00 + 2) | (uint32_t)t[i].above[0] << 8 | (uint32_t)t[i].above[1] << 12 | (uint32_t)t[i].below << 16;
}

// The letters around a place, one to four at a time: each group has its weight in a table, and shares it with others. The table has
// learned from two cutters where words begin, in 63032 sentences (tools/cut-thai.py, tools/make-thai-words.c)
enum { GROUPS = 10 };
static void groups(uint32_t *at, const struct thai *t, int i, int n)
{
    // first, how many
    static const int8_t group[GROUPS][2] = { {-1,1}, {0,1}, {-2,2}, {-1,2}, {0,2}, {-3,3}, {-2,3}, {-1,3}, {0,3}, {-2,4} };
    for (int k = 0; k < GROUPS; k++) {
        uint32_t h = (uint32_t)(k + 1) * 0x9e3779b1u;
        for (int j = 0; j < group[k][1]; j++) {
            h = (h ^ symbol(t, i + group[k][0] + j, n)) * 0x01000193u;
            h ^= h >> 15;
        }
        at[k] = h * 0x85ebca6bu >> 16;
    }
}

static bool by_table(const struct thai *t, int i)              // two Thai letters, and nothing says that no word can begin here
{
    unsigned left = thai_code(&t[i - 1]), right = thai_code(&t[i]);
    return is_thai(left) && is_thai(right) && !is_digit(left) && !is_digit(right)
        && right != 0xe30 && right != 0xe32 && right != 0xe45  // sara a, sara aa: they belong to the letter before them,
        && !(left >= 0xe40 && left <= 0xe44)                   // and sara e, ae, o, ai to the one after them
        && t[i - 1].above[0] != 1 && t[i - 1].above[0] != 5    // mai han-akat and sara uee want another letter
        && t[i].above[0] != 12 && t[i].above[1] != 12          // a silent letter ends a word
        && right != 0xe2f && right != 0xe46;                   // so do paiyannoi and mai yamok
}

static int place(const struct thai *t, int i, int n)
{
    static const uint16_t closing[] = { ')', ']', '}', ',', '.', '!', '?', ':', ';', '%', '-', '/', '"', '\'', 0xbb, 0x2013, 0x2019, 0x201d,
                                        0x2026, 0x203a, 0xe2f, 0xe30, 0xe32, 0xe45, 0xe46, 0 };
    static const uint16_t opening[] = { '(', '[', '{', '#', '$', 0xa3, 0xab, 0x2018, 0x201c, 0x2039, 0x20ac, 0xe3f, 0 };
    unsigned left = thai_code(&t[i - 1]), right = thai_code(&t[i]), before = i > 1 ? thai_code(&t[i - 2]) : ' ';
    if (left == ' ' && (right == '"' || right == '\'')) return THAI_SPACE;          // it opens
    if (right == ' ' || within(right, closing)) return NEVER;
    if (left == ' ') return is_digit(before) || is_digit(right) ? SURE : THAI_SPACE;    // a number better keeps what it counts
    if (within(left, opening) || (left >= 0xe40 && left <= 0xe44)) return NEVER;
    if (left == '"' || left == '\'') return before == ' ' ? NEVER : SURE;          // opens or closes
    if (by_table(t, i)) {
        uint32_t at[GROUPS];
        int sum = thai_words_all;
        groups(at, t, i, n);
        for (int k = 0; k < GROUPS; k++) sum += thai_words[at[k] >> 7][at[k] & 127] - THAI_WORDS_ZERO;
        return most(NEVER + 1, SURE + least(sum - 48, 0));     // 48: 95 % sure. More is not better
    }
    if (is_thai(left) && is_thai(right)) return is_digit(left) != is_digit(right) ? SURE - 24 : NEVER;
    if (left == '.' || left == '-' || left == '/') return is_digit(right) ? NEVER : is_thai(right) || left != '.' ? SURE - 60 : NEVER;
    if (is_thai(left) || is_thai(right)) return is_digit(left) || is_digit(right) ? SURE - 24 : SURE;
    return left == right && left == thai_letters[thai_unknown].code ? SURE - 60 : NEVER;
}

int thai_read(struct thai *to, int max, const char *text, size_t bytes)
{
    const unsigned char *t = (const unsigned char *)text, *end = t + bytes;
    const int space = find(' ');
    bool cut = false;
    int n = 0;
    while (t < end && n < max - 1) {
        unsigned c = next(&t, end);
        int above = c == 0xe33 ? 7 : sign_above(c), below = sign_below(c);         // sara am is nikhahit and sara aa
        if (c == 0x200b) cut = true;                           // a space without width: here a line may break
        if (nothing(c)) continue;
        if (above || below) {
            if (!n || !carry(&to[n - 1], above, below)) {
                to[n] = (struct thai){ .letter = (uint16_t)thai_circle };
                carry(&to[n++], above, below);
            }
            if (c != 0xe33 || n == max - 1) continue;
            c = 0xe32;
        }
        if (blank(c) && (!n || to[n - 1].letter == space)) continue;
        to[n++] = (struct thai){ .letter = (uint16_t)(blank(c) ? space : find(c)), .cut = cut };
        cut = false;
    }
    int32_t x = 0;
    for (int i = 0; i < n; i++) {
        if (i) x += gap(&to[i - 1], &to[i]);
        to[i].x = x;
        x += thai_letters[to[i].letter].wide;
    }
    if (max > 0) to[n] = (struct thai){ .letter = (uint16_t)space, .cut = THAI_SPACE, .x = x };
    for (int i = 1; i < n; i++) to[i].cut = to[i].cut ? THAI_SPACE : (uint8_t)place(to, i, n);
    return n;
}

int thai_width(const struct thai *t, int a, int b)
{
    while (b > a && thai_code(&t[b - 1]) == ' ') b--;
    return a < b ? t[b - 1].x + thai_letters[t[b - 1].letter].wide - t[a].x : 0;
}

int thai_lines(const struct thai *t, int n, int width, int *begin, int max)
{
    int a = 0, lines = 0;
    while (a < n && lines < max) {
        int fit = a + 1, next = 0;
        int64_t best = 0;
        begin[lines++] = a;
        while (fit < n && thai_width(t, a, fit + 1) <= width) fit++;
        for (int i = fit; i > a && fit < n; i--) {             // sure enough, and as far to the right as possible
            int64_t value = (t[i].cut + 200) * 1000 - (int64_t)120000 * (width - thai_width(t, a, i)) / most(width, 1);
            if (t[i].cut != NEVER && value > best) best = value, next = i;
        }
        a = next ? next : fit;
    }
    begin[lines] = a;
    return lines;
}

// ---- outlines become pixels

// How much of each pixel lies inside: every piece of the outline adds, to the first pixel of its row that it touches and to the next one,
// what it covers of all that is to the right of it. The sum from the left up to a pixel is then its cover, 1 << 17 is all of it.
// The same as FreeType does, so the two can be compared.
struct cells { int32_t *at; int wide, x, y; };                 // of one letter; wide: in a row. x, y: where the letter begins in them

enum { ONE = 256 };                                            // pixel, in the unit of all places here

static void piece(int32_t *row, int xa, int xb, int dy)        // of an outline, within one row
{
    if (xa > xb) {
        int x = xa;
        xa = xb;
        xb = x;
    }
    for (int x = xa, y = 0; ; ) {
        int column = x / ONE, far = least(xb, (column + 1) * ONE), upto = far == xb ? dy : dy * (far - xa) / (xb - xa);
        int part = (upto - y) * (2 * (column + 1) * ONE - x - far);
        row[column] += part;
        row[column + 1] += (upto - y) * 2 * ONE - part;
        if (far == xb) return;
        x = far, y = upto;
    }
}

static void line(const struct cells *c, int x0, int y0, int x1, int y1)
{
    int way = 1;
    if (y0 > y1) {
        int x = x0, y = y0;
        x0 = x1, y0 = y1;
        x1 = x, y1 = y;
        way = -1;
    }
    for (int y = y0, x = x0; y < y1; ) {
        int row = y / ONE, yb = least(y1, (row + 1) * ONE), xb = yb == y1 ? x1 : x0 + (int)((int64_t)(yb - y0) * (x1 - x0) / (y1 - y0));
        piece(c->at + row * c->wide, x, xb, (yb - y) * way);
        y = yb, x = xb;
    }
}

static void curve(const struct cells *c, int x0, int y0, int x1, int y1, int x2, int y2)               // x1, y1 pulls
{
    int xx = x0 - 2 * x1 + x2, yy = y0 - 2 * y1 + y2, bend = most(xx < 0 ? -xx : xx, yy < 0 ? -yy : yy), k = 0;
    while (bend > 16 << 2 * k) k++;                            // so many straight lines are never further away than 1/64 pixel: 1 << k
    int x = x0, y = y0;
    for (int64_t i = 1, n = 1 << k; i <= n; i++) {
        int nx = x0 + (int)((2 * i * n * (x1 - x0) + i * i * xx + n * n / 2) >> 2 * k);
        int ny = y0 + (int)((2 * i * n * (y1 - y0) + i * i * yy + n * n / 2) >> 2 * k);
        line(c, x, y, nx, ny);
        x = nx, y = ny;
    }
}

static int scaled(int64_t length, int64_t scale) { return (int)((length * scale + 32768) >> 16); }

static void contour(const struct cells *c, const int16_t (*p)[2], int n, int left, int up, int64_t scale)
{
#define X(i) (c->x + scaled(left + (p[i][0] >> 1), scale))
#define Y(i) (c->y - scaled(up + p[i][1], scale))
    const int x0 = X(0), y0 = Y(0);
    int x = x0, y = y0;
    for (int i = 1; i < n; i++) {
        int px = X(i), py = Y(i);
        if (p[i][0] & 1) {                                     // between two in a row that pull there is one on the line, in the middle
            bool last = i == n - 1, on = !last && !(p[i + 1][0] & 1);
            int nx = last ? x0 : on ? X(i + 1) : (px + X(i + 1)) / 2, ny = last ? y0 : on ? Y(i + 1) : (py + Y(i + 1)) / 2;
            curve(c, x, y, px, py, nx, ny);
            i += on;
            px = nx, py = ny;
        } else {
            line(c, x, y, px, py);
        }
        x = px, y = py;
    }
    line(c, x, y, x0, y0);
#undef X
#undef Y
}

// The box of cells that any letter fits into
static int cells_wide(int64_t scale) { return scaled(thai_widest, scale) / ONE + 4; }
static int cells_high(int64_t scale) { return scaled(thai_highest, scale) / ONE + 2; }
static int64_t scale_of(int size) { return (int64_t)most(1, least(size, THAI_LARGEST)) * ONE * 65536 / THAI_EM; }

size_t thai_work(int size) { return (size_t)cells_wide(scale_of(size)) * (size_t)cells_high(scale_of(size)) * sizeof(int32_t); }

static void shape(struct plate *p, int32_t *work, unsigned number, int x, int y, int64_t scale, int tone)
{
    int left = INT32_MAX, right = INT32_MIN, low = INT32_MAX, high = INT32_MIN;
    for (int k = thai_shapes[number]; k < thai_shapes[number + 1]; k++) {
        const struct thai_part *a = &thai_parts[k];
        for (int i = thai_contours[a->contour]; i < thai_contours[a->contour + 1]; i++) {
            int px = a->x + (thai_points[i][0] >> 1), py = a->y + thai_points[i][1];
            left = least(left, px), right = most(right, px);
            low = least(low, py), high = most(high, py);
        }
    }
    if (left > right) return;
    // Which pixels of the plate it touches
    int x0 = (x + scaled(left, scale)) >> 8, x1 = (x + scaled(right, scale)) >> 8;
    int y0 = (y - scaled(high, scale)) >> 8, y1 = (y - scaled(low, scale)) >> 8;
    if (x1 < 0 || y1 < 0 || x0 >= p->w || y0 >= p->h) return;
    struct cells c = { work, x1 - x0 + 3, x - x0 * ONE, y - y0 * ONE };
    memset(work, 0, (size_t)c.wide * (size_t)(y1 - y0 + 1) * sizeof *work);
    for (int k = thai_shapes[number]; k < thai_shapes[number + 1]; k++) {
        const struct thai_part *a = &thai_parts[k];
        int first = thai_contours[a->contour];
        contour(&c, thai_points + first, thai_contours[a->contour + 1] - first, a->x, a->y, scale);
    }
    for (int row = most(y0, 0); row <= least(y1, p->h - 1); row++) {
        const int32_t *cell = work + (row - y0) * c.wide;
        uint16_t *px = p->px + (size_t)row * (size_t)p->w;
        int sum = 0;
        for (int column = x0; column <= least(x1, p->w - 1); column++) {
            sum += *cell++;
            int cover = (least((sum < 0 ? -sum : sum) >> 9, 256) * 63 + 128) >> 8;
            if (!cover || column < 0) continue;
            int old = px[column] >> 8 & 63, both = old + ((63 - old) * cover + 31) / 63;
            px[column] = (uint16_t)((cover > old ? tone << 14 : px[column] & 0xc000) | both << 8);
        }
    }
}

void thai_ink(struct plate *p, void *work, int size, int x, int y, const struct thai *t, int a, int b)
{
    const int64_t scale = scale_of(size);
    for (int i = a; i < b; i++) {
        const struct thai_letter *l = &thai_letters[t[i].letter];
        const int left = t[i].x - t[a].x, tone = t[i].tone & 3;
        // Either what is above changes the form of a letter, or what is below
        unsigned form = t[i].below && l->shape[2] != l->shape[0] ? l->shape[2] : l->shape[t[i].above[0] != 0];
        if (form) shape(p, work, form, x + scaled(left, scale), y, scale, tone);
        if (t[i].below) {
            const struct thai_sign *s = &thai_below[t[i].below];
            shape(p, work, s->shape, x + scaled(left + l->below_x + s->x, scale), y - scaled(l->below_y + s->y, scale), scale, tone);
        }
        if (!t[i].above[0]) continue;
        const struct thai_sign *s = thai_above[l->kind == 1][t[i].above[0]][t[i].above[1]];
        for (int k = 0; k < 2 && s[k].shape; k++)
            shape(p, work, s[k].shape, x + scaled(left + l->above_x + s[k].x, scale), y - scaled(l->above_y + s[k].y, scale), scale, tone);
    }
}

// ---- the dark around the letters

typedef uint16_t eight __attribute__((vector_size(16)));
typedef uint32_t four __attribute__((vector_size(16)));
typedef uint16_t shorts __attribute__((vector_size(8)));

// Eight pixels of a row that has n of them, from x on. Where there are none: 0
static inline eight take(const uint16_t *row, int x, int n)
{
    eight v = { 0 };
    if (n - x >= 8) __builtin_memcpy(&v, row + x, sizeof v);
    else if (x < n) memcpy(&v, row + x, (size_t)(n - x) * sizeof *row);
    return v;
}

static inline void put(uint16_t *row, int x, int n, eight v)
{
    if (n - x >= 8) __builtin_memcpy(row + x, &v, sizeof v);
    else if (x < n) memcpy(row + x, &v, (size_t)(n - x) * sizeof *row);
}

// The halo is soft: it is made at half the size, where one number stands for 2 x 2 pixels, and that is a quarter of the work.
// Around each row of these numbers there is a margin of zeros
struct small { int wide, margin, pitch, h; };                  // h: each becomes the mean of h more on both sides, twice

static struct small small(int w, int reach)
{
    const int h = (most(0, least(reach, 100)) + 1) / 4, margin = h + 8, wide = (most(w, 0) + 1) / 2;
    return (struct small){ wide, margin, (wide + 2 * margin + 7) & ~7, h };
}

static int small_rows(int y0, int y1) { return ((y1 - 1) >> 1) - (y0 >> 1) + 3; }  // for the rows y0 to y1 - 1, and one around them

size_t thai_halo_work(int w, int rows, int reach)
{
    const struct small s = small(w, reach);
    return (size_t)s.pitch * (size_t)(2 * (rows / 2 + 3) + 6 * s.h + 3) * sizeof(uint16_t);
}

static bool shrink(uint16_t *to, const struct plate *p, int y) // two rows of the plate become one. false: no letters there
{
    eight seen = { 0 };
    uint64_t any[2];
    for (int k = most(2 * y, 0); k < least(2 * y + 2, p->h); k++) {
        const uint16_t *row = p->px + (size_t)k * (size_t)p->w;
        for (int x = 0; x < p->w; x += 16) {
            const eight a = take(row, x, p->w) >> 8 & 63, b = take(row, x + 8, p->w) >> 8 & 63;
            const eight two = __builtin_shufflevector(a, b, 0, 2, 4, 6, 8, 10, 12, 14) +
                              __builtin_shufflevector(a, b, 1, 3, 5, 7, 9, 11, 13, 15);
            put(to, x / 2, x / 2 + 8, take(to, x / 2, x / 2 + 8) + two);
            seen |= two;
        }
    }
    memcpy(any, &seen, sizeof any);
    return any[0] | any[1];
}

static void blur_row(uint16_t *to, const uint16_t *from, const struct small *s, int shift)                 // 16; 14: four times as much
{
    const unsigned part = 65536 / (2 * (unsigned)s->h + 1);
    const int h = s->h;
    unsigned sum = 0;
    for (int i = 0; i < h; i++) sum += from[i];
    for (int i = 0; i < s->wide; i++) {
        sum += from[i + h];
        to[i] = (uint16_t)(sum * part >> shift);
        sum -= from[i - h];
    }
}

// The same downwards. "from" has h rows more above and below than come out
static void blur_rows(uint16_t *to, const uint16_t *from, uint16_t *sums, int rows, const struct small *s)
{
    const uint32_t part = 65536 / (2 * (uint32_t)s->h + 1);
    const int n = s->pitch;
    memset(sums, 0, (size_t)n * sizeof *sums);
    for (int y = 0; y < 2 * s->h; y++)
        for (int x = 0; x < n; x += 8) put(sums, x, n, take(sums, x, n) + take(from + y * n, x, n));
    for (int y = 0; y < rows; y++, from += n, to += n)
        for (int x = 0; x < n; x += 8) {
            const eight sum = take(sums, x, n) + take(from + 2 * s->h * n, x, n);
            const four low = __builtin_convertvector(__builtin_shufflevector(sum, sum, 0, 1, 2, 3), four) * part,
                       high = __builtin_convertvector(__builtin_shufflevector(sum, sum, 4, 5, 6, 7), four) * part;
            put(to, x, n, __builtin_shufflevector((eight)low, (eight)high, 1, 3, 5, 7, 9, 11, 13, 15));            // the upper halves
            put(sums, x, n, sum - take(from, x, n));
        }
}

static inline eight darker(eight px, eight halo, uint16_t strength)
{
    halo = (halo >> 5) + (halo >> 7);                          // 2.5 times as dark as the mean: black close to the letters
    halo = ((eight)(halo < 255) & halo) | ((eight)(halo >= 255) & 255);
    const eight light = 256 - (halo * strength >> 8);          // what the halo leaves of the picture, and the letter leaves of that
    eight cover = ((px >> 8 & 63) * 65 + 8) >> 4;
    cover -= cover >> 8;
    return (px & 0xff00) | (256 - light + (light * cover >> 8));
}

void thai_halo(struct plate *p, void *work, int reach, int strength, int y0, int y1)
{
    y0 = most(y0, 0), y1 = least(y1, p->h);
    if (y0 >= y1 || p->w < 1) return;
    const struct small s = small(p->w, reach);
    const int rows = small_rows(y0, y1), top = (y0 >> 1) - 1, all = rows + 4 * s.h;
    const uint16_t part = (uint16_t)most(0, least(strength, 256));
    uint16_t *sums = work, *a = sums + s.pitch, *b = a + s.pitch, *one = b + s.pitch, *two = one + all * s.pitch;
    bool any = false;
    memset(b, 0, (size_t)s.pitch * sizeof *b);
    memset(one, 0, (size_t)(all * s.pitch) * sizeof *one);
    for (int y = 0; y < all; y++) {
        memset(a, 0, (size_t)s.pitch * sizeof *a);
        if (!shrink(a + s.margin, p, top - 2 * s.h + y)) continue;
        any = true;
        blur_row(b + s.margin, a + s.margin, &s, 14);          // 252 * 4 * 51 still fits into 16 bits
        blur_row(one + y * s.pitch + s.margin, b + s.margin, &s, 16);
    }
    if (!any) return;                                          // no letters far and wide
    blur_rows(two, one, sums, rows + 2 * s.h, &s);
    blur_rows(one, two, sums, rows, &s);
    for (int y = y0; y < y1; y++) {
        // Back to the full size: three parts of the nearest one, one part of the next, in both directions
        const uint16_t *near = one + ((y >> 1) - top) * s.pitch, *next = y & 1 ? near + s.pitch : near - s.pitch;
        uint16_t *px = p->px + (size_t)y * (size_t)p->w;
        for (int x = 0; x < s.pitch; x += 8) put(a, x, s.pitch, 3 * take(near, x, s.pitch) + take(next, x, s.pitch));
        for (int x = 0; x < p->w; x += 16) {
            const int i = s.margin + x / 2;
            const eight middle = 3 * take(a, i, i + 8), left = middle + take(a, i - 1, i + 7), right = middle + take(a, i + 1, i + 9);
            put(px, x, p->w, darker(take(px, x, p->w), __builtin_shufflevector(left, right, 0, 8, 1, 9, 2, 10, 3, 11), part));
            if (x + 8 >= p->w) break;
            put(px, x + 8, p->w, darker(take(px, x + 8, p->w), __builtin_shufflevector(left, right, 4, 12, 5, 13, 6, 14, 7, 15), part));
        }
    }
}

void thai_shade(struct plate *p, int y, int keep)
{
    if (y < 0 || y >= p->h || keep >= 256) return;
    uint16_t *row = p->px + (size_t)y * (size_t)p->w;
    const uint16_t part = (uint16_t)most(keep, 0);
    for (int x = 0; x < p->w; x += 8) {
        const eight px = take(row, x, p->w);
        eight dark = 256 - ((256 - (px & 255)) * part >> 8);
        put(row, x, p->w, (px & 0xff00) | (dark - (dark >> 8)));
    }
}

// ---- letters over the picture, four pixels at a time

static inline four times(four v, uint32_t strength) { return strength == 256 ? v : v * strength >> 8; }

// Called with a constant strength where the text just stands there: most of the time, and then two multiplications are saved.
// __builtin_memcpy: the kernel is built without a standard library, and there a plain memcpy would be a call for each four pixels
static inline __attribute__((always_inline))
void lay(uint32_t *to, const uint16_t *px, int fours, const uint32_t *colours, const uint32_t strength)
{
    const four first = { colours[0], colours[0], colours[0], colours[0] }, second = { colours[1], colours[1], colours[1], colours[1] },
               third = { colours[2], colours[2], colours[2], colours[2] }, last = { colours[3], colours[3], colours[3], colours[3] };
    for (; fours; fours--, to += 4, px += 4) {
        uint64_t any;
        shorts s;
        four under, keep;
        __builtin_memcpy(&any, px, sizeof any);
        if (!any) continue;
        __builtin_memcpy(&s, px, sizeof s);
        __builtin_memcpy(&under, to, sizeof under);
        const four v = __builtin_convertvector(s, four);
        four dark = v & 255;
        if (!(any & 0x3f003f003f003f00)) {                     // no letters, only the dark around them
            keep = 256 - times(dark, strength);
            under = ((under & 0xff00ff) * keep >> 8 & 0xff00ff) | ((under >> 8 & 0xff) * keep & 0xff00);
        } else {
            four cover = ((v >> 8 & 63) * 65 + 8) >> 4;
            const four tone = v >> 14, low = (four)(tone == 1) & (first ^ second), high = (four)(tone == 2) & (first ^ third),
                       colour = first ^ low ^ high ^ ((four)(tone == 3) & (first ^ last));
            dark = ((four)(dark > cover) & dark) | ((four)(dark <= cover) & cover);    // the letter hides what is under it
            keep = 256 - times(dark, strength);
            cover = times(cover, strength);
            under = (((under & 0xff00ff) * keep + (colour & 0xff00ff) * cover) >> 8 & 0xff00ff)
                  | (((under >> 8 & 0xff) * keep + (colour >> 8 & 0xff) * cover) & 0xff00);
        }
        __builtin_memcpy(to, &under, sizeof under);
    }
}

void thai_draw(const struct plate *p, uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int strength)
{
    const int left = most(p->x, 0), right = least(p->x + p->w, width), n = right - left;
    const uint32_t part = (uint32_t)most(0, least(strength, 256));
    for (int y = most(p->y, y0); y < least(p->y + p->h, y1) && n > 0; y++) {
        uint32_t *row = (uint32_t *)(void *)((char *)to + (size_t)(y - y0) * pitch_bytes) + left, end[4] = { 0 };
        const uint16_t *px = p->px + (size_t)(y - p->y) * (size_t)p->w + (left - p->x);
        if (part == 256) lay(row, px, n / 4, p->colour, 256);
        else lay(row, px, n / 4, p->colour, part);
        if (n % 4) {                                           // the last ones
            uint16_t with[4] = { 0 };
            const size_t rest = (size_t)(n % 4);
            row += n - n % 4, px += n - n % 4;
            memcpy(end, row, rest * sizeof *end);
            memcpy(with, px, rest * sizeof *with);
            lay(end, with, 1, p->colour, part);
            memcpy(row, end, rest * sizeof *end);
        }
    }
}
