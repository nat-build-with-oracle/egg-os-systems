// What people may write into vnc.txt, and what must come out. Many cases are those of the Linux version (test/config.sh there):
// one file works with both. What is right for masks and networks was asked of Python's ipaddress module (3.12).
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

#ifdef WIFI
#define WIFI_SAID "wifi=cafe/12345678/TH "
#else
#define WIFI_SAID "wifi "
#endif

static void check(const char *what, const char *got, const char *wanted)
{
    bool same = !strcmp(got, wanted);
    if (same) printf("ok %s\n", what);
    else printf("FAILED %s: got \"%s\", wanted \"%s\"\n", what, got, wanted);
    failed |= !same;
}

static const char *seeds;                                      // a directory, for fuzz-settings.c: every file goes there, too

// The file lies in a block that ends where it ends, and s is full of rubbish before
static void read_bytes(struct settings *s, const char *file, size_t size)
{
    static int count;
    char path[300], *copy = malloc(size);
    memcpy(copy, file, size);
    memset(s, 0xa5, sizeof *s);
    settings_read(s, copy, size);
    free(copy);
    if (!seeds) return;
    snprintf(path, sizeof path, "%s/%03d", seeds, count++);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(file, 1, size, f) != size || fclose(f)) printf("FAILED cannot write %s\n", path), failed = 1;
}

static const char *dotted(const uint8_t a[4])                  // good for two of them in one call of printf
{
    static char to[2][16];
    static int at;
    at = !at;
    snprintf(to[at], sizeof *to, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
    return to[at];
}

static const char *describe(const struct settings *s)          // only what is not the default, and the error
{
    static char to[1000];
    int n = 0;
#define SAY(...) n += snprintf(to + n, sizeof to - n, __VA_ARGS__)
    *to = 0;
    if (strcmp(s->server, "find")) SAY("server=%s ", s->server);
    if (s->port != 5900) SAY("port=%d ", s->port);
    if (s->view_only) SAY("view_only ");
    if (s->stats) SAY("stats ");
    if (s->desktop) SAY("desktop ");
    if (*s->user) SAY("user=%s ", s->user);
    if (*s->password) SAY("password=%s ", s->password);
    if (s->fixed) SAY("address=%s/%s ", dotted(s->address), dotted(s->mask));
    if (strcmp(dotted(s->gateway), "0.0.0.0")) SAY("gateway=%s ", dotted(s->gateway));
    if (strcmp(dotted(s->dns), "0.0.0.0")) SAY("dns=%s ", dotted(s->dns));
    if (s->width || s->height) SAY("resolution=%dx%d ", s->width, s->height);
    if (s->rotate != -1) SAY("rotate=%d ", s->rotate);
    if (strcmp(s->keyboard, "us")) SAY("keyboard=%s ", s->keyboard);
#ifdef WIFI
    if (*s->wifi || *s->wifi_password || *s->wifi_country) SAY("wifi=%s/%s/%s ", s->wifi, s->wifi_password, s->wifi_country);
#else
    if (s->wifi) SAY("wifi ");
#endif
    if (s->start) SAY("start ");
    if (s->idle_dns) SAY("idle_dns ");
    if (*s->error) SAY("ERROR %s", s->error);
    return to;
}

static void try_bytes(const char *what, const char *file, size_t size, const char *wanted)
{
    struct settings s;
    read_bytes(&s, file, size);
    check(what, describe(&s), wanted);
}
#define TRY(what, file, wanted) try_bytes(what, file, sizeof file - 1, wanted)

// Each of these values, with a | between them, is an error in line 2, and everything else stays as it was
static void refuse(const char *name, const char *values, const char *error)
{
    char what[120], file[120], wanted[200];
    snprintf(wanted, sizeof wanted, "ERROR vnc.txt, line 2: %s", error);
    for (int n; *values; values += n + (values[n] == '|')) {
        n = strcspn(values, "|");
        snprintf(what, sizeof what, "no %s: %.*s", name, n, values);
        try_bytes(what, file, snprintf(file, sizeof file, "\n%s = %.*s\n", name, n, values), wanted);
    }
}

// ---- whole files

static const char *card(size_t *size)                          // ../card/vnc.txt, seen from this test
{
    static char path[300], file[10000];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof path, "%.*s../card/vnc.txt", slash ? (int)(slash + 1 - __FILE__) : 0, __FILE__);
    FILE *f = fopen(path, "rb");
    *size = f ? fread(file, 1, sizeof file - 1, f) : 0;
    if (f) fclose(f);
    if (!*size) printf("FAILED cannot read %s\n", path), failed = 1;
    return file;
}

static void files(void)
{
    static const char *const names[] = { "server", "port", "user", "password", "view_only", "address", "gateway", "dns",
                                         "resolution", "rotate", "keyboard", "stats", "desktop" };
    static char got[300], windows[20000];
    struct settings s;
    size_t size, n = 0;
    const char *file = card(&size), *missing = "none";
    try_bytes("the file on the card: no error, and nothing but the defaults", file, size, "");
    for (size_t i = 0; i < size; i++) {
        if (file[i] == '\n') windows[n++] = '\r';
        windows[n++] = file[i];
    }
    try_bytes("... also as tools/make-card.sh writes it, with the line ends of Windows", windows, n, "");
    read_bytes(&s, file, size);
    snprintf(got, sizeof got, "%s:%d %s %dx%d", s.server, s.port, s.keyboard, s.width, s.height);
    check("the defaults", got, "find:5900 us 0x0");
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char line[40];
        snprintf(line, sizeof line, "\n%s =", names[i]);
        if (!strstr(file, line)) missing = names[i];
    }
    check("no setting is missing in the file on the card", missing, "none");

    TRY("the file on the card of the Linux version, without its comments",
        "server = find\nport = 5900\nuser =\npassword =\nview_only = no\nwifi =\nwifi_password =\nwifi_country =\n"
        "address = dhcp\ngateway =\ndns =\nresolution =\nrotate =\nkeyboard = us\nstats = no\nstart =\n", "");
    TRY("a file in which nothing is filled in",
        "server =\nport =\nuser =\npassword =\nview_only =\nwifi =\nwifi_password =\nwifi_country =\naddress =\ngateway =\n"
        "dns =\nresolution =\nkeyboard =\nstats =\nstart =\n", "");
    TRY("everything filled in",
        "server = 192.0.2.20\nport = 5901\nuser = anna\npassword = secret\nview_only = yes\nwifi = cafe\n"
        "wifi_password = 12345678\nwifi_country = TH\naddress = 192.0.2.10/24\ngateway = 192.0.2.1\ndns = 198.51.100.53\n"
        "resolution = 1280x720\nkeyboard = us,th\nstats = yes\ndesktop = yes\nstart = /usr/bin/x\n",
        "server=192.0.2.20 port=5901 view_only stats desktop user=anna password=secret address=192.0.2.10/255.255.255.0 "
        "gateway=192.0.2.1 dns=198.51.100.53 resolution=1280x720 keyboard=us,th " WIFI_SAID "start ");
    settings_read(&s, NULL, 0);
    check("no file", describe(&s), "ERROR There is no vnc.txt on the SD card");
    TRY("an empty file", "", "");
    TRY("nothing but a BOM", "\xef\xbb\xbf", "");
    TRY("nothing but blank lines", "\n\r\n \r\t\n  ", "");

    // "stats = yes" > vnc.txt  in the PowerShell of Windows writes this
    TRY("a file in UTF-16", "\xff\xfes\0t\0a\0t\0s\0 \0=\0 \0y\0e\0s\0\r\0\n\0",
        "ERROR vnc.txt, line 1: this is not plain text. Save the file as UTF-8");
    static const char zeros[2000];
    TRY("a damaged one, nothing but zeros", zeros, "ERROR vnc.txt, line 1: this is not plain text. Save the file as UTF-8");
    TRY("zeros behind the text: its size was rounded up", "port = 5901\n\0\0\0", "port=5901 ");
    TRY("... in the last line", "stats = no\nport = 5901\0\0\0\0\0", "port=5901 ");
}

// ---- lines

static void forgiving(void)
{
    TRY("Windows line ends and a BOM", "\xef\xbb\xbfserver = 192.0.2.20\r\nport = 5901\r\n", "server=192.0.2.20 port=5901 ");
    TRY("lone CR as line ends", "server = 192.0.2.20\rport = 5901\r# x\r\rprot = 1\r",
        "server=192.0.2.20 port=5901 ERROR vnc.txt, line 5: there is no setting \"prot\"");
    TRY("all kinds of line ends in one file", "\r\n\n\rstats = yes\r\n\r\nprot = 1",
        "stats ERROR vnc.txt, line 6: there is no setting \"prot\"");
    TRY("no line end at the end", "port = 5901", "port=5901 ");
    TRY("spaces and capitals", "  Server=mac.local  \n\tView_Only =  YES\n", "server=mac.local view_only ");
    TRY("the desktop", "desktop = yes\n", "desktop ");
    TRY("... and not", "desktop = yes\ndesktop = no\n", "");
    TRY("tabs", "\tstats\t=\tyes\t\n", "stats ");
    TRY("a password with = and #", "password = a=b#c\n", "password=a=b#c ");
    TRY("spaces inside of a password", "password =  a  b \n", "password=a  b ");
    TRY("comments, also behind spaces and with =", "  # a\n#port = 1\n", "");
    TRY("the last one of two counts", "port = 5901\nport = 5902\naddress = 192.0.2.10/24\naddress = DHCP\n", "port=5902 ");
    TRY("a later one that is empty changes nothing", "port = 5901\nport =\nuser = a\nuser =\n", "port=5901 user=a ");
}

static void mistakes(void)
{
    TRY("typing error in a name", "server = a\nsevrer = b\n", "server=a ERROR vnc.txt, line 2: there is no setting \"sevrer\"");
    TRY("no name", " = b\n", "ERROR vnc.txt, line 1: there is no setting \"\"");
    TRY("a very long name", "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz =\n",
        "ERROR vnc.txt, line 1: there is no setting \"abcdefghijklmnopqrstuvwxyzabcdefghijklmn\"");
    TRY("no equals sign", "server 192.0.2.20\n", "ERROR vnc.txt, line 1: a setting looks like \"name = value\"");
    TRY("a 0 inside of a value", "stats = yes\npassword = a\0b\nport = 5901\n",
        "port=5901 stats ERROR vnc.txt, line 2: this is not plain text. Save the file as UTF-8");
    TRY("only the first mistake is told, and the other lines count", "a = 1\nresolution = 640x480\nb = 2\n",
        "resolution=640x480 ERROR vnc.txt, line 1: there is no setting \"a\"");
    refuse("stats", "on|1|true|y", "stats is yes or no");
    refuse("desktop", "on|1|maybe", "desktop is yes or no");
    refuse("View_Only", "yes no", "View_Only is yes or no");
    refuse("port", "0|65536|59000000|-1|5900x|590:|vnc|18446744073709557516", "port is a number, usually 5900");
    TRY("the smallest port", "port = 1\n", "port=1 ");
    TRY("the largest", "port = 65535\n", "port=65535 ");
    refuse("resolution", "1080p|1920x|x1080|1920x1080@60|1920 x 1080|4294968216x4294968376", "resolution is like 1920x1080");
    refuse("resolution", "639x400|640x399|4097x2160|4096x2161|0x0|99999x99999", "resolution is between 640x400 and 4096x2160");
    refuse("rotate", "45|360|-90|90 degrees|right|1e2|090.", "rotate is 0, 90, 180 or 270");
    TRY("not turned, also if it is higher than wide", "rotate = 0", "rotate=0 ");
    TRY("on its side", "rotate = 90", "rotate=90 ");
    TRY("upside down", "rotate = 180", "rotate=180 ");
    TRY("on its other side", "rotate=270", "rotate=270 ");
    TRY("the smallest resolution", "resolution = 640x400", "resolution=640x400 ");
    TRY("the largest", "resolution = 4096x2160", "resolution=4096x2160 ");
}

static void lengths(void)                                      // the most that fits, one more, and more than a line may have
{
    static const struct { const char *name; int most; } texts[] = {
        { "server", 127 }, { "user", 63 }, { "password", 63 }, { "keyboard", 63 }
    };
    static char file[700], what[100], wanted[400], x[128];
    for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) {
        int start = sprintf(file, "%s=", texts[i].name);
        memset(file + start, 'x', sizeof file - start);
        snprintf(what, sizeof what, "%s with %d characters", texts[i].name, texts[i].most);
        snprintf(wanted, sizeof wanted, "%.*s ", start + texts[i].most, file);
        try_bytes(what, file, start + texts[i].most, wanted);
        snprintf(what, sizeof what, "%s with %d", texts[i].name, texts[i].most + 1);
        snprintf(wanted, sizeof wanted, "ERROR vnc.txt, line 1: %s is too long", texts[i].name);
        try_bytes(what, file, start + texts[i].most + 1, wanted);
    }
    memset(x, 'x', sizeof x - 1);
    int size = snprintf(file, sizeof file, "keyboard=%.63s\npassword=%.63s\nuser=%.63s\nport=1\nserver=%s\n", x, x, x, x);
    snprintf(wanted, sizeof wanted, "server=%s port=1 user=%.63s password=%.63s keyboard=%.63s ", x, x, x, x);
    try_bytes("all of them as long as they can be: none reaches into the next one", file, size, wanted);

    memset(file, 'x', sizeof file);
    memcpy(file, "server=", 7);
    try_bytes("a line of 511 characters: only its value is too long", file, 511, "ERROR vnc.txt, line 1: server is too long");
    try_bytes("a line of 512", file, 512, "ERROR vnc.txt, line 1: the line is too long");
    *file = '#';
    try_bytes("a comment of 700", file, sizeof file, "");
    memset(file, ' ', sizeof file);
    try_bytes("a blank line of 700", file, sizeof file, "");
}

// ---- single settings

static void servers(void)
{
    TRY("port behind the address", "server = 192.0.2.20:5902\n", "server=192.0.2.20 port=5902 ");
    TRY("... it counts more than port, wherever that stands", "port = 5901\nserver = mac.local:1\nport = 5900\n",
        "server=mac.local port=1 ");
    TRY("... with spaces around the colon", "server = mac.local : 5902\n", "server=mac.local port=5902 ");
    static const char *const wrong[] = { ":", ":5901", "192.0.2.20:", "192.0.2.20:0", "192.0.2.20:65536", "192.0.2.20:-1",
                                         "192.0.2.20:99999999999999999999", "mac.local:59x", "mac.local:vnc", "vnc://a" };
    static const char *const ipv6[] = { "2001:db8::20", "::1", "[2001:db8::20]:5901" };
    char file[60], what[60];
    struct settings s;
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) {
        snprintf(what, sizeof what, "no server: %s", wrong[i]);
        read_bytes(&s, file, snprintf(file, sizeof file, "server = %s\n", wrong[i]));
        check(what, s.error, "vnc.txt: server is a name or an address, like 192.0.2.20 or 192.0.2.20:5901");
    }
    for (size_t i = 0; i < sizeof ipv6 / sizeof *ipv6; i++) {
        snprintf(what, sizeof what, "IPv6 address: %s", ipv6[i]);
        read_bytes(&s, file, snprintf(file, sizeof file, "server = %s\n", ipv6[i]));
        check(what, s.error, "vnc.txt: server is a name, or an address like 192.0.2.20. This version has no IPv6");
    }
    TRY("find in capitals", "server = Find\n", "");
    TRY("find with a port, which it does not need", "server = FIND:5901\n", "port=5901 ");
    TRY("find NAME", "server = find Anna's Mac\n", "server=find Anna's Mac ");
    TRY("... in capitals, with more spaces and a tab", "server = FIND \t  Anna\xe2\x80\x99s  Mac \n",
        "server=find Anna\xe2\x80\x99s  Mac ");
    TRY("... a colon belongs to the name", "server = find qemu:1\n", "server=find qemu:1 ");
    TRY("a computer that is called like find", "server = finder.local:5901\n", "server=finder.local port=5901 ");
}

static void addresses(void)
{
    static const uint32_t masks[] = {                          // /1 to /30, from Python
        0x80000000, 0xc0000000, 0xe0000000, 0xf0000000, 0xf8000000, 0xfc000000, 0xfe000000, 0xff000000,
        0xff800000, 0xffc00000, 0xffe00000, 0xfff00000, 0xfff80000, 0xfffc0000, 0xfffe0000, 0xffff0000,
        0xffff8000, 0xffffc000, 0xffffe000, 0xfffff000, 0xfffff800, 0xfffffc00, 0xfffffe00, 0xffffff00,
        0xffffff80, 0xffffffc0, 0xffffffe0, 0xfffffff0, 0xfffffff8, 0xfffffffc
    };
    static const struct { const char *address, *gateway; bool inside; } gateways[] = {     // from Python. 198.18.x.x: for tests
        { "192.0.2.10/24", "192.0.2.1", true },          { "192.0.2.10/24", "198.51.100.1", false },
        { "192.0.2.10/25", "192.0.2.126", true },        { "192.0.2.10/25", "192.0.2.129", false },
        { "198.51.100.130/26", "198.51.100.129", true }, { "198.51.100.130/26", "198.51.100.193", false },
        { "198.51.100.6/30", "198.51.100.5", true },     { "198.51.100.6/30", "198.51.100.9", false },
        { "198.18.5.4/22", "198.18.7.254", true },       { "198.18.5.4/22", "198.18.8.1", false },
        { "198.18.5.4/15", "198.19.255.254", true },     { "198.18.5.4/15", "198.51.100.1", false },
        { "169.254.10.10/16", "169.254.200.1", true },   { "169.254.10.10/16", "192.0.2.1", false },
        { "192.0.2.10/3", "198.51.100.1", true },        { "192.0.2.10/6", "198.51.100.1", false },
    };
    char file[100], what[100];
    struct settings s;
    int right = 0;
    for (int bits = 1; bits <= 30; bits++) {
        read_bytes(&s, file, snprintf(file, sizeof file, "address = 192.0.2.10/%d\n", bits));
        uint32_t mask = (uint32_t)s.mask[0] << 24 | s.mask[1] << 16 | s.mask[2] << 8 | s.mask[3];
        right += s.fixed && !*s.error && !strcmp(dotted(s.address), "192.0.2.10") && mask == masks[bits - 1];
    }
    snprintf(what, sizeof what, "%d", right);
    check("all 30 masks", what, "30");
    for (size_t i = 0; i < sizeof gateways / sizeof *gateways; i++) {
        int size = snprintf(file, sizeof file, "gateway = %s\naddress = %s\n", gateways[i].gateway, gateways[i].address);
        read_bytes(&s, file, size);
        snprintf(what, sizeof what, "address %s, gateway %s", gateways[i].address, gateways[i].gateway);
        check(what, !*s.error ? dotted(s.gateway) : s.gateway[0] ? "refused, but still there" : s.error,
              gateways[i].inside ? gateways[i].gateway : "vnc.txt: gateway and address are not in the same network");
    }
    refuse("address", "192.0.2.10|192.0.2.10/|192.0.2.10/0|192.0.2.10/33|192.0.2.10/24x|192.0.2.10/-1|192.0.2.10 24|192.0.2/24|"
           "192.0.2.10.1/24|192.0.256.10/24|192.0.2.010/24|192.0.2.09/24|192.0.00.10/24|192.0.2.0x10/24|192..2.10/24|.0.2.10/24|"
           "4294967488.0.2.10/24|192.0.2.10/255.255.255.0|mac.local|/24|no", "address is dhcp, or like 192.0.2.10/24");
    // No machine can have these: nobody, oneself, groups, everybody. Then the name of a network; and with /32 it is alone
    refuse("address", "0.0.0.0/24|0.0.0.0/0|127.0.0.1/8|224.0.0.251/24|239.1.2.3/8|240.0.0.1/4|255.255.255.255/24|192.0.2.255/24|"
           "192.0.2.127/25|192.0.2.0/24|192.0.2.128/25|198.18.0.0/15|192.0.2.10/32", "address is dhcp, or like 192.0.2.10/24");
    refuse("address", "10.0.0.2/31|192.0.2.10/31|192.0.2.11/31",               // right, but the network of Circle cannot do it
           "/31 does not work in this version, only a larger network like 192.0.2.10/24");
    static const struct { const char *address, *gateway, *error; } nobody[] = {
        #define OWN "vnc.txt: gateway is the address of this Pi, and has to be that of the router"
        #define WHOLE "vnc.txt: gateway is an address of the whole network, and has to be that of the router"
        { "10.0.0.2/24", "10.0.0.2", OWN }, { "10.0.0.2/24", "10.0.0.255", WHOLE }, { "10.0.0.2/24", "10.0.0.0", WHOLE },
        { "198.51.100.6/30", "198.51.100.6", OWN }, { "198.51.100.6/30", "198.51.100.7", WHOLE },
        { "198.51.100.6/30", "198.51.100.4", WHOLE }, { "192.0.2.10/25", "192.0.2.127", WHOLE },
        { "198.18.5.4/22", "198.18.7.255", WHOLE },
    };
    for (size_t i = 0; i < sizeof nobody / sizeof *nobody; i++) {
        snprintf(what, sizeof what, "address %s, gateway %s", nobody[i].address, nobody[i].gateway);
        read_bytes(&s, file, snprintf(file, sizeof file, "address = %s\ngateway = %s\n", nobody[i].address, nobody[i].gateway));
        check(what, s.gateway[0] ? "it is still there" : s.error, nobody[i].error);
    }
    TRY("an address like that in a larger network", "address = 198.18.5.4/22\ngateway = 198.18.6.0\n",
        "address=198.18.5.4/255.255.252.0 gateway=198.18.6.0 ");
    TRY("dns without a fixed address: no error, but it does nothing", "dns = 192.0.2.53\n", "dns=192.0.2.53 idle_dns ");
    TRY("... also when the address was a fixed one before", "dns = 192.0.2.53\naddress = 192.0.2.10/24\naddress = dhcp\n",
        "dns=192.0.2.53 idle_dns ");
    TRY("dns with a fixed address", "dns = 192.0.2.53\naddress = 192.0.2.10/24\n",
        "address=192.0.2.10/255.255.255.0 dns=192.0.2.53 ");
    refuse("gateway", "0.0.0.0|224.0.0.251|255.255.255.0|127.0.0.1|192.0.2.1/24|192.0.2.|1|router",
           "gateway is an address like 192.0.2.1");
    refuse("dns", "0.0.0.0|192.0.2.1 198.51.100.1", "dns is an address like 192.0.2.1");
    TRY("gateway without address", "gateway = 192.0.2.1\n", "ERROR vnc.txt: gateway needs a fixed address, but address is dhcp");
    TRY("one cable straight to the other computer", "address = 169.254.10.10/16\n", "address=169.254.10.10/255.255.0.0 ");
}

#ifdef WIFI
static void with_wifi(void)
{
    static const char hex[] = "0123456789abcdefABCDEF0123456789abcdefABCDEF0123456789abcdefABCD";
    char file[300], want[300];
    TRY("Wi-Fi", "wifi = Cafe \"home\"\nwifi_password = a b=c#d1\nwifi_country = th\n", "wifi=Cafe \"home\"/a b=c#d1/TH ");
    TRY("a name in Thai", "wifi = \u0e1a\u0e49\u0e32\u0e19\nwifi_password = 12345678\nwifi_country = DE\n", "wifi=\u0e1a\u0e49\u0e32\u0e19/12345678/DE ");
    TRY("Wi-Fi without its password: the radio stays off", "wifi = cafe\nwifi_country = TH\n",
        "wifi=//TH ERROR vnc.txt: wifi needs wifi_password too: this version joins only networks that have a password");
    TRY("Wi-Fi without its country", "wifi = cafe\nwifi_password = 12345678\n",
        "wifi=/12345678/ ERROR vnc.txt: wifi needs wifi_country too, like TH: each country has its own radio rules");
    TRY("7 characters", "wifi_password = 1234567\n", "ERROR vnc.txt, line 1: a Wi-Fi password has 8 to 63 characters");
    snprintf(file, sizeof file, "wifi = a\nwifi_country = US\nwifi_password = %.63s\n", hex);
    snprintf(want, sizeof want, "wifi=a/%.63s/US ", hex);
    try_bytes("63 characters", file, strlen(file), want);
    snprintf(file, sizeof file, "wifi = a\nwifi_country = US\nwifi_password = %s\n", hex);
    snprintf(want, sizeof want, "wifi=a/%s/US ", hex);
    try_bytes("the key itself, 64 digits", file, strlen(file), want);
    snprintf(file, sizeof file, "wifi_password = %.63sg\n", hex);
    try_bytes("64 characters, but no key", file, strlen(file), "ERROR vnc.txt, line 1: a Wi-Fi password has 8 to 63 characters");
    snprintf(file, sizeof file, "wifi_password = %s0\n", hex);
    try_bytes("65 characters", file, strlen(file), "ERROR vnc.txt, line 1: a Wi-Fi password has 8 to 63 characters");
    for (const char *const *c = (const char *const[]){ "49", "T", "THA", "T1", "Thailand", "[H", "\u0e44\u0e17", NULL }; *c; c++) {
        snprintf(file, sizeof file, "wifi_country = %s\n", *c);
        try_bytes("a country that is none", file, strlen(file), "ERROR vnc.txt, line 1: wifi_country is two letters, like TH or DE");
    }
    snprintf(file, sizeof file, "wifi = %.32s\nwifi_password = 12345678\nwifi_country = TH\n", hex);
    snprintf(want, sizeof want, "wifi=%.32s/12345678/TH ", hex);
    try_bytes("a name of 32 bytes, the longest", file, strlen(file), want);
    snprintf(file, sizeof file, "wifi = %.33s\nwifi_password = 12345678\nwifi_country = TH\n", hex);
    try_bytes("a name of 33 bytes", file, strlen(file), "wifi=/12345678/TH ERROR vnc.txt, line 1: wifi is too long");
    TRY("Wi-Fi left empty", "wifi =\nwifi_password =\nwifi_country =\n", "");
}
#else
static void no_wifi(void)                                      // settings that only the other version has: noticed, not checked
{
    TRY("Wi-Fi", "wifi = Cafe \"home\"\nwifi_password = a b=c#d1\nwifi_country = th\n", "wifi ");
    TRY("Wi-Fi without its country, which the other version wants", "wifi = cafe\n", "wifi ");
    TRY("a password and a country that the other version refuses", "wifi_password = 1234567\nwifi_country = 49\n", "");
    TRY("start", "start = /usr/bin/something --else\n", "start ");
    TRY("start and Wi-Fi left empty", "start =\nwifi =\n", "");
}
#endif

int main(int argc, char **argv)
{
    if (argc > 1) seeds = argv[1];
    files();
    forgiving();
    mistakes();
    lengths();
    servers();
    addresses();
#ifdef WIFI
    with_wifi();
#else
    no_wifi();
#endif
    return failed;
}
