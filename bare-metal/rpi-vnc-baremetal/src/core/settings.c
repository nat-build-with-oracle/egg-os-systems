// Reads vnc.txt. People edit it on Windows, macOS and Linux, so line ends, a BOM and stray spaces do not matter. Anything
// else that makes no sense is an error with a line number, and the Pi shows it instead of guessing.
#include "core.h"
#include <string.h>
#include <strings.h>

struct line { struct settings *s; long number; const char *name, *value; };

__attribute__((format(printf, 3, 4)))
static void wrong(struct settings *s, long line, const char *fmt, ...)         // line 0: more than one has to do with it
{
    if (*s->error) return;                                     // the first one is enough for the screen
    int n = line ? text(s->error, sizeof s->error, "vnc.txt, line %ld: ", line) : text(s->error, sizeof s->error, "vnc.txt: ");
    va_list a;
    va_start(a, fmt);
    text_list(s->error + n, sizeof s->error - n, fmt, a);
    va_end(a);
}

static char *trim(char *s)                                     // cuts the end off and returns the start
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    return s;
}

// ---- numbers and addresses

static bool digits(const char **s, int high, int *to)          // and goes on behind them. false: none, or more than "high"
{
    const char *start = *s;
    for (*to = 0; **s >= '0' && **s <= '9' && *to <= high; (*s)++) *to = *to * 10 + **s - '0';
    return *s > start && *to <= high;
}

static bool number(const char *s, int low, int high, int *to)
{
    int n;
    if (!digits(&s, high, &n) || *s || n < low) return false;
    *to = n;
    return true;
}

// 192.0.2.10, if a machine can have it: not 0.0.0.0, not 127.0.0.1, not multicast (224 to 239) or what comes after that
static bool machine(const char **s, uint8_t to[4])
{
    int n;
    for (int i = 0; i < 4; i++) {
        if (i && *(*s)++ != '.') return false;
        if (**s == '0' && (*s)[1] >= '0' && (*s)[1] <= '9') return false;      // 010 is 10 to some programs and 8 to others
        if (!digits(s, 255, &n)) return false;
        to[i] = n;
    }
    return to[0] && to[0] != 127 && to[0] < 224;
}

static uint32_t whole(const uint8_t a[4]) { return (uint32_t)a[0] << 24 | a[1] << 16 | a[2] << 8 | a[3]; }

// ---- one line of the file. What is left empty keeps its default.

static void words(const struct line *l, char *to, size_t size)
{
    size_t n = strlen(l->value);
    if (n >= size) wrong(l->s, l->number, "%s is too long", l->name);
    else if (n) memcpy(to, l->value, n + 1);
}

static void port(const struct line *l)
{
    if (*l->value && !number(l->value, 1, 65535, &l->s->port)) wrong(l->s, l->number, "port is a number, usually 5900");
}

static void yes_or_no(const struct line *l, bool *to)
{
    if (!strcasecmp(l->value, "yes")) *to = true;
    else if (!strcasecmp(l->value, "no") || !*l->value) *to = false;
    else wrong(l->s, l->number, "%s is yes or no", l->name);
}

static void address(const struct line *l, uint8_t to[4])
{
    const char *s = l->value;
    uint8_t a[4];
    if (!*s) return;
    if (machine(&s, a) && !*s) memcpy(to, a, sizeof a);
    else wrong(l->s, l->number, "%s is an address like 192.0.2.1", l->name);
}

static bool network(const struct line *l)                      // 192.0.2.10/24
{
    struct settings *s = l->s;
    const char *value = l->value;
    uint8_t a[4];
    int bits;
    if (!machine(&value, a) || *value++ != '/' || !number(value, 1, 31, &bits)) return false;   // with /32 it would be alone
    if (bits == 31) {                                          // Circle would take one of the two for everybody
        wrong(s, l->number, "/31 does not work in this version, only a larger network like 192.0.2.10/24");
        return true;
    }
    uint32_t mask = ~0u << (32 - bits), host = whole(a) & ~mask;
    if (!host || host == ~mask) return false;                  // that is the network itself, or everybody in it
    s->fixed = true;
    memcpy(s->address, a, sizeof a);
    for (int i = 0; i < 4; i++) s->mask[i] = mask >> (24 - 8 * i);
    return true;
}

static void own_address(const struct line *l)
{
    if (!strcasecmp(l->value, "dhcp")) l->s->fixed = false;
    else if (*l->value && !network(l)) wrong(l->s, l->number, "address is dhcp, or like 192.0.2.10/24");
}

static void resolution(const struct line *l)
{
    const char *s = l->value;
    int w, h;
    if (!*s) return;
    if (!digits(&s, 99999, &w) || *s++ != 'x' || !number(s, 0, 99999, &h))
        wrong(l->s, l->number, "resolution is like 1920x1080");
    else if (w < 640 || h < 400 || w > 4096 || h > 2160)
        wrong(l->s, l->number, "resolution is between 640x400 and 4096x2160");
    else
        l->s->width = w, l->s->height = h;
}

static void rotate(const struct line *l)
{
    int degrees;
    if (*l->value && (!number(l->value, 0, 270, &degrees) || degrees % 90)) wrong(l->s, l->number, "rotate is 0, 90, 180 or 270");
    else if (*l->value) l->s->rotate = degrees;
}

#ifdef WIFI
static void wifi_password(const struct line *l)
{
    const char *p = l->value;
    const size_t n = strlen(p);
    size_t hex = 0;
    while ((p[hex] >= '0' && p[hex] <= '9') || ((p[hex] | 32) >= 'a' && (p[hex] | 32) <= 'f')) hex++;
    if (n && (n < 8 || n > 64 || (n == 64 && hex < n))) wrong(l->s, l->number, "a Wi-Fi password has 8 to 63 characters");
    else if (n) memcpy(l->s->wifi_password, p, n + 1);
}

static void wifi_country(const struct line *l)
{
    const char *c = l->value;
    if (!*c) return;
    const char a = c[0] & ~32, b = c[1] & ~32;                 // capital letters
    if (a < 'A' || a > 'Z' || b < 'A' || b > 'Z' || c[2]) wrong(l->s, l->number, "wifi_country is two letters, like TH or DE");
    else l->s->wifi_country[0] = a, l->s->wifi_country[1] = b;
}
#endif

static bool is(const struct line *l, const char *name) { return !strcasecmp(l->name, name); }

static void set(const struct line *l)
{
    struct settings *s = l->s;
    if (is(l, "server")) words(l, s->server, sizeof s->server);
    else if (is(l, "port")) port(l);
    else if (is(l, "user")) words(l, s->user, sizeof s->user);
    else if (is(l, "password")) words(l, s->password, sizeof s->password);
    else if (is(l, "view_only")) yes_or_no(l, &s->view_only);
    else if (is(l, "address")) own_address(l);
    else if (is(l, "gateway")) address(l, s->gateway);
    else if (is(l, "dns")) address(l, s->dns);
    else if (is(l, "resolution")) resolution(l);
    else if (is(l, "rotate")) rotate(l);
    else if (is(l, "keyboard")) words(l, s->keyboard, sizeof s->keyboard);
    else if (is(l, "stats")) yes_or_no(l, &s->stats);
    else if (is(l, "desktop")) yes_or_no(l, &s->desktop);
#ifdef WIFI
    else if (is(l, "wifi")) words(l, s->wifi, sizeof s->wifi);
    else if (is(l, "wifi_password")) wifi_password(l);
    else if (is(l, "wifi_country")) wifi_country(l);
    else if (is(l, "start")) s->start |= *l->value != 0;
    else
#else
    else if (is(l, "wifi")) s->wifi |= *l->value != 0;
    else if (is(l, "start")) s->start |= *l->value != 0;
    else if (!is(l, "wifi_password") && !is(l, "wifi_country"))
#endif
        wrong(s, l->number, "there is no setting \"%.40s\"", l->name);
}

static void read_line(struct settings *s, long line, const char *from, size_t n)
{
    char copy[512];
    while (n && (*from == ' ' || *from == '\t')) from++, n--;
    if (!n || *from == '#') return;
    size_t fits = n < sizeof copy ? n : sizeof copy - 1;
    memcpy(copy, from, fits);
    copy[fits] = 0;
    char *equals = strchr(copy, '=');
    if (strlen(copy) < fits) {                                 // a 0 in it: "Unicode" of Windows, or a damaged card
        wrong(s, line, "this is not plain text. Save the file as UTF-8");
    } else if (fits < n) {
        wrong(s, line, "the line is too long");
    } else if (!equals) {
        wrong(s, line, "a setting looks like \"name = value\"");
    } else {
        *equals = 0;
        set(&(struct line){ s, line, trim(copy), trim(equals + 1) });
    }
}

// ---- what can only be said when all lines are read, in whatever order they came

static bool searches(const char *server)                       // "find" or "find NAME": behind it stands a space, a tab or the 0
{
    return !strncasecmp(server, "find", 4) && strchr(" \t", server[4]);
}

static void finish_server(struct settings *s)
{
    char *colon = searches(s->server) ? NULL : strchr(s->server, ':');         // in the name of a computer it is only a letter
    if (colon && colon > s->server && number(trim(colon + 1), 1, 65535, &s->port)) {
        *colon = 0;                                            // "192.0.2.20:5901" is what many people write
        trim(s->server);
    } else if (colon && strchr(colon + 1, ':')) {
        wrong(s, 0, "server is a name, or an address like 192.0.2.20. This version has no IPv6");
    } else if (colon) {
        wrong(s, 0, "server is a name or an address, like 192.0.2.20 or 192.0.2.20:5901");
    }
    if (searches(s->server)) {                                 // written as core.h has it, however it was typed
        char name[sizeof s->server];
        text(name, sizeof name, "%s", trim(s->server + 4));
        text(s->server, sizeof s->server, "find%s%s", *name ? " " : "", name);
    }
}

static void finish_gateway(struct settings *s)
{
    uint32_t gateway = whole(s->gateway), mask = whole(s->mask), host = gateway & ~mask;
    if (!gateway) return;
    if (!s->fixed) wrong(s, 0, "gateway needs a fixed address, but address is dhcp");
    else if ((gateway & mask) != (whole(s->address) & mask)) wrong(s, 0, "gateway and address are not in the same network");
    else if (gateway == whole(s->address)) wrong(s, 0, "gateway is the address of this Pi, and has to be that of the router");
    else if (!host || host == ~mask) wrong(s, 0, "gateway is an address of the whole network, and has to be that of the router");
    else return;
    memset(s->gateway, 0, sizeof s->gateway);                  // the network may start in spite of the error, but not with this
}

#ifdef WIFI
static void finish_wifi(struct settings *s)
{
    if (!*s->wifi) return;
    if (!*s->wifi_password) wrong(s, 0, "wifi needs wifi_password too: this version joins only networks that have a password");
    else if (!*s->wifi_country) wrong(s, 0, "wifi needs wifi_country too, like TH: each country has its own radio rules");
    else return;
    *s->wifi = 0;                                              // the radio stays off
}
#endif

void settings_read(struct settings *s, const char *file, size_t size)
{
    *s = (struct settings){ .server = "find", .port = 5900, .rotate = -1, .keyboard = "us" };
    if (!file) {
        text(s->error, sizeof s->error, "There is no vnc.txt on the SD card");
        return;
    }
    size_t at = size >= 3 && !memcmp(file, "\xef\xbb\xbf", 3) ? 3 : 0, n = size;
    while (n && !file[n - 1]) n--;                             // whoever loaded the file may have rounded its size up
    if (!n) n = size;                                          // ... but nothing except zeros is a damaged file
    for (long line = 1; at < n; line++) {
        size_t end = at;
        while (end < n && file[end] != '\n' && file[end] != '\r') end++;
        read_line(s, line, file + at, end - at);
        at = end + (n - end > 1 && file[end] == '\r' && file[end + 1] == '\n' ? 2 : 1);
    }
    finish_server(s);
    finish_gateway(s);
#ifdef WIFI
    finish_wifi(s);
#endif
    s->idle_dns = !s->fixed && whole(s->dns);                  // no error: such a card worked before anybody noticed
}
