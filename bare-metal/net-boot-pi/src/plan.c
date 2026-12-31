#include "plan.h"
#include <string.h>

const char *const piece_name[PIECES] = { "kernel", "tree", "root" };

struct words { const char *at; size_t n; };                    // a piece of a line, without an end of its own

static bool is(struct words w, const char *what) { return w.n == strlen(what) && !memcmp(w.at, what, w.n); }
static bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

static struct words trim(struct words w)
{
    while (w.n && space(*w.at)) w.at++, w.n--;
    while (w.n && space(w.at[w.n - 1])) w.n--;
    return w;
}

static struct words cut(struct words *rest, char at)           // what stands before the next "at", which goes away, too
{
    struct words w = { rest->at, 0 };
    while (w.n < rest->n && rest->at[w.n] != at) w.n++;
    const size_t gone = w.n + (w.n < rest->n);
    rest->at += gone;
    rest->n -= gone;
    return trim(w);
}

static bool name(char *to, size_t most, struct words w, const char *also)      // letters, digits, and these
{
    if (!w.n || w.n > most || *w.at == '.') return false;
    for (size_t i = 0; i < w.n; i++) {
        const char c = w.at[i];
        if (!((c | 32) >= 'a' && (c | 32) <= 'z') && !(c >= '0' && c <= '9') && !(c && strchr(also, c))) return false;
    }
    memcpy(to, w.at, w.n);
    to[w.n] = 0;
    return true;
}

static bool number(uint32_t *to, struct words w, uint32_t most)
{
    uint32_t v = 0;
    if (!w.n || w.n > 9) return false;
    for (size_t i = 0; i < w.n; i++) {
        if (w.at[i] < '0' || w.at[i] > '9') return false;
        v = v * 10 + (uint32_t)(w.at[i] - '0');
    }
    *to = v;
    return v && v <= most;
}

bool hex_read(uint8_t *to, size_t n, const char *from, size_t length)
{
    if (length != 2 * n) return false;
    for (size_t i = 0; i < length; i++) {
        const char c = from[i], low = (char)(c | 32);
        const int v = c >= '0' && c <= '9' ? c - '0' : low >= 'a' && low <= 'f' ? low - 'a' + 10 : -1;
        if (v < 0) return false;
        to[i / 2] = (uint8_t)(to[i / 2] << 4 | v);
    }
    return true;
}

static bool host(struct settings *s, struct words w)
{
    struct words port = w, address = cut(&port, ':');
    uint32_t n = PORT;
    if (address.n < w.n && !number(&n, port, 65535)) return false;
    s->port = n;
    return name(s->host, HOST_LONGEST, address, ".-");
}

static bool has(struct words w, char c)                        // Circle has no memchr
{
    while (w.n && *w.at != c) w.at++, w.n--;
    return w.n;
}

static bool any(char *to, size_t least, size_t most, struct words w)            // whatever a person may have chosen
{
    if (w.n < least || w.n > most || has(w, 0)) return false;
    memcpy(to, w.at, w.n);
    to[w.n] = 0;
    return true;
}

static bool country(char *to, struct words w)
{
    if (w.n != 2) return false;
    for (int i = 0; i < 2; i++) {
        to[i] = (char)(w.at[i] & ~32);
        if (to[i] < 'A' || to[i] > 'Z') return to[0] = 0, false;
    }
    return true;
}

void settings_read(struct settings *s, const char *text, size_t n)
{
    memset(s, 0, sizeof *s);
    s->port = PORT;
    s->keep = true;
    struct words all = { text, n };
    if (n >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) all.at += 3, all.n -= 3;     // an editor of Windows may begin so
    for (int line = 1; all.n; line++) {
        struct words value = cut(&all, '\n');
        struct words rest = value, what = cut(&rest, '=');
        const bool wifi = what.n > 5 && !memcmp(what.at, "wifi_", 5);
        if (!wifi) {                                           // in a password a # is a #
            value = cut(&value, '#');
            rest = value, what = cut(&rest, '=');
        }
        const bool said = has(value, '=');
        value = trim(rest);
        if (!what.n || (said && !value.n && (wifi || is(what, "server") || is(what, "system") || is(what, "key")))) continue;  // empty: not said
        bool ok = false;
        if (is(what, "server")) ok = host(s, value);
        else if (is(what, "system")) ok = name(s->system, NAME_LONGEST, value, "-_.");
        else if (is(what, "key")) ok = s->has_key = hex_read(s->key, sizeof s->key, value.at, value.n);
        else if (is(what, "keep")) ok = !(s->keep = !is(value, "no")) || is(value, "yes") || !value.n;
        else if (is(what, "usb")) ok = (s->slow_usb = is(value, "slow")) || is(value, "fast") || !value.n;
        else if (is(what, "wifi_name")) ok = any(s->wifi_name, 1, WIFI_NAME_LONGEST, value);
        else if (is(what, "wifi_password")) ok = any(s->wifi_password, 8, WIFI_PASSWORD_LONGEST, value);
        else if (is(what, "wifi_country")) ok = country(s->wifi_country, value);
        if ((ok && said) || *s->wrong) continue;
        static const char says[] = "line ";
        memcpy(s->wrong, says, sizeof says - 1);
        size_t at = sizeof says - 1;
        if (line >= 100) s->wrong[at++] = (char)('0' + line / 100 % 10);
        if (line >= 10) s->wrong[at++] = (char)('0' + line / 10 % 10);
        s->wrong[at++] = (char)('0' + line % 10);
        s->wrong[at++] = ':';
        s->wrong[at++] = ' ';
        if (!said) what.at = "a line without =", what.n = 16;  // it may be a password: this goes to the monitor
        for (size_t i = 0; i < what.n && i < 30; i++) s->wrong[at++] = what.at[i] >= ' ' && what.at[i] < 127 ? what.at[i] : '?';
    }
}

bool plan_on_trial(const struct plan *p)
{
    for (struct words all = { p->words, strlen(p->words) }; all.n; ) {
        const struct words w = cut(&all, ' ');
        if (w.n > 9 && !memcmp(w.at, "claw.try=", 9)) return true;
    }
    return false;
}

const char *plan_read(struct plan *p, const char *text, size_t n)
{
    enum { MOST = 200 << 20 };
    static const char foreign[] = "the server sent something that is no plan";
    memset(p, 0, sizeof *p);
    if (n > PLAN_LONGEST) return foreign;
    struct words all = { text, n };
    if (!is(cut(&all, '\n'), "net-boot-pi 1")) return foreign;
    bool kind = false, watchdog = false;
    while (all.n) {
        const size_t before = (size_t)(all.at - text);
        struct words line = cut(&all, '\n');
        const struct words what = cut(&line, ' ');
        line = trim(line);
        if (is(what, "signature")) {                           // the last line
            if (all.n || !hex_read(p->signature, sizeof p->signature, line.at, line.n)) return foreign;
            p->is_signed = before;
            break;
        }
        if (is(what, "system")) {
            if (*p->system || !name(p->system, NAME_LONGEST, line, "-_.")) return foreign;
        } else if (is(what, "version")) {
            if (*p->version || !name(p->version, VERSION_LONGEST, line, "-_.+")) return foreign;
        } else if (is(what, "kind")) {
            if (kind || !(is(line, "bare-metal") || is(line, "linux"))) return foreign;
            kind = true;
            p->linux_system = is(line, "linux");
        } else if (is(what, "watchdog")) {
            if (watchdog || !(is(line, "on") || is(line, "off"))) return foreign;
            watchdog = true;
            p->watchdog = is(line, "on");
        } else if (is(what, "words")) {
            if (*p->words || !line.n || line.n > WORDS_LONGEST) return foreign;
            for (size_t i = 0; i < line.n; i++)
                if (line.at[i] < ' ' || line.at[i] > '~') return foreign;
            memcpy(p->words, line.at, line.n);
        } else {
            int i = 0;
            while (i < PIECES && !is(what, piece_name[i])) i++;
            if (i == PIECES || p->piece[i].size) return foreign;               // a word from a later version may be an important one
            const struct words size = cut(&line, ' ');
            line = trim(line);
            if (!number(&p->piece[i].size, size, MOST) || !hex_read(p->piece[i].sum, 32, line.at, line.n)) return foreign;
        }
    }
    if (!*p->system || !kind || !watchdog || !p->piece[KERNEL].size) return "the plan is not complete";
    if (p->linux_system ? !p->piece[TREE].size || !*p->words : p->piece[TREE].size || p->piece[ROOT].size || *p->words) return "the plan does not fit its kind of system";
    return NULL;
}

// ---- the device tree. Its form: Devicetree Specification 0.4, chapter 5

static uint32_t get(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }

const char *tree_fill(uint8_t *t, size_t n, const struct tree_values *v)
{
    enum { BEGIN = 1, END, PROPERTY, NOTHING, LAST = 9, CHOSEN = 1, MEMORY = 2 };
    static const char bad[] = "the device tree is damaged";
    if (n < 40 || get(t) != 0xd00dfeed || get(t + 4) > n) return bad;
    n = get(t + 4);
    const size_t names = get(t + 12), names_n = get(t + 32), from = get(t + 8), size = get(t + 36);
    if (names > n || names_n > n - names || from > n || size > n - from || from % 4 || size % 4) return bad;
    const uint8_t *const structure = t + from;
    int depth = 0, in = 0, words = 0, memory = 0, root = 0;
    for (size_t at = 0; at + 4 <= size; ) {
        const uint32_t what = get(structure + at);
        at += 4;
        if (what == BEGIN) {
            const char *name = (const char *)structure + at;
            const size_t length = strnlen(name, size - at);
            if (length == size - at) return bad;
            if (++depth == 2) in = !strcmp(name, "chosen") ? CHOSEN : !strncmp(name, "memory@", 7) ? MEMORY : 0;
            at += (length + 4) & ~(size_t)3;
        } else if (what == END) {
            if (!depth--) return bad;
            if (depth < 2) in = 0;
        } else if (what == PROPERTY) {
            if (size - at < 8) return bad;
            const size_t length = get(structure + at), name_at = get(structure + at + 4);
            uint8_t *value = t + from + at + 8;
            at += 8;
            if (length > size - at || name_at >= names_n) return bad;
            const char *name = (const char *)t + names + name_at;
            if (strnlen(name, names_n - name_at) == names_n - name_at) return bad;
            at += (length + 3) & ~(size_t)3;
            if (depth != 2 || !in) continue;
            if (in == MEMORY && !strcmp(name, "reg") && length >= 8) {
                memset(value, 0, length);                      // it begins at 0
                put(value + 4, v->memory);
                memory++;
            } else if (in == CHOSEN && !strcmp(name, "bootargs")) {
                if (strlen(v->words) >= length) return "there is not enough room for the words in the device tree";
                memset(value, 0, length);
                memcpy(value, v->words, strlen(v->words));
                words++;
            } else if (in == CHOSEN && length == 4 && (!strcmp(name, "linux,initrd-start") || !strcmp(name, "linux,initrd-end"))) {
                put(value, name[13] == 's' ? v->root_from : v->root_to);
                root++;
            }
        } else if (what == LAST) {
            return depth ? bad : words == 1 && memory == 1 && root == (v->root_to ? 2 : 0) ? NULL : "the device tree has no room for what this loader wants to say";
        } else if (what != NOTHING) {
            return bad;
        }
    }
    return bad;
}
