// Any bytes as vnc.txt: the rest of the program must be able to use what comes out, whatever it is. The same bytes serve as names
// and reasons from the network, for the waiting screen. Seeds: "settings DIRECTORY", the program made of test/settings.c.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static uint32_t whole(const uint8_t a[4]) { return (uint32_t)a[0] << 24 | a[1] << 16 | a[2] << 8 | a[3]; }
static bool machine(uint32_t a) { return a >> 24 && a >> 24 != 127 && a >> 24 < 224; }
#define ENDS(list) (memchr(list, 0, sizeof list) != NULL)

static void check(const struct settings *s)
{
    MUST(ENDS(s->server) && ENDS(s->user) && ENDS(s->password) && ENDS(s->keyboard) && ENDS(s->error));
    MUST(*s->server && *s->keyboard && s->port >= 1 && s->port <= 65535);
    if (!strncasecmp(s->server, "find", 4) && (!s->server[4] || s->server[4] == ' ' || s->server[4] == '\t'))
        MUST(!strcmp(s->server, "find") || (!strncmp(s->server, "find ", 5) && !strchr(" \t", s->server[5])));   // nor a 0 there
    else if (!*s->error) MUST(!strchr(s->server, ':'));
    MUST((!s->width && !s->height) || (s->width >= 640 && s->width <= 4096 && s->height >= 400 && s->height <= 2160));

    uint32_t address = whole(s->address), mask = whole(s->mask), gateway = whole(s->gateway), dns = whole(s->dns);
    if (s->fixed) MUST(machine(address) && mask && ~mask > 1 && !(~mask & (~mask + 1)));       // ones, then two zeros or more
    if (s->fixed) MUST((address & ~mask) && (address & ~mask) != ~mask);
    if (gateway) MUST(s->fixed && machine(gateway) && (gateway & mask) == (address & mask));
    if (gateway) MUST(gateway != address && (gateway & ~mask) && (gateway & ~mask) != ~mask);
    if (dns) MUST(machine(dns));
    MUST(s->idle_dns == (dns && !s->fixed));
    MUST(!*s->error || !strncmp(s->error, "vnc.txt: ", 9) || !strncmp(s->error, "vnc.txt, line ", 14));
#ifdef WIFI
    MUST(ENDS(s->wifi) && ENDS(s->wifi_password) && ENDS(s->wifi_country));
    if (*s->wifi) MUST(strlen(s->wifi_password) >= 8 && strlen(s->wifi_country) == 2);
#endif
}

static void same(const struct settings *a, const struct settings *b)
{
    MUST(!strcmp(a->server, b->server) && !strcmp(a->user, b->user) && !strcmp(a->password, b->password));
    MUST(!strcmp(a->keyboard, b->keyboard) && !strcmp(a->error, b->error));
    MUST(a->port == b->port && a->width == b->width && a->height == b->height && a->fixed == b->fixed);
    MUST(!a->fixed || (whole(a->address) == whole(b->address) && whole(a->mask) == whole(b->mask)));
    MUST(whole(a->gateway) == whole(b->gateway) && whole(a->dns) == whole(b->dns));
    MUST(a->view_only == b->view_only && a->stats == b->stats && a->desktop == b->desktop && a->start == b->start && a->idle_dns == b->idle_dns);
#ifdef WIFI
    MUST(!strcmp(a->wifi, b->wifi) && !strcmp(a->wifi_password, b->wifi_password) && !strcmp(a->wifi_country, b->wifi_country));
#else
    MUST(a->wifi == b->wifi);
#endif
}

static void take(char *to, size_t room, const uint8_t *data, size_t size)
{
    size_t n = size < room ? size : room - 1;
    memcpy(to, data, n);
    to[n] = 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static struct settings s, other;
    memset(&s, 0xa5, sizeof s);
    settings_read(&s, (const char *)data, size);
    check(&s);

    // The same file from an old Mac: every line end is a CR. Nothing else may change, the line numbers neither
    if (size && !memchr(data, '\r', size)) {
        char *copy = malloc(size);
        for (size_t i = 0; i < size; i++) copy[i] = data[i] == '\n' ? '\r' : (char)data[i];
        memset(&other, 0x5a, sizeof other);
        settings_read(&other, copy, size);
        same(&s, &other);
        free(copy);
    }

    struct situation now = { 0 };
    if (size < 2) return 0;
#ifdef WIFI
    now.wifi = data[size - 1] / 32 % (WIFI_JOINED + 1);
#else
    now.port = data[size - 2] & 1, now.cable = data[size - 2] & 2;
#endif
    now.connected = data[size - 2] & 4, now.complete = data[size - 2] & 32, now.seconds = size * 7919;
    if (data[size - 2] & 8) *s.error = 0;                      // the other screens, too
    if (data[size - 2] & 16) strcpy(now.address, "192.0.2.10");
    take(now.server, sizeof now.server, data, size);
    take(now.reason, sizeof now.reason, data + size / 2, size - size / 2);
    char said[60];
    struct desk d = { .address = now.address, .seconds = now.seconds };
#ifdef WIFI
    d.wifi = now.wifi, d.network = s.wifi;
#endif
    waiting_words(&d.words, &s, &now, said, sizeof said);
    if (!memchr(said, 0, sizeof said) || d.words.count > WAITING_LINES) abort();
    if (data[size - 1] % 32) return 0;                         // to draw it takes a hundred times longer
    static uint32_t px[640 * 400];
    struct canvas c = { px, 640, 400 };
    struct shell sh;
    shell_start(&sh, 640, 400);
    desk_draw(&c, &c, &d, &sh);
    return 0;
}
