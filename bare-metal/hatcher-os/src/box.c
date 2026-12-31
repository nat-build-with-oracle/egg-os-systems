#include "box.h"
#include "text.h"
#include <string.h>

_Static_assert(sizeof(struct note) == 256 && sizeof(struct line) == 128, "whole lines of the cache, and no gap that nobody writes");
static const char mark[] = "HATCHOS1";

uint32_t box_sum(const void *of, size_t n)
{
    uint32_t s = 2166136261u;
    for (const uint8_t *b = of; n--; b++) s = (s ^ *b) * 16777619u;
    return s;
}

static bool letter(char c) { return c >= ' ' && c < 127; }

static bool ends(const char *s, size_t room)                   // a text that has its 0, and nothing but letters
{
    while (room && letter(*s)) s++, room--;
    return room && !*s;
}

static void copy(char *to, size_t room, const char *from)
{
    size_t n = 0;
    for (; from && *from && n < room - 1; from++) to[n++] = letter(*from) ? *from : '?';
    memset(to + n, 0, room - n);
}

void note_write(struct note *n, uint32_t run, enum left what, uint32_t seconds, const char *who, const char *version, const char *words)
{
    struct note new;
    memcpy(new.mark, mark, sizeof new.mark);
    new.run = run, new.left = what, new.seconds = seconds;
    copy(new.who, sizeof new.who, who), copy(new.version, sizeof new.version, version), copy(new.words, sizeof new.words, words);
    box_clean(new.words);
    new.sum = box_sum(&new, offsetof(struct note, sum));
    memcpy(n, &new, sizeof new);
}

bool note_good(const struct note *n)
{
    return !memcmp(n->mark, mark, sizeof n->mark) && n->sum == box_sum(n, offsetof(struct note, sum)) && n->left > LEFT_NOTHING && n->left <= LEFT_STUCK && ends(n->who, sizeof n->who) &&
           ends(n->version, sizeof n->version) && ends(n->words, sizeof n->words);
}

void line_write(struct line *l, uint32_t run, uint32_t number, const char *text, size_t n)
{
    struct line new;
    memset(&new, 0, sizeof new);
    if (n > sizeof new.text - 1) n = sizeof new.text - 1;
    for (size_t i = 0; i < n; i++) new.text[i] = letter(text[i]) ? text[i] : '?';
    box_clean(new.text);
    new.run = run, new.number = number, new.length = (uint16_t)strlen(new.text);
    new.sum = box_sum(&new, offsetof(struct line, sum));
    memcpy(l, &new, sizeof new);
}

bool line_good(const struct line *l, uint32_t run)
{
    return l->run == run && l->length < sizeof l->text && l->sum == box_sum(l, offsetof(struct line, sum)) && ends(l->text, sizeof l->text) && strlen(l->text) == l->length;
}

const struct line *line_after(const struct box *b, uint32_t run, int64_t number)
{
    const struct line *best = NULL;
    for (int i = 0; i < BOX_LINES; i++) {
        const struct line *l = &b->lines[i];
        if (line_good(l, run) && l->number > number && l->number % BOX_LINES == (uint32_t)i && (!best || l->number < best->number)) best = l;
    }
    return best;
}

// ---- addresses

static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool hex(char c) { return digit(c) || ((c | 32) >= 'a' && (c | 32) <= 'f'); }

static size_t ip(const char *s)                                // so many letters are an address like 192.0.2.1; 0: none begins here
{
    const char *p = s;
    for (int part = 0; part < 4; part++) {
        if (part && *p++ != '.') return 0;
        const char *from = p;
        while (digit(*p) && p - from < 4) p++;
        if (p == from || p - from > 3) return 0;
    }
    return digit(*p) || (*p == '.' && digit(p[1])) ? 0 : (size_t)(p - s);
}

static size_t mac(const char *s)                               // 00:00:5e:00:53:01, or with - in it
{
    for (int i = 0; i < 6; i++) {
        if (i && s[3 * i - 1] != s[2]) return 0;
        if (!hex(s[3 * i]) || !hex(s[3 * i + 1]) || (i < 5 && s[3 * i + 2] != ':' && s[3 * i + 2] != '-')) return 0;
    }
    return hex(s[17]) ? 0 : 17;
}

void box_clean(char *text)
{
    char *to = text, before = ' ';
    for (const char *from = text; *from; ) {
        const bool begins = !hex(before) && before != '.' && before != ':';
        const size_t a = begins ? ip(from) : 0, m = begins && !a ? mac(from) : 0;
        if (a || m) {
            memcpy(to, a ? "x.x.x.x" : "xx:xx", a ? 7 : 5);
            to += a ? 7 : 5, from += a + m, before = 'x';
        } else {
            before = *to++ = *from++;
        }
    }
    *to = 0;
}

// ---- why

void why(char *to, size_t size, const struct note *b, bool chip_says, uint32_t rsts)
{
    // What the bits mean is from Linux and from the firmware's author. So a note that we have written ourselves counts for more, and if the chip says something else, both stand there.
    // An ordered restart uses the watchdog, too. After a loss of power "power" is there alone; with the watchdog's bit beside it, that one came later
    const bool watchdog = chip_says && rsts & CHIP_WATCHDOG, power = chip_says && !watchdog && rsts & CHIP_POWER;
    const char *const but = power ? ". But the chip says power" : "";
    switch (b ? (enum left)b->left : LEFT_NOTHING) {
    case LEFT_ORDER: text(to, size, "order: %s, after %u s of %s%s", b->words, b->seconds, b->who, but); return;
    case LEFT_BUTTON: text(to, size, "button: %s, after %u s of %s%s", b->words, b->seconds, b->who, but); return;
    case LEFT_CRASH: text(to, size, "crash of %s after %u s: %s%s", b->who, b->seconds, b->words, but); return;
    case LEFT_STUCK: text(to, size, "stuck: %s, after %u s of %s%s", b->words, b->seconds, b->who, but); return;
    case LEFT_RUNNING:
        if (watchdog) text(to, size, "watchdog: %s hung after %u s", b->who, b->seconds);
        else if (power) text(to, size, "power, gone for a moment only: %s had run for %u s", b->who, b->seconds);
        else text(to, size, "unknown: %s had run for %u s, and the chip does not say what ended it", b->who, b->seconds);
        return;
    case LEFT_NOTHING: break;
    }
    if (watchdog) text(to, size, "watchdog, or an order to another system: what ran before has left no note");
    else if (power) text(to, size, "power");
    else if (chip_says) text(to, size, "unknown: the chip says %x, and there is no note", rsts);
    else text(to, size, "unknown, perhaps the power: there is no note, and the chip does not say");
}
