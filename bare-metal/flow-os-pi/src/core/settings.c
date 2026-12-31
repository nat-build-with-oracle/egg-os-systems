// flow.txt: lines of "name = value", as people write them with any editor. What makes no sense gets reported, and the default stays.
#include "core.h"
#include <string.h>

struct words { const char *at; size_t n; };                    // a piece of the file

static const char *find(const char *at, char c, size_t n)      // memchr: Circle has none
{
    for (; n; at++, n--)
        if (*at == c) return at;
    return NULL;
}

static struct words trimmed(const char *at, size_t n)
{
    while (n && (unsigned char)*at <= ' ') at++, n--;
    while (n && (unsigned char)at[n - 1] <= ' ') n--;
    return (struct words){ at, n };
}

size_t line_end(const char *at, size_t n, size_t *next)
{
    size_t i = 0;
    while (i < n && at[i] != '\n' && at[i] != '\r') i++;
    *next = i + (i < n) + (i + 1 < n && at[i] == '\r' && at[i + 1] == '\n');
    return i;
}

static bool is(struct words w, const char *s)
{
    if (strlen(s) != w.n) return false;
    for (size_t i = 0; i < w.n; i++)
        if ((w.at[i] >= 'A' && w.at[i] <= 'Z' ? w.at[i] + 32 : w.at[i]) != s[i]) return false;
    return true;
}

static bool copy(char *to, size_t size, struct words w)        // false: it is too long
{
    if (w.n >= size) return false;
    memcpy(to, w.at, w.n);
    to[w.n] = 0;
    return true;
}

static bool number(struct words *w, int low, int high, int *to)                    // takes it from the beginning of w
{
    bool negative = w->n && *w->at == '-';
    size_t i = negative;
    int v = 0;
    for (; i < w->n && i < 8 && w->at[i] >= '0' && w->at[i] <= '9'; i++) v = v * 10 + w->at[i] - '0';
    if (i == negative) return false;
    if (negative) v = -v;
    w->at += i, w->n -= i;
    if (v < low || v > high) return false;
    *to = v;
    return true;
}

static bool choice(struct words w, const char *no, const char *yes, bool *to)
{
    if (!is(w, no) && !is(w, yes)) return false;
    *to = is(w, yes);
    return true;
}

static bool size(struct words w, struct settings *s)           // 1280x720
{
    int width, height;
    if (!number(&w, 640, 1920, &width) || !w.n || (*w.at | 32) != 'x') return false;
    w.at++, w.n--;
    if (!number(&w, 400, 1200, &height) || w.n) return false;
    s->width = width & ~7;
    s->height = height & ~1;
    return true;
}

static bool plain(struct words w, char more)                   // letters, digits, "-" inside of it, and this
{
    for (size_t i = 0; i < w.n; i++) {
        char c = w.at[i] | 32;
        if (!(c >= 'a' && c <= 'z') && !(w.at[i] >= '0' && w.at[i] <= '9') && w.at[i] != more && (w.at[i] != '-' || !i || i == w.n - 1)) return false;
    }
    return w.n;
}

static bool host(struct words w, struct settings *s) { return plain(w, '-') && *w.at != '-' && w.at[w.n - 1] != '-' && copy(s->name, sizeof s->name, w); }

static bool country(struct words w, struct settings *s)
{
    if (w.n != 2) return !w.n;                                 // empty: none
    char a = w.at[0] & ~32, b = w.at[1] & ~32;
    if (a < 'A' || a > 'Z' || b < 'A' || b > 'Z') return false;
    s->wifi_country[0] = a, s->wifi_country[1] = b;
    return true;
}

static bool keyboard(struct words w, struct settings *s)
{
    static const char known[][3] = { "US", "UK", "DE", "ES", "FR", "IT", "DV" };
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        if (w.n != 2 || (w.at[0] & ~32) != known[i][0] || (w.at[1] & ~32) != known[i][1]) continue;
        memcpy(s->keyboard, known[i], sizeof s->keyboard);
        return true;
    }
    return false;
}

static bool microphone(struct words w, struct settings *s)
{
    static const char *const known[] = { "auto", "usb", "hat" };                   // in the order of MICROPHONE_...
    for (int i = 0; i < 3; i++)
        if (is(w, known[i])) return s->microphone = i, true;
    return false;
}

static bool says(struct words w, struct settings *s)
{
    static const char *const known[] = { "off", "jack", "home", "hat" };           // in the order of VOICE_...
    for (int i = 0; i < 4; i++)
        if (is(w, known[i])) return s->says = i, true;
    return false;
}

static struct words until(struct words *w, const char *ends)   // takes away what comes before one of these, or everything
{
    size_t n = 0;
    while (n < w->n && !find(ends, w->at[n], strlen(ends))) n++;
    struct words before = { w->at, n };
    w->at += n, w->n -= n;
    return before;
}

static const char *send_to(struct words w, struct settings *s) // NAME http://HOST[:PORT][/PATH]
{
    static const char wrong[] = "needs a name and an address, like: mac http://192.168.7.20:6414";
    enum { MOST = sizeof s->send_to / sizeof *s->send_to };
    if (!w.n) return NULL;                                     // empty: nobody
    struct recipient r = { .port = 80, .path = "/v1/audio/transcriptions" };
    struct words name = until(&w, " \t"), start;
    w = trimmed(w.at, w.n);
    start = until(&w, "/");
    if (is(start, "https:")) return "takes only http://, not https://";
    if (!plain(name, '-') || !copy(r.name, sizeof r.name, name) || !is(start, "http:") || w.n < 3 || w.at[1] != '/') return wrong;
    w.at += 2, w.n -= 2;
    start = until(&w, ":/");
    if (!plain(start, '.') || !copy(r.host, sizeof r.host, start)) return wrong;
    if (w.n && *w.at == ':') {
        w.at++, w.n--;
        if (!number(&w, 1, 65535, &r.port)) return wrong;
    }
    if (w.n && *w.at != '/') return wrong;
    for (size_t i = 0; i < w.n; i++)
        if (w.at[i] <= ' ' || w.at[i] > '~') return wrong;
    if (w.n > 1 && !copy(r.path, sizeof r.path, w)) return "has a path that is too long";
    for (int i = 0; i < MOST; i++) {
        if (*s->send_to[i].name && strcmp(s->send_to[i].name, r.name)) continue;
        s->send_to[i] = r;                                     // the same name again: the last one counts
        return NULL;
    }
    return "is one too many: there is room for 3";
}

static bool base64(struct words w, uint8_t *to, size_t n)      // exactly so many bytes, a multiple of 3
{
    if (w.n != n / 3 * 4) return false;
    for (size_t i = 0; i < w.n; i++) {
        const char c = w.at[i];
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) return false;
        const size_t at = i / 4 * 3 + i % 4;                   // 6 bits: they end in this byte, or in the one before it as well
        if (i % 4) to[at - 1] |= (uint8_t)(v >> (6 - i % 4 * 2));
        if (i % 4 != 3) to[at] = (uint8_t)(v << (2 + i % 4 * 2));
    }
    return true;
}

static const char *ssh_key(struct words w, struct settings *s, bool update)        // ssh-ed25519 AAAA... NAME, as it stands in a file .pub
{
    static const char kind[] = SSH_KEY_HEAD;                   // the digits say it once more
    enum { HEAD = sizeof kind - 1, MOST = sizeof s->ssh_key / sizeof *s->ssh_key - 1 };
    if (!w.n) return NULL;                                     // empty: nobody
    uint8_t all[HEAD + 32];
    if (*w.at == '-') return "is the secret half of a key. Here goes the line in the file .ssh/id_ed25519.pub";
    if (!is(until(&w, " \t"), "ssh-ed25519")) return "needs a key that begins with ssh-ed25519. \"ssh-keygen -t ed25519\" makes one";
    w = trimmed(w.at, w.n);
    if (!base64(until(&w, " \t"), all, sizeof all) || memcmp(all, kind, HEAD)) return "is broken. It has to be the whole line of the file .ssh/id_ed25519.pub";
    int same = 0;                                              // of this kind
    struct ssh_key *both = NULL;                               // one key for both
    for (int i = 0; i < s->ssh_keys; i++) {
        struct ssh_key *k = &s->ssh_key[i];
        if (!memcmp(k->key, all + HEAD, sizeof k->key) && k->update != update && !both) both = k;
        same += k->update == update;
    }
    if (update && same) return "is one too many: there is room for 1";             // a known key, too: else four more would fit behind it, and there is no place for the last
    if (both) return both->update = true, NULL;
    if (same == MOST) return "is one too many: there is room for 4";
    struct ssh_key *k = &s->ssh_key[s->ssh_keys++];
    k->update = update;
    memcpy(k->key, all + HEAD, sizeof k->key);
    w = trimmed(w.at, w.n);
    if (w.n) text(k->name, sizeof k->name, "%.*s", (int)(w.n < sizeof k->name ? w.n : sizeof k->name - 1), w.at);
    else text(k->name, sizeof k->name, "key %d", s->ssh_keys);
    int n = 0;
    bool readable = false;
    for (const char *c = k->name; *c; c++) {                   // it will stand in the log, which has no other letters than these
        if ((*c & 0xc0) == 0x80) continue;                     // the rest of one from another alphabet
        readable |= (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
        k->name[n++] = *c < ' ' || *c > '~' ? '?' : *c;
    }
    k->name[n] = 0;
    if (!readable) text(k->name, sizeof k->name, "key %d", s->ssh_keys);
    return NULL;
}

static bool whole(struct words w, int low, int high, int *to)
{
    int v;
    if (!number(&w, low, high, &v) || w.n) return false;
    *to = v;
    return true;
}

bool number_read(const char *s, int low, int high, int *to) { return whole((struct words){ s, strlen(s) }, low, high, to); }

// What is wrong with this line? NULL: nothing
static const char *line(struct settings *s, struct words w)
{
    const char *equals = find(w.at, '=', w.n);
    if (!equals) return "has no \"=\"";
    struct words key = trimmed(w.at, (size_t)(equals - w.at)), value = trimmed(equals + 1, w.n - 1 - (size_t)(equals - w.at));
    if (value.n >= 2 && *value.at == '"' && value.at[value.n - 1] == '"') value.at++, value.n -= 2;                // keeps blanks at its ends
    if (is(key, "wifi_name")) return copy(s->wifi_name, sizeof s->wifi_name, value) ? NULL : "is too long: a network has at most 32 characters";
    if (is(key, "wifi_password")) {
        if (value.n && (value.n < 8 || value.n > 63)) return "needs a password of 8 to 63 characters";
        return copy(s->wifi_password, sizeof s->wifi_password, value) ? NULL : "is too long";
    }
    if (is(key, "wifi_country")) return country(value, s) ? NULL : "needs two letters, for example TH";
    if (is(key, "name")) return host(value, s) ? NULL : "takes letters, digits and \"-\", at most 30";
    if (is(key, "screen")) return size(value, s) ? NULL : "needs a size from 640x400 to 1920x1200, for example 1280x720";
    if (is(key, "fps")) return whole(value, 1, 60, &s->fps) ? NULL : "needs a number from 1 to 60";
    if (is(key, "gain")) return whole(value, -20, 40, &s->gain) ? NULL : "needs a number from -20 to 40 (dB)";
    if (is(key, "look")) {
        if (!choice(value, "porthole", "voice", &s->voice)) return "is \"porthole\" or \"voice\"";
        s->outward = s->voice;                                 // as in its original, if no "bars" comes behind it
        return NULL;
    }
    if (is(key, "bars")) return choice(value, "in", "out", &s->outward) ? NULL : "is \"in\" or \"out\"";
    if (is(key, "text")) return choice(value, "off", "on", &s->words) ? NULL : "is \"on\" or \"off\"";
    if (is(key, "keyboard")) return keyboard(value, s) ? NULL : "is US, UK, DE, ES, FR, IT or DV (Dvorak)";
    if (is(key, "microphone")) return microphone(value, s) ? NULL : "is \"auto\", \"usb\" or \"hat\"";
    if (is(key, "voice")) return says(value, s) ? NULL : "is \"off\", \"jack\", \"home\" or \"hat\"";
    if (is(key, "speech")) return choice(value, "off", "on", &s->speech) ? NULL : "is \"on\" or \"off\"";
    if (is(key, "send_to")) return send_to(value, s);
    if (is(key, "ssh_key")) return ssh_key(value, s, false);
    if (is(key, "update_key")) return ssh_key(value, s, true);
    if (is(key, "usb")) return choice(value, "full", "fast", &s->usb_fast) ? NULL : "is \"full\" or \"fast\"";
    return "sets something that this system does not know";
}

static bool alone(const char *line, size_t n, size_t at, size_t end)           // nothing else is in this line than what lies there
{
    for (size_t i = 0; i < n; i++)
        if ((i < at || i >= end) && (unsigned char)line[i] > ' ' && line[i] != '#' && line[i] != '=') return false;
    return true;
}

// Next to the file with somebody's public key lies the one with the secret half, and it is easy to paste the wrong one. Its lines are long words in
// base64. So: where does the first of them begin that has no name of a public key before it? n: there is none
static size_t before_secret(const char *line, size_t n)
{
    for (size_t at = 0, end; at < n; at = end + 1) {
        bool small = false, digit = false, mixed = false;      // mixed: a capital letter behind a small one or a digit
        for (end = at; end < n; end++) {
            const char c = line[end];
            if (c >= 'A' && c <= 'Z') mixed = mixed || small || digit;
            else if (c >= 'a' && c <= 'z') small = true;
            else if (c >= '0' && c <= '9') digit = true;
            else if (c != '+' && c != '/') break;
        }
        if (!mixed || end - at < 16 || ((!digit || end - at < 40) && !alone(line, n, at, end))) continue;               // paths can be long as well
        size_t before = at;
        while (before && ((unsigned char)line[before - 1] <= ' ' || line[before - 1] == '=')) before--;
        size_t word = before;
        while (word && (unsigned char)line[word - 1] > ' ' && line[word - 1] != '=') word--;
        const struct words kind = { line + word, before - word };
        const bool named = (kind.n > 4 && !memcmp(kind.at, "ssh-", 4)) || (kind.n > 6 && !memcmp(kind.at, "ecdsa-", 6)) || (kind.n > 3 && !memcmp(kind.at, "sk-", 3));
        if (!named || memcmp(line + at, "AAAA", 4)) return before;
    }
    return n;
}

static void lines(struct settings *s, const char *name, const char *file, size_t n, const char *only)                      // only: names that begin like this
{
    if (find(file, 0, n)) {
        text(s->error, sizeof s->error, "%s is not plain text: save it as UTF-8", name);
        return;
    }
    if (n >= 3 && !memcmp(file, "\xef\xbb\xbf", 3)) file += 3, n -= 3;             // some editors put that there
    for (int number = 1; n; number++) {
        size_t next, length = line_end(file, n, &next);
        struct words w = trimmed(file, length);
        const size_t begin = strlen(only);
        const char *wrong = w.n > begin && is((struct words){ w.at, begin }, only) && *w.at != '#' ? line(s, w) : NULL;
        if (wrong && !*s->error) {
            const char *equals = find(w.at, '=', w.n);       // the value stays out of the log: it may be a password
            struct words key = { w.at, equals ? (size_t)(equals - w.at) : 0 };
            if (before_secret(w.at, w.n) < key.n) key.n = 0;
            key = until(&key, " \t");
            text(s->error, sizeof s->error, "%s, line %d: %.*s%s%s", name, number, key.n > 20 ? 20 : (int)key.n, key.at, key.n ? " " : "", wrong);
        }
        file += next, n -= next;
    }
    if (*s->wifi_password && !*s->wifi_name && !*s->error) text(s->error, sizeof s->error, "%s has a wifi_password, but no wifi_name", name);
}

void settings_read(struct settings *s, const char *file, size_t n)
{
    *s = (struct settings){ .name = "flow", .width = 1280, .height = 720, .fps = 60, .words = true, .keyboard = "US", .says = VOICE_JACK, .speech = true };
    if (file) lines(s, "flow.txt", file, n, "");
}

// A boot loader that has fetched us over the network keeps its own settings on its card, and there the three lines for the Wi-Fi have the same names. A name
// and its password belong together: if it names a network, nothing of ours stays but the country
bool settings_wifi(struct settings *s, const char *name, const char *file, size_t n)
{
    struct settings its = { .width = 0 };
    lines(&its, name, file, n, "wifi_");
    if (*its.error && !*s->error) memcpy(s->error, its.error, sizeof s->error);
    if (!*its.wifi_name) return false;
    memcpy(s->wifi_name, its.wifi_name, sizeof s->wifi_name);
    memcpy(s->wifi_password, its.wifi_password, sizeof s->wifi_password);
    if (*its.wifi_country) memcpy(s->wifi_country, its.wifi_country, sizeof s->wifi_country);
    return true;
}

// Others may watch the screen. So nothing gets shown that comes after a word for a password, also when the line is switched off, has a typing
// error, or belongs to another file
static size_t shown(const char *line, size_t at, size_t end, size_t n, bool sentence)             // at, end: where the name of this setting is
{
    static const char *const fine[] = { "wifi_name", "wifi_country", "keyboard", "ssh_key", "update_key" };
    static const char *const signs[] = { "wifi", "wi-fi", "wlan", "pas", "pw", "psk", "key", "token", "secret",
                                         "\xe0\xb8\xa3\xe0\xb8\xab\xe0\xb8\xb1\xe0\xb8\xaa" };
    while (at < end && ((unsigned char)line[at] <= ' ' || line[at] == '#' || line[at] == '-' || find("\xef\xbb\xbf", line[at], 3))) at++;
    struct words key = { line + at, end - at };
    if (sentence) key = until(&key, " \t:");                    // a sentence: only its first word may be a name
    for (size_t i = 0; i < sizeof fine / sizeof *fine; i++)
        if (is(trimmed(key.at, key.n), fine[i])) return n;
    for (; key.n; key.at++, key.n--)
        for (size_t i = 0; i < sizeof signs / sizeof *signs; i++) {
            size_t length = strlen(signs[i]);
            if (key.n < length || !is((struct words){ key.at, length }, signs[i])) continue;
            until(&key, " \t:");                               // the whole word
            size_t shown = (size_t)(key.at - line);
            for (size_t k = shown; k < n; k++)
                if ((unsigned char)line[k] > ' ' && line[k] != '=' && line[k] != ':') return shown;
            return n;                                          // there is nothing after it
        }
    return n;
}

size_t settings_shown(const char *line, size_t n)
{
    n = before_secret(line, n);
    for (size_t at = 0, seen;;) {                              // somebody may write two settings in one line
        const char *equals = find(line + at, '=', n - at);
        if (!equals && at) equals = find(line + at, ':', n - at);                                     // the second one with a colon
        if (!equals && at) return n;
        size_t end = equals ? (size_t)(equals - line) : n;
        if ((seen = shown(line, at, end, n, !equals)) < n || !equals) return seen;
        at = end + 1;
    }
}
