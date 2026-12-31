// The texts of several engines under each other, over the picture.
#include "said.h"
#include <string.h>

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

// Lengths in thousandths of the size of the letters: from line to line, from its top to its base line, between two texts, for a name
// above its text; and the sizes of names and notes
enum { LINE = 1500, BASE = 1090, GAP = 420, HEAD = 950, NAME = 620, NOTE = 580 };
enum { WARM, GOLD, ICE, FADED };                               // colours of the plate
enum { AT_ONCE = 32 };                                         // rows of the plate for one step

static int px(const struct said *s, int length) { return (length * s->em + 500) / THAI_EM; }

// ---- who wrote the same

static bool mark(const struct thai *t)                         // no letter: engines set commas and quotes as they like
{
    unsigned c = thai_code(t);
    return c <= '/' || (c >= ':' && c <= '@') || (c >= 0x2010 && c < 0x2040) || c == 0xab || c == 0xbb;
}

static uint32_t whole(const struct thai *t)                    // a letter with its signs as one number; capitals are like small ones
{
    const unsigned c = thai_code(t);
    return (c >= 'A' && c <= 'Z' ? c + 32 : c) | (uint32_t)t->above[0] << 16 | (uint32_t)t->above[1] << 20 | (uint32_t)t->below << 24;
}

enum { PLACES = SAID_LETTERS + 1 };
struct compare {
    uint32_t a[PLACES], b[PLACES];                             // the letters of both texts, and where they are in them
    uint16_t ia[PLACES], ib[PLACES];
    uint16_t equal[PLACES], other[PLACES];                     // costs, see below
    uint8_t way[PLACES * PLACES];
};

static int letters_of(const struct said_text *t, uint32_t *letter, uint16_t *at)
{
    int n = 0;
    for (int i = 0; i < t->n; i++)
        if (!mark(&t->text[i])) letter[n] = whole(&t->text[i]), at[n++] = (uint16_t)i;
    return n;
}

// Finds the fewest changes that make one text of the other. What stays the same, at least two letters in a row, counts for both
static void compare(struct said_text *a, struct said_text *b, struct compare *c)
{
    // Each letter that is another one, or that only one of them has, costs 4; each row of equal letters costs 1, so that they stay
    // together. For this there are two costs of every pair of places: the last letters are equal, or they are not. Costs count in
    // eighths. The bits below that say how one came there (not from equal letters: 1, and one of these steps), so that the smallest
    // number has the best way in it
    enum { OTHER = 0, ONLY_A = 2, ONLY_B = 4, EQUAL = 6, ONE = 8, CHANGE = 4 * ONE, NEVER = 5000 * ONE };
    const int na = letters_of(a, c->a, c->ia), nb = letters_of(b, c->b, c->ib), pitch = nb + 1;
    const uint16_t *ia = c->ia, *ib = c->ib;
    uint8_t *way = c->way;
    for (int j = 0; j <= nb; j++) {
        c->equal[j] = j ? NEVER : 0, c->other[j] = (uint16_t)((j ? j * CHANGE : NEVER) | 1);
        way[j] = (uint8_t)(ONLY_B | (j > 1));
    }
    for (int i = 1; i <= na; i++) {
        const uint32_t letter = c->a[i - 1];
        uint8_t *w = way + i * pitch;
        int equal = c->equal[0], other = c->other[0], corner = least(equal, other), left = i * CHANGE | 1;
        c->equal[0] = NEVER, c->other[0] = (uint16_t)left;
        w[0] = (uint8_t)(ONLY_A | (i > 1));
        for (int j = 1; j <= nb; j++) {
            const int row = least(equal, other + ONE);         // the letter belongs to a row of equal ones, or begins one
            equal = c->equal[j], other = c->other[j];
            const int above = least(equal, other), best = least(least(corner, above + ONLY_A), left + ONLY_B);
            const int here = letter == c->b[j - 1] ? row & ~7 : NEVER, change = (best | 7) + CHANGE - 6;
            w[j] = (uint8_t)((best & 7) | (row & 1) << 3);
            c->equal[j] = (uint16_t)here, c->other[j] = (uint16_t)change;
            corner = above, left = least(here, change);
        }
    }
    // Back from the end. Both ends are like letters that are equal
    int last = EQUAL, run = 2, skipped = 0;
    bool other = c->other[nb] + ONE < c->equal[nb];
    for (int i = na, j = nb; ; ) {
        const int here = way[i * pitch + j], step = (i || j) && other ? here & 6 : EQUAL;
        if (step == EQUAL) {
            // Between two letters that are the same, one text has two or more, the other none
            if (skipped > 1 && last == ONLY_B) a->more[i < na ? ia[i] : a->n]++;
            if (skipped > 1 && last == ONLY_A) b->more[j < nb ? ib[j] : b->n]++;
            run = last == EQUAL ? run + 1 : 1;
            if (run == 2) a->same[ia[i]]++, b->same[ib[j]]++;  // the one before was the first of a row
            if (!i || !j) return;
            if (run > 1) a->same[ia[i - 1]]++, b->same[ib[j - 1]]++;
        }
        skipped = step == EQUAL || step == OTHER ? 0 : last == EQUAL ? 1 : last == step && skipped ? skipped + 1 : 0;
        last = step;
        other = step == EQUAL ? here >> 3 : here & 1;
        i -= step != ONLY_B, j -= step != ONLY_A;
    }
}

static void colour(struct said_text *r, int others)            // others: that have their text already
{
    for (int a = 0, b; a < r->n; a = b) {                      // whole words
        bool gold = false;
        for (b = a; b == a || (b < r->n && r->text[b].cut < THAI_WORD); b++)
            gold |= r->state == SAID_DONE && !mark(&r->text[b]) && 2 * r->same[b] < others;
        for (int i = a; i < b; i++) r->text[i].tone = r->state == SAID_FAILED ? FADED : gold ? GOLD : WARM;
    }
}

// ---- where everything stands

static void set(struct said_text *r, int width)                // finds the lines
{
    const int n = thai_lines(r->text, r->n, r->width = width, r->begin, SAID_LINES);
    for (int k = n; k < SAID_LINES; k++) r->begin[k + 1] = r->n;                   // lines that are only kept free have no letters
    r->lines = most(1, n);
}

static int line_width(const struct said_text *r, int l) { return thai_width(r->text, r->begin[l], r->begin[l + 1]); }

static bool same_word(const struct said_text *r, int a, const struct said_text *like, int b)
{
    int k = 0;
    while (k < 4 && a + k < r->n && b + k < like->n && r->text[a + k].letter == like->text[b + k].letter) k++;
    return k == 4;
}

// How bad the lines of a text look. like: another engine's text, or NULL
static int ugly(const struct said_text *r, const struct said_text *like)
{
    int widest = 1, sum = 0;
    for (int l = 0; l < r->lines; l++) widest = most(widest, line_width(r, l));
    for (int l = 0; l < r->lines; l++) {
        // They should be equally long; the last one may be shorter, but not a single word
        const int less = 100 - line_width(r, l) * 100 / widest, bad = l < r->lines - 1 ? less : 2 * most(0, less - 60);
        sum += bad * bad;
        if (!l) continue;
        // None should begin within a word. And where the lines of both texts begin with the same word, one can compare them
        const int cut = r->text[r->begin[l]].cut;
        sum += cut < THAI_WORD ? 3000 : cut < THAI_SURE - 16 ? 200 : 0;
        if (like && !same_word(r, r->begin[l], like, like->begin[l])) sum += 400;
    }
    return sum;
}

// The best lines up to this width that do not make more of them
static void even(struct said_text *r, int width, const struct said_text *like)
{
    set(r, width);
    if (r->state == SAID_WAITS) return;                        // it still grows, and what is there already should stay where it is
    const int enough = r->lines;
    int best = width, least_bad = ugly(r, like);
    for (int percent = 98; percent >= 50; percent -= 2) {
        set(r, width * percent / 100);
        if (r->lines > enough) break;
        const int bad = ugly(r, like);
        if (bad <= least_bad) least_bad = bad, best = r->width;
    }
    set(r, best);
}

static bool written(const struct said_text *r) { return r->n && r->state != SAID_FAILED; }

// For names, notes and the room to the texts. There is always room for "00.0 s", because at first nobody knows how long an engine takes
static int column(const struct said *s)
{
    struct thai time[7];
    int wide = thai_width(time, 0, thai_read(time, 7, "00.0 s", 6)) * NOTE / THAI_EM;
    bool any = false;
    for (int i = 0; i < s->rows; i++) {
        const struct said_text *r = &s->row[i];
        wide = most(wide, most(thai_width(r->name, 0, r->names) * NAME, thai_width(r->note, 0, r->notes) * NOTE) / THAI_EM);
        any |= r->names || r->notes;
    }
    return any && !s->above ? least(px(s, wide + 750), s->w / 3) : 0;
}

static int height(const struct said *s)                        // of all texts together, in rows of the screen
{
    int all = 0;
    for (int i = 0; i < s->rows; i++) all += s->row[i].lines * LINE + (s->above ? HEAD : 0) + (i ? GAP : 0);
    return px(s, all);
}

static int widest_here(const struct said *s, int margin) { return (s->w - margin - s->left - s->column) * THAI_EM / s->em; }     // to the right margin

// A page of the same phrase shows a text already. That one stays where it is, and the others come to where there is room for them.
// false: that cannot be done
static bool stay(struct said *s, const struct said *before, int margin, int room)
{
    s->em = before->em, s->width = before->width;
    s->column = most(before->column, column(s));               // wider names and notes only reach further to the left
    s->left = before->left + before->column - s->column;
    const int widest = widest_here(s, margin);
    const struct said_text *like = NULL;
    for (int i = s->rows - 1; i >= 0; i--) if (written(&before->row[i])) like = &before->row[i];
    for (int i = 0; i < s->rows; i++) {
        struct said_text *r = &s->row[i];
        const struct said_text *old = &before->row[i];
        if (old->n) {
            set(r, old->width);
        } else if (r->n) {
            even(r, least(s->width, widest), like);
            if (r->lines > old->lines) even(r, widest, like);
        }
        r->lines = most(r->lines, old->lines);
    }
    return s->left >= margin / 2 && height(s) <= room;
}

static void fresh(struct said *s, int margin, int room)
{
    static const uint8_t sizes[] = { 60, 50, 42, 35, 30 };     // thousandths of the smaller side
    const int side = least(s->w, s->h), good = least(room, s->h * 56 / 100);       // so high a block still lets one see the picture
    int widest = 0, guess = 0;
    for (unsigned k = 0; k < sizeof sizes; k++) {
        int longest = 0;
        s->em = most(8, least(THAI_LARGEST, side * sizes[k] / 1000));
        s->column = column(s);
        widest = most(1, (s->w - 2 * margin - s->column) * THAI_EM / s->em);           // there may be no screen at all
        for (int i = 0; i < s->rows; i++) {
            struct said_text *r = &s->row[i];
            set(r, widest * 93 / 100);
            if (written(r) && r->state == SAID_DONE) longest = most(longest, r->lines);
            set(r, widest);
        }
        // A text that is still to come will be as long as the others, or as the phrase lets us think. The 93 above are for the one that is
        // a little longer: without them every 15th needs another line and pushes away what somebody is reading, with them every 40th
        const int lines = longest ? longest : least(SAID_LINES, most(1, (s->expect + widest * 9 / 10) / widest));
        guess = longest ? 0 : least(widest, s->expect * 13 / 10 / lines);          // somewhat more: its lines get filled one after the other
        for (int i = 0; i < s->rows; i++) if (s->row[i].state == SAID_WAITS) s->row[i].lines = most(s->row[i].lines, lines);
        if (height(s) <= good) break;
    }
    const struct said_text *like = NULL;
    s->width = 0;
    for (int i = 0; i < s->rows; i++) {
        struct said_text *r = &s->row[i];
        const int lines = r->lines;
        if (!r->n) continue;
        even(r, widest, like);
        r->lines = lines;
        if (written(r)) s->width = most(s->width, r->width), like = like ? like : r;
        for (int l = 0; l < SAID_LINES; l++) guess = most(guess, line_width(r, l));
    }
    s->left = most(margin, (s->w - s->column - px(s, guess)) / 2);                 // the block stands in the middle
    widest = widest_here(s, margin);
    for (int i = 0; i < s->rows; i++) {                        // a text that still grows may get longer than we think: its lines end at the margin, too
        struct said_text *r = &s->row[i];
        const int lines = r->lines;
        if (r->n && r->state == SAID_WAITS && r->width > widest) set(r, widest), r->lines = most(lines, r->lines);
    }
}

static void place(struct said *s, const struct said *before)
{
    const int margin = least(s->w, s->h) * 45 / 1000, room = s->h - s->top - s->bottom - margin;
    s->above = s->w <= s->h;
    if (!before || !before->width || !stay(s, before, margin, room)) fresh(s, margin, room);
    int all = height(s);
    while (all > room) {                                       // too much for this screen: the longest text loses its end
        struct said_text *r = s->row;
        for (int i = 1; i < s->rows; i++) if (s->row[i].lines > r->lines) r = &s->row[i];
        if (r->lines == 1) break;
        r->lines--;
        all -= px(s, LINE);
    }
    int y = s->h - s->bottom - most(margin / 2, s->above ? 0 : px(s, 430)) - all;  // 430: a note may stand lower than the last line
    s->plate.x = 0, s->plate.w = s->w;
    s->plate.y = most(0, least(s->h - 1, y - px(s, 2600))), s->plate.h = s->h - s->plate.y;
    for (int i = 0; i < s->rows; i++) {
        struct said_text *r = &s->row[i];
        if (s->above) y += px(s, HEAD);
        r->y = y + px(s, BASE);
        y += px(s, r->lines * LINE + GAP);
    }
}

// ---- drawing the plate

static void ink(struct said *s, const struct thai *t, int a, int b, int size, int x, int y)
{
    thai_ink(&s->plate, s->work, size, x * 256, (y - s->plate.y) * 256, t, a, b);
}

static void bar(struct said *s, int x, int y, int w, int h, int cover, int tone)
{
    for (int row = most(0, y - s->plate.y); row < least(s->plate.h, y - s->plate.y + h); row++)
        for (int k = most(0, x); k < least(s->w, x + w); k++) {
            uint16_t *px = &s->plate.px[row * s->plate.w + k];
            *px = (uint16_t)((*px & 255) | tone << 14 | cover << 8);
        }
}

static void progress(struct said *s, const struct said_text *r)
{
    const int x = s->left + s->column, y = r->y - px(s, 300), long_ = px(s, 6000), high = most(2, px(s, 90));
    const int done = long_ * most(0, least(r->part, 1000)) / 1000;
    bar(s, x, y, done, high, 63, ICE);
    bar(s, x + done, y, long_ - done, high, 18, FADED);
}

static int fitting(const struct said *s, const struct thai *t, int n, int size)        // so many letters do not reach into the text
{
    while (n && !s->above && thai_width(t, 0, n) * size / THAI_EM > s->column - px(s, 300)) n--;
    return n;
}

static void names(struct said *s, const struct said_text *r)
{
    const int name = s->em * NAME / THAI_EM, note = s->em * NOTE / THAI_EM;
    int x = s->left, y = r->y - (s->above ? px(s, 1320) : 0);
    ink(s, r->name, 0, fitting(s, r->name, r->names, name), name, x, y);
    if (s->above) x += thai_width(r->name, 0, r->names) * name / THAI_EM + px(s, 350);
    else y += px(s, 720);
    ink(s, r->note, 0, fitting(s, r->note, r->notes, note), note, x, y);
}

static void one_line(struct said *s, struct said_text *r, int l)
{
    const int x = s->left + s->column, y = r->y + px(s, l * LINE);
    int a = r->n ? r->begin[l] : 0, b = r->n ? r->begin[l + 1] : 0;
    bool there = r->n && l < SAID_LINES && a < r->n;
    // The end did not find room, or there is more to come
    if (there && (b < r->n ? l == r->lines - 1 : r->state == SAID_WAITS || r->n == SAID_LETTERS)) {
        struct thai dots[2];
        int n = thai_read(dots, 2, "\xe2\x80\xa6", 3);
        dots[0].tone = FADED;
        while (b < r->n && b > a + 1 && thai_width(r->text, a, b) + thai_width(dots, 0, n) > r->width) b--;
        ink(s, dots, 0, n, s->em, x + px(s, thai_width(r->text, a, b)), y);
    }
    if (there) ink(s, r->text, a, b, s->em, x, y);
    for (int i = a; there && i <= b && r->state == SAID_DONE; i++) {               // where most of the others have more
        if (2 * r->more[i] <= s->others || (i == b && b < r->n)) continue;
        const int wide = most(2, px(s, 60));
        const int at = i == a ? -90 : i < r->n ? r->text[i].x - r->text[a].x : thai_width(r->text, a, b) + 60;
        bar(s, x + px(s, at) - wide / 2, y - px(s, 700), wide, px(s, 860), 63, GOLD);
    }
    if (r->state == SAID_WAITS && !r->n && !l) progress(s, r);
}

// ---- a page

static int reach(const struct said *s) { return px(s, 260); }

static int light(const struct said *s, int y)                  // it gets darker towards the texts, from row to row: how much is left
{
    const int part = least(y * 256 / most(1, px(s, 4000)), 256), soft = part * part * (768 - 2 * part) >> 16;
    return 256 - soft * 150 / 256;
}

static size_t plate_size(int w, int h) { return ((size_t)w * (size_t)h * sizeof(uint16_t) + 15) & ~(size_t)15; }

size_t said_size(int w, int h)
{
    const size_t halo = thai_halo_work(w, AT_ONCE, THAI_LARGEST), letters = thai_work(THAI_LARGEST);
    const size_t all = plate_size(w, h) + (halo > letters ? halo : letters);
    return all > sizeof(struct compare) ? all : sizeof(struct compare);
}

void said_begin(struct said *s, void *memory, int w, int h, int top, int bottom, const struct said_row *row, int rows, float seconds,
                const struct said *before)
{
    memset(s, 0, sizeof *s);
    s->w = w, s->h = h, s->top = top, s->bottom = bottom;
    s->plate.px = memory;
    s->work = (uint8_t *)memory + plate_size(w, h);
    s->plate.colour[WARM] = 0xf4ecd8, s->plate.colour[GOLD] = 0xffd257, s->plate.colour[ICE] = 0x9ee6ff, s->plate.colour[FADED] = 0xb4c8e0;
    s->rows = w < 64 || h < 64 ? 0 : most(0, least(rows, SAID_ROWS)), s->others = -1;
    s->expect = seconds > 0 && seconds < 600 ? (int)(seconds * 5500) : 0;          // Thai read aloud: 5.2 times the size in a second
    for (int i = 0; i < s->rows; i++) {
        struct said_text *r = &s->row[i];
        const char *text = row[i].text ? row[i].text : "", *name = row[i].name ? row[i].name : "", *note = row[i].note ? row[i].note : "";
        r->state = row[i].state, r->part = row[i].part;
        s->others += r->state == SAID_DONE;
        r->n = thai_read(r->text, SAID_LETTERS + 1, text, strlen(text));
        r->names = thai_read(r->name, SAID_NAME + 1, name, strlen(name));
        r->notes = thai_read(r->note, SAID_NAME + 1, note, strlen(note));
        for (int k = 0; k < r->names; k++) r->name[k].tone = ICE;
        for (int k = 0; k < r->notes; k++) r->note[k].tone = FADED;
    }
    if (before && (before->w != w || before->h != h || before->rows != s->rows)) before = NULL;
    place(s, before);
}

bool said_step(struct said *s)
{
    struct plate *p = &s->plate;
    int k = s->step++;
    if (!s->rows) return false;
    for (int a = 0; a < s->rows; a++)
        for (int b = a + 1; b < s->rows; b++)
            if (!k--) {
                if (s->row[a].state == SAID_DONE && s->row[b].state == SAID_DONE) compare(&s->row[a], &s->row[b], (void *)p->px);
                return true;
            }
    if (!k--) {
        for (int i = 0; i < s->rows; i++) colour(&s->row[i], s->others);
        return true;
    }
    const int bands = (p->h + AT_ONCE - 1) / AT_ONCE;
    if (k < bands) {
        const int y = k * AT_ONCE;
        memset(p->px + (size_t)y * (size_t)p->w, 0, (size_t)least(AT_ONCE, p->h - y) * (size_t)p->w * sizeof *p->px);
        return true;
    }
    k -= bands;
    for (int i = 0; i < s->rows; i++) {
        struct said_text *r = &s->row[i];
        if (k < r->lines) {
            if (!k) names(s, r);
            one_line(s, r, k);
            return true;
        }
        k -= r->lines;
    }
    const int y0 = k * AT_ONCE, y1 = least(y0 + AT_ONCE, p->h);
    if (y0 >= p->h) return false;
    thai_halo(p, s->work, reach(s), 205, y0, y1);
    for (int y = y0; y < y1; y++) thai_shade(p, y, light(s, y));
    return y1 < p->h;
}

void said_part(struct said *s, int row, int part)
{
    if (row < 0 || row >= s->rows || s->row[row].state != SAID_WAITS || s->row[row].n) return;
    s->row[row].part = part;
    progress(s, &s->row[row]);
}

void said_draw(const struct said *s, uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int strength)
{
    if (s->rows) thai_draw(&s->plate, to, pitch_bytes, width, y0, y1, strength);
}
