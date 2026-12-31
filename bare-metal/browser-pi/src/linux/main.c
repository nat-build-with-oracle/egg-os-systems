// browser-pi on Linux. This program keeps everything going:
//   the keeper (root)   settings from the card, the network's state, the time, the browser, the watchdog, and the door
//   the door (nobody)   the connections from the network, and the picture on the monitor
#define _GNU_SOURCE
#include "../core/door.h"
#include "../core/monitor.h"
#include "../core/state.h"
#include "sha256.h"                                            // of ../../net-boot-pi/src
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <linux/watchdog.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { PORT = 9222, INSIDE = 9223, VISITORS = 24, DOOR_USER = 100, BROWSER_USER = 101 };
#ifndef BUILT
#define BUILT 1798416000                                       // 28 December 2026: it cannot be earlier than this
#endif
struct state *state;

// ---- host.h

struct wire { int fd; };

int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
int free_mb(void)
{
    char text[400] = "";
    const int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 1 << 20;
    if (read(fd, text, sizeof text - 1) < 0) *text = 0;
    close(fd);
    const char *const p = strstr(text, "MemAvailable:");
    return p ? atoi(p + 13) / 1024 : 1 << 20;
}
void pause_ms(int ms) { struct timespec t = { ms / 1000, ms % 1000 * 1000000l }; nanosleep(&t, NULL); }

void say(const char *format, ...)
{
    char line[600];
    const int64_t t = now_ms();
    int n = snprintf(line, sizeof line, "[%5d.%03d] ", (int)(t / 1000), (int)(t % 1000));
    va_list a;
    va_start(a, format);
    n += vsnprintf(line + n, sizeof line - (size_t)n - 1, format, a);
    va_end(a);
    if (n > (int)sizeof line - 2) n = sizeof line - 2;
    for (int i = 0; i < n; i++) if ((unsigned char)line[i] < ' ' || line[i] == 127) line[i] = '?';        // a page's address may be in it
    line[n++] = '\n';
    if (write(1, line, (size_t)n)) {}
}

static struct wire *wire(int fd)
{
    struct wire *w = malloc(sizeof *w);
    const int yes = 1;
    if (!w) return close(fd), NULL;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
    w->fd = fd;
    return w;
}

static int dial(uint32_t address, int port, int ms)            // -1: no
{
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(address) };
    struct pollfd p = { fd, POLLOUT, 0 };
    int wrong = 0;
    socklen_t n = sizeof wrong;
    if (fd < 0) return -1;
    if ((connect(fd, (struct sockaddr *)&to, sizeof to) && errno != EINPROGRESS) || poll(&p, 1, ms) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &wrong, &n) || wrong) return close(fd), -1;
    return fd;
}

struct wire *wire_to_browser(void) { const int fd = dial(INADDR_LOOPBACK, INSIDE, 3000); return fd < 0 ? NULL : wire(fd); }

long wire_read(struct wire *w, void *to, size_t most, int ms)
{
    struct pollfd p = { w->fd, POLLIN, 0 };
    const int n = poll(&p, 1, ms);
    if (!n) return -2;
    const long got = n < 0 ? -1 : recv(w->fd, to, most, MSG_DONTWAIT);
    return got < 0 ? (errno == EAGAIN || errno == EINTR ? -2 : -1) : got;
}

bool wire_write(struct wire *w, const void *from, size_t n)
{
    for (const char *p = from; n;) {
        const long gone = send(w->fd, p, n, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (gone > 0) { p += gone, n -= (size_t)gone; continue; }
        struct pollfd wait = { w->fd, POLLOUT, 0 };
        if ((gone < 0 && errno != EAGAIN && errno != EINTR) || poll(&wait, 1, 20000) != 1) return false;
    }
    return true;
}

bool wire_gone(struct wire *w) { struct pollfd p = { w->fd, POLLRDHUP, 0 }; return poll(&p, 1, 0) == 1; }
void wire_close(struct wire *w)        // hears the other side out first: closing with unread bytes is a reset, and that can take our answer away from it
{
    char rest[4096];
    shutdown(w->fd, SHUT_WR);
    for (int64_t end = now_ms() + 500; now_ms() < end;) {
        struct pollfd p = {.fd = w->fd, .events = POLLIN};
        if (poll(&p, 1, 100) > 0 && recv(w->fd, rest, sizeof rest, 0) <= 0) break;
    }
    close(w->fd);
    free(w);
}

static void in_background(void *(*what)(void *), void *with)
{
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 << 10);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, what, with)) { say("no thread: %s", strerror(errno)); _exit(1); }
}

// ---- the door

static int visitors;
struct guest { struct wire *w; char from[24]; };

static void *visit(void *with)
{
    struct guest g = *(struct guest *)with;
    free(with);
    door_visit(g.w, g.from);
    __atomic_sub_fetch(&visitors, 1, __ATOMIC_SEQ_CST);
    return NULL;
}

static void *guard(void *with) { (void)with; door_guard(); return NULL; }
static void *paint(void *with) { (void)with; door_paint(); return NULL; }

static struct { uint8_t *at; size_t pitch; int w, h; bool turned; } screen;

static void screen_open(void)                                  // without a monitor's memory it works all the same
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    const int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 32) return say("no screen, or not one with 32 bits");
    void *at = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (at == MAP_FAILED || (size_t)f.line_length * v.yres > f.smem_len) return say("no screen: %s", strerror(errno));
    screen.at = at, screen.pitch = f.line_length, screen.w = (int)v.xres, screen.h = (int)v.yres, screen.turned = v.red.offset == 0;
    say("screen %dx%d%s", screen.w, screen.h, screen.turned ? ", red first" : "");
}

static void *draw(void *with)
{
    (void)with;
    for (;; pause_ms(80)) {
        const uint32_t *from = monitor_draw();
        if (!from || !screen.at) continue;
        for (int y = 0; y < screen.h; y++) {
            uint32_t *to = (uint32_t *)(void *)(screen.at + (size_t)y * screen.pitch);
            const uint32_t *row = from + (size_t)y * (size_t)screen.w;
            if (screen.turned) for (int x = 0; x < screen.w; x++) to[x] = 0xff000000 | (row[x] & 0xff00) | row[x] >> 16 | (row[x] & 0xff) << 16;
            else for (int x = 0; x < screen.w; x++) to[x] = 0xff000000 | row[x];
        }
    }
    return NULL;
}

static void become(int user)                                   // for good
{
    if (setgroups(0, NULL) || setgid((gid_t)user) || setuid((uid_t)user) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
    prctl(PR_SET_PDEATHSIG, SIGKILL);                          // again: another user takes it away. Else an old browser keeps the port when we die
}

static void importance(const char *score) { const int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC); if (fd >= 0) { if (write(fd, score, strlen(score))) {} close(fd); } }

static void door(int listener)
{
    int before = state->browser_starts;
    signal(SIGPIPE, SIG_IGN);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    become(DOOR_USER);
    if (!monitor_start(screen.w, screen.h)) _exit(1);
    in_background(draw, NULL);
    in_background(paint, NULL);
    in_background(guard, NULL);
    for (;;) {
        struct pollfd p = { listener, POLLIN, 0 };
        const int n = poll(&p, 1, 200);
        if (before != state->browser_starts) before = state->browser_starts, door_forget();
        if (n != 1) continue;
        struct sockaddr_in from;
        socklen_t size = sizeof from;
        const int fd = accept4(listener, (struct sockaddr *)&from, &size, SOCK_CLOEXEC);
        if (fd < 0) continue;
        struct guest *g = malloc(sizeof *g);
        if (!g || __atomic_load_n(&visitors, __ATOMIC_SEQ_CST) >= VISITORS) { close(fd); free(g); continue; }
        g->w = wire(fd);
        if (!g->w) { free(g); continue; }
        inet_ntop(AF_INET, &from.sin_addr, g->from, sizeof g->from);
        __atomic_add_fetch(&visitors, 1, __ATOMIC_SEQ_CST);
        in_background(visit, g);
    }
}

// ---- the keeper

static void phase(enum phase p, const char *format, ...)
{
    char detail[sizeof state->detail];
    va_list a;
    va_start(a, format);
    vsnprintf(detail, sizeof detail, format, a);
    va_end(a);
    if (state->phase == p && !strcmp(state->detail, detail)) return;
    strcpy(state->detail, detail);
    state->phase = p;
    changed();
    say("STATE: %s%s%s", phase_name[p], *detail ? ", " : "", detail);
}

static bool line_of(const char *file, char *to, size_t size)   // the first one
{
    const int fd = open(file, O_RDONLY | O_CLOEXEC);
    const long n = fd < 0 ? -1 : read(fd, to, size - 1);
    if (fd >= 0) close(fd);
    to[n > 0 ? n : 0] = 0;
    to[strcspn(to, "\r\n")] = 0;
    return n > 0;
}

static char wifi[33], wifi_password[65], wifi_country[3];       // never in a log, never on the monitor. wifi: only if there is one on the card

static void pass_is(const uint8_t sum[32]) { memcpy(state->pass, sum, 32), state->has_pass = true; }

static const char *read_card(const char *file)                 // NULL, or what is wrong in it. An empty value changes nothing
{
    FILE *f = fopen(file, "re");
    char line[300], *value, its_name[sizeof wifi] = "", its_password[sizeof wifi_password] = "";
    const char *wrong = NULL;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (*line == '#' || !(value = strchr(line, '='))) continue;
        *value++ = 0;
        line[strcspn(line, " \t")] = 0;
        value += strspn(value, " \t");
        if (!strncmp(line, "wifi", 4)) {                       // to the end of the line: a name or a password may have spaces and # in it
            for (size_t n = strlen(value); n && strchr(" \t", value[n - 1]);) value[--n] = 0;
            const bool name = !strcmp(line, "wifi") || !strcmp(line, "wifi_name");      // net-boot-pi says wifi_name
            char *const to = name ? its_name : !strcmp(line, "wifi_password") ? its_password : !strcmp(line, "wifi_country") ? wifi_country : NULL;
            const size_t most = name ? sizeof wifi : to == its_password ? sizeof wifi_password : sizeof wifi_country;
            if (!to || !*value) continue;
            if (strlen(value) >= most) wrong = name ? "The name of the Wi-Fi is longer than 32 letters." : to == its_password ? "wifi_password is longer than 64 letters." : "wifi_country has two letters, like TH.";
            else strcpy(to, value);
            continue;
        }
        value[strcspn(value, " \t#")] = 0;
        if (strcmp(line, "token") || !*value) continue;
        struct sha256 h;
        uint8_t sum[32];
        if (strlen(value) < 16 || strlen(value) > 71) { wrong = "token = ... has 16 to 71 letters and digits."; continue; }
        sha256_begin(&h), sha256_more(&h, value, strlen(value)), sha256_end(&h, sum);
        pass_is(sum);
    }
    if (f) fclose(f);
    if (*its_name) strcpy(wifi, its_name), strcpy(wifi_password, its_password);            // a password belongs to the name in the same file
    else if (*its_password) strcpy(wifi_password, its_password);
    explicit_bzero(line, sizeof line), explicit_bzero(its_password, sizeof its_password);
    return wrong;
}

static bool settings(void)                                     // from the card, and what the loader has given along
{
    static const char word[] = "browser.token_sha256=";
    char words[2048];
    uint8_t sum[32];
    unsigned v;
    if (line_of("/proc/cmdline", words, sizeof words)) {
        const char *p = strstr(words, word);
        int i = 0;
        for (p = p ? p + sizeof word - 1 : ""; i < 32 && sscanf(p, "%2x", &v) == 1 && strspn(p, "0123456789abcdef") >= 2; i++, p += 2) sum[i] = (uint8_t)v;
        if (i == 32) pass_is(sum);
    }
    const char *wrong = read_card("/card/boot.txt"), *const later = read_card("/card/browser.txt");      // boot.txt: if net-boot-pi has started us
    if (later) wrong = later;
    const size_t n = strlen(wifi_password);
    if (!wrong && *wifi && n && n < 8) wrong = "wifi_password has at least 8 letters.";
    if (!wrong && n == 64 && strspn(wifi_password, "0123456789abcdefABCDEF") != 64) wrong = "wifi_password is longer than 63 letters.";
    for (char *c = wifi_country; *c; c++) *c &= ~32;
    if (!wrong && *wifi && (strlen(wifi_country) != 2 || strspn(wifi_country, "ABCDEFGHIJKLMNOPQRSTUVWXYZ") != 2)) wrong = "wifi_country has two letters, like TH.";
    if (!wrong && !state->has_pass) wrong = "There is no token. \"just mine\" on the computer writes one into browser.txt.";
    if (wrong) return phase(BAD_SETTINGS, "%s", wrong), false;
    uint8_t own[24];
    arc4random_buf(own, sizeof own);
    for (int i = 0; i < 24; i++) sprintf(state->token + 2 * i, "%02x", own[i]);
    return true;
}

static pid_t start(int user, char *const command[], char *const environment[], bool quiet)
{
    const pid_t p = fork();
    if (p) return p;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    signal(SIGPIPE, SIG_DFL);
    setsid();
    if (quiet) { const int fd = open("/dev/null", O_RDWR); dup2(fd, 0), dup2(fd, 1), dup2(fd, 2); }
    if (user) { importance("700"); become(user); if (chdir("/tmp/browser")) _exit(1); }
    execve(command[0], command, environment);
    _exit(127);
}

static void stop(pid_t *p) { if (*p > 0) kill(-*p, SIGKILL), kill(*p, SIGKILL); *p = 0; }

// The network cards with a device behind them. A cable that is plugged in goes first, then a Wi-Fi stick, then the Wi-Fi of the board. False: nothing at all
static void up(const char *name);
static bool line_of(const char *file, char *to, size_t size);
struct cards { char cable[IFNAMSIZ], air[2][IFNAMSIZ]; bool plugged; };
static struct cards cards(void)
{
    DIR *d = opendir("/sys/class/net");
    struct cards c = { 0 };
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[320], at[200], text[8];
        const char *const name = e->d_name;
        snprintf(path, sizeof path, "/sys/class/net/%s/device", name);
        const long n = *name == '.' || strlen(name) >= IFNAMSIZ ? -1 : readlink(path, at, sizeof at - 1);
        if (n < 0) continue;
        at[n] = 0;
        snprintf(path, sizeof path, "/sys/class/net/%s/phy80211", name);
        if (!access(path, F_OK)) {
            strcpy(c.air[strstr(at, "mmc") != NULL], name);     // [0]: a stick, [1]: the board's own
            continue;
        }
        up(name);                                              // before that it does not know about its cable
        snprintf(path, sizeof path, "/sys/class/net/%s/carrier", name);
        const bool plugged = line_of(path, text, sizeof text) && *text == '1';
        if (!*c.cable || (plugged && !c.plugged)) strcpy(c.cable, name), c.plugged = plugged;
    }
    if (d) closedir(d);
    return c;
}

// ---- Wi-Fi: wpa_supplicant does the work, and tells us how it goes over a socket

static struct { pid_t pid; int fd; char name[IFNAMSIZ]; bool joined, wrong, missing; int64_t since; } air = { .fd = -1 };
#define AIR_CONFIG "/run/wifi.conf"
#define AIR_SOCKETS "/run/wifi"
#define AIR_ME "/run/wifi-keeper"

static void air_stop(void)
{
    stop(&air.pid);
    if (air.fd >= 0) close(air.fd);
    unlink(AIR_ME), unlink(AIR_CONFIG);
    memset(&air, 0, sizeof air), air.fd = -1;
}

static bool air_start(const char *name)
{
    char *const command[] = { "/usr/bin/wpa_supplicant", "-i", (char *)name, "-c", AIR_CONFIG, "-D", "nl80211", NULL };
    char *const around[] = { "PATH=/bin", NULL };
    const int fd = open(AIR_CONFIG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    dprintf(fd, "ctrl_interface=" AIR_SOCKETS "\ncountry=%s\nap_scan=1\nnetwork={\n scan_ssid=1\n ssid=", wifi_country);
    for (const char *c = wifi; *c; c++) dprintf(fd, "%02x", (uint8_t)*c);
    if (!*wifi_password) dprintf(fd, "\n key_mgmt=NONE\n}\n");
    else dprintf(fd, strlen(wifi_password) == 64 ? "\n psk=%s\n" : "\n psk=\"%s\"\n", wifi_password), dprintf(fd, " key_mgmt=WPA-PSK WPA-PSK-SHA256\n ieee80211w=1\n}\n");
    close(fd);
    air.pid = start(0, command, around, true);
    air.since = now_ms();
    strcpy(air.name, name);
    return true;
}

static void air_look(void)                                     // what wpa_supplicant has told since the last time
{
    char text[600];
    if (air.fd < 0) {
        struct sockaddr_un me = { .sun_family = AF_UNIX, .sun_path = AIR_ME }, it = { .sun_family = AF_UNIX };
        snprintf(it.sun_path, sizeof it.sun_path, AIR_SOCKETS "/%s", air.name);
        const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        unlink(AIR_ME);
        if (bind(fd, (struct sockaddr *)&me, sizeof me) || connect(fd, (struct sockaddr *)&it, sizeof it) || send(fd, "ATTACH", 6, 0) != 6) return (void)close(fd);
        if (send(fd, "STATUS", 6, 0)) {}                       // it may have joined before we listened
        air.fd = fd;
    }
    for (long n; (n = recv(air.fd, text, sizeof text - 1, 0)) > 0;) {
        text[n] = 0;
        if (strstr(text, "CTRL-EVENT-CONNECTED") || strstr(text, "wpa_state=COMPLETED")) air.joined = true, air.wrong = air.missing = false, say("WIFI: joined over %s", air.name);
        else if (strstr(text, "CTRL-EVENT-DISCONNECTED")) { if (air.joined) say("WIFI: lost"); air.joined = false, air.since = now_ms(); }
        if (strstr(text, "WRONG_KEY")) air.wrong = true;
        if (strstr(text, "CTRL-EVENT-NETWORK-NOT-FOUND")) air.missing = !air.wrong;
        if (strstr(text, "Trying to associate") || strstr(text, "Associated with")) air.missing = false;
    }
}

static void up(const char *name)
{
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct ifreq r = { 0 };
    strcpy(r.ifr_name, name);
    if (!ioctl(fd, SIOCGIFFLAGS, &r) && !(r.ifr_flags & IFF_UP)) r.ifr_flags |= IFF_UP, ioctl(fd, SIOCSIFFLAGS, &r);
    close(fd);
}

static void down(const char *name)                             // takes its address away, and with it its routes
{
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct ifreq r = { .ifr_addr.sa_family = AF_INET };
    strcpy(r.ifr_name, name);
    ioctl(fd, SIOCSIFADDR, &r);
    close(fd);
}

static bool internet(void)                                     // three that everybody reaches; one answer is enough
{
    static const uint32_t who[] = { 0x01010101, 0x08080808, 0x09090909 };
    static unsigned turn;
    for (int i = 0; i < 3; i++, turn++) {
        const int fd = dial(who[turn % 3], 443, 2500);
        if (fd >= 0) return close(fd), true;
    }
    return false;
}

static bool ask_time(const char *who)                          // SNTP
{
    struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *a = NULL;
    uint8_t q[48] = { 0x23 }, r[48];
    if (getaddrinfo(who, "123", &want, &a)) return false;
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct pollfd p = { fd, POLLIN, 0 };
    arc4random_buf(q + 40, 8);                                 // the answer repeats it: so nobody can answer who did not see the question
    const bool got = !connect(fd, a->ai_addr, a->ai_addrlen) && send(fd, q, 48, 0) == 48 && poll(&p, 1, 2500) == 1 && recv(fd, r, 48, 0) == 48;
    freeaddrinfo(a);
    close(fd);
    if (!got || (r[0] & 7) != 4 || !r[1] || r[1] > 15 || memcmp(r + 24, q + 40, 8)) return false;
    const uint32_t s = (uint32_t)r[40] << 24 | (uint32_t)r[41] << 16 | (uint32_t)r[42] << 8 | r[43], part = (uint32_t)r[44] << 24 | (uint32_t)r[45] << 16;
    const int64_t unix_time = (int64_t)s - 2208988800ll + (s < 2208988800u ? 1ll << 32 : 0);    // from 2036 on it counts from 0 again
    if (unix_time < BUILT) return false;
    const struct timeval t = { unix_time, part / 4295 };
    if (settimeofday(&t, NULL)) return false;
    char text[40];
    strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S UTC", gmtime(&t.tv_sec));
    say("TIME: %s from %s", text, who);
    return true;
}

static bool set_time(void) { return ask_time("time.cloudflare.com") || ask_time("time.google.com") || ask_time("pool.ntp.org"); }

// The button of the ReSpeaker 2-Mics HAT, GPIO 17 to ground, held for three seconds: the board starts again, and net-boot-pi gets what the server has then.
// As in net-boot-pi's own systems. Without the HAT the pin stays high
static void restart(void)
{
    say("RESTART: the button");
    if (!access("/proc/device-tree/reserved-memory/net-boot@61000", F_OK)) {   // the loader's note, whom it has started. It shall not take this for a failure
        const int fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        volatile uint32_t *const at = fd < 0 ? MAP_FAILED : mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x61000);
        if (at != MAP_FAILED) for (int i = 0; i < 16; i++) at[i] = 0;
        else say("RESTART: the loader's note stays: %s", strerror(errno));
    }
    pause_ms(700);                                             // time to read it
    reboot(RB_AUTOBOOT);
}

static void *button(void *with)
{
    enum { BUTTON = 17, TICK = 20, HOLD = 3000 };
    struct gpio_v2_line_request r = { .offsets = { BUTTON }, .num_lines = 1, .consumer = "button" };
    struct gpio_v2_line_values v = { .mask = 1 };
    const int chip = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC);
    r.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    if (chip < 0 || ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &r) < 0) return say("no button: %s", strerror(errno)), with;
    for (int held = 0, told = 0;; pause_ms(TICK)) {
        v.bits = 0;
        const bool down = !ioctl(r.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) && !(v.bits & 1);
        held = down ? held + TICK : 0;
        const int left = held < 500 ? 0 : (HOLD - held + 999) / 1000;          // seconds. A short press does nothing
        if (held >= HOLD) snprintf(state->warning, sizeof state->warning, "RESTART"), state->warning_until = now_ms() + 5000, changed(), restart();
        else if (left != told) {
            if (left) snprintf(state->warning, sizeof state->warning, "RESTART IN %d", left);
            state->warning_until = left ? now_ms() + 1500 : 0, told = left, changed();
        }
    }
}

// The watchdog of the chip starts the board again after 15 s without food. It gets it as long as the main loop comes by: without the internet one round takes up to
// half a minute, and that is no failure
static int64_t alive;
static void *feed(void *with)
{
    const int dog = open("/dev/watchdog", O_WRONLY | O_CLOEXEC);
    int seconds = 15;
    if (dog < 0 || ioctl(dog, WDIOC_SETTIMEOUT, &seconds)) say("no watchdog");
    for (; dog >= 0; pause_ms(1000))
        if (now_ms() - __atomic_load_n(&alive, __ATOMIC_RELAXED) < 60000 && write(dog, "", 1)) {}
    return with;
}

static bool listens(void) { const int fd = dial(INADDR_LOOPBACK, INSIDE, 1500); if (fd >= 0) close(fd); return fd >= 0; }

int main(void)
{
    char name[IFNAMSIZ], had[IFNAMSIZ] = "", text[64], size[32], token[100];
    pid_t browser = 0, dhcp = 0, doors = 0;
    int64_t started = 0, tried = -100000, asked = 0, clock_set = 0, knocked = 0, fell = 0, air_fell = -100000;
    bool online = false, own_turn = false;
    int deaf = 0, page_w, page_h;

    state = mmap(NULL, sizeof *state, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (state == MAP_FAILED) return 1;
    state->port = PORT;
    signal(SIGPIPE, SIG_IGN);
    importance("-900");
    say("browser-pi %s", VERSION);
    alive = now_ms();
    in_background(feed, NULL);
    screen_open();
    if (!screen.at) screen.w = 1280, screen.h = 720;
    monitor_page_size(screen.w, screen.h, &page_w, &page_h);
    snprintf(size, sizeof size, "%dx%d", page_w, page_h);

    const int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), yes = 1;
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(PORT) };
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(listener, (struct sockaddr *)&me, sizeof me) || listen(listener, 16)) return say("port %d: %s", PORT, strerror(errno)), 1;
    in_background(button, NULL);
    const bool good = settings();
    snprintf(token, sizeof token, "BLOOD_BROWSER_TOKEN=%s", state->token);
    char port[] = "9223";
    char *const command[] = { "/usr/bin/blood-browser", "serve", "--mcp", "--port", port, "--window-size", size, NULL };
    char *const around[] = { token, "HOME=/tmp/browser", "PATH=/bin", "TZ=UTC", NULL };

    for (;; pause_ms(200)) {
        __atomic_store_n(&alive, now_ms(), __ATOMIC_RELAXED);
        int how;
        for (pid_t p; (p = waitpid(-1, &how, WNOHANG)) > 0;) {
            if (p == doors) doors = 0, say("DOOR: stopped (%d). It starts again", how);
            if (p == dhcp) dhcp = 0;
            if (p == air.pid) say("WIFI: wpa_supplicant stopped (%d)", how), air.pid = 0, air_stop(), air_fell = now_ms();
            if (p == browser) {
                say("BROWSER: stopped (%s %d)", WIFSIGNALED(how) ? "signal" : "exit code", WIFSIGNALED(how) ? WTERMSIG(how) : WEXITSTATUS(how));
                kill(-p, SIGKILL);
                browser = 0, fell = now_ms();
            }
        }
        if (!doors) {
            doors = fork();
            if (!doors) { door(listener); _exit(1); }
            if (doors < 0) doors = 0;
        }
        if (!good) continue;
        const int64_t now = now_ms();

        // from the plug to the address
        const struct cards c = cards();
        const bool by_air = !c.plugged && *wifi && (*c.air[0] || *c.air[1]);
        if (air.pid && !air.joined && now - air.since > 40000) own_turn = !own_turn, air_stop();     // then the other one tries it, if there are two
        const char *const card = *c.air[own_turn] ? c.air[own_turn] : c.air[!own_turn];
        strcpy(name, by_air ? card : c.cable);
        if (air.pid && (!by_air || strcmp(air.name, name))) air_stop();
        if (by_air && !air.pid && now - air_fell > 2000) air_start(name);
        if (by_air && air.pid) air_look();
        const bool there = *name;
        if (strcmp(name, had)) {                               // another way than before: the old address goes
            stop(&dhcp), unlink("/run/address");
            if (*had) down(had);
            strcpy(had, name), snprintf(state->adapter, sizeof state->adapter, "%s", name);
        }
        if (!there || (by_air ? !air.joined : !c.plugged)) {
            stop(&dhcp), unlink("/run/address"), online = false, tried = -100000;
            if (*state->address) *state->address = 0, changed();
            if (!by_air) phase(there ? NO_CABLE : NO_ADAPTER, "%s", *wifi || !(*c.air[0] || *c.air[1]) ? "" : "Or Wi-Fi: write wifi, wifi_password and wifi_country into browser.txt.");
            else if (air.wrong) phase(WRONG_PASSWORD, "%s", "");
            else if (air.missing) phase(NO_NETWORK, "%s", "");
            else phase(JOINS_WIFI, "%s", "");
            continue;
        }
        if (!dhcp) {
            char *const ask[] = { "/bin/busybox", "udhcpc", "-f", "-i", name, "-s", "/etc/dhcp", "-t", "4", "-T", "2", "-A", "3", "-x", "hostname:browser-pi", NULL };
            char *const with[] = { "PATH=/bin", NULL };
            dhcp = start(0, ask, with, true);
        }
        if (!line_of("/run/address", text, sizeof state->address)) {
            online = false, tried = -100000;
            if (*state->address) *state->address = 0, changed();
            phase(NO_LEASE, "%s", "");
            continue;
        }
        if (strcmp(text, state->address)) strcpy(state->address, text), changed(), say("ADDRESS: %s", text), tried = -100000;

        // the internet and the time
        if (now - tried > (online ? 30000 : 3000)) {
            const bool was = online;
            online = internet() || (was && internet());
            tried = now_ms();
        }
        if (!online) { phase(NO_INTERNET, "Address: %s", state->address); continue; }
        if ((!clock_set || now - clock_set > 3600000) && now - asked > 2000) {
            if (set_time()) clock_set = now_ms();
            else if (clock_set) clock_set += 60000;
            asked = now_ms();
        }
        if (!clock_set) { phase(NO_TIME, "%s", ""); continue; }

        // the browser
        if (!browser) {
            if (fell && now - fell < 1000) { phase(BROWSER_STARTS, "%s", ""); continue; }
            state->browser_starts++;
            browser = start(BROWSER_USER, command, around, true);
            started = knocked = now, deaf = 0;
            phase(BROWSER_STARTS, "%s", "");
        }
        if (state->phase != READY || now - knocked > 5000) {
            const bool hears = listens();
            knocked = now_ms(), deaf = hears ? 0 : deaf + 1;
            if (hears) phase(READY, "%s", "");
            else if (now - started > 20000 && deaf > 3) say("BROWSER: does not listen"), stop(&browser), fell = now_ms();
            else if (state->phase != READY) phase(BROWSER_STARTS, "%s", "");
        }
    }
}
