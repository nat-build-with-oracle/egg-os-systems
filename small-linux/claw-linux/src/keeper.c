// The keeper of claw-linux, as root: the settings on the card, the network, the time, the watchdog, the button. And the only ways out for the others:
//   thClaws      127.0.0.1:4000 in the network "claw"   ->  the door, with the token of this Pi. Only questions to the model
//                or, if the door in claw.txt begins with https:// -> direct (a program of its own, in Rust), which alone has the key of the model and asks it over TLS
//   the desk     127.0.0.1:2222 in the network "pi"     ->  ssh of the computer to look at
// Both networks have nothing else in them, not even a card. So nobody but the keeper's own children reaches the real one, whatever a firewall says. One thing listens
// in the real one: orders.h, UDP port 6481, for orders signed with the key whose other half stands in boot.txt.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/gpio.h>
#include <linux/watchdog.h>
#include <net/if.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { DOOR_USER = 100, KEY_USER = 103, PI_USER = 1000, AT_ONCE = 8, HEAD = 16384 };
#ifndef BUILT
#define BUILT 1798416000                                       // 28 December 2026: it cannot be earlier than this
#endif

static int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
static void pause_ms(int ms) { usleep((unsigned)ms * 1000); }

static void say(const char *format, ...)
{
    char text[400] = "<5>claw: ";
    static int log = -2;
    int n = (int)strlen(text);
    va_list a;
    va_start(a, format);
    n += vsnprintf(text + n, sizeof text - (size_t)n - 1, format, a);
    va_end(a);
    if (n > (int)sizeof text - 2) n = sizeof text - 2;
    text[n++] = '\n';                                          // without it a line stays hidden until the next one comes: the last words would be missing
    // To the kernel's log and nowhere else: the recorder carries it on. On the real board whoever wrote to the serial port stood still for ever, 29 December 2026
    if (log == -2) log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (log >= 0 && write(log, text, (size_t)n)) {}
}

static char token[200], wifi_password[65];
#include "trial.h"
#include "orders.h"

static void put(const char *file, const char *text, mode_t mode, uid_t owner)   // all at once: a reader never sees half of it
{
    char new[100];
    snprintf(new, sizeof new, "%s.new", file);
    unlink(new);
    const int fd = open(new, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, text, strlen(text)) < 0 || fchown(fd, owner, owner) || fchmod(fd, mode)) say("cannot write %s: %s", file, strerror(errno));
    if (fd >= 0) close(fd);
    rename(new, file);
}

// ---- the settings: boot.txt of net-boot-pi (the Wi-Fi) and claw.txt, both on the card, which nobody else here can read

static struct way { char host[64]; int port; } door, look, server;     // host: an address. port 0: not said
static char far_host[100], far_port[6] = "443", clock_name[100] = "time.cloudflare.com";                 // the door as a name, over TLS: then "direct" goes there
static char base[80], model[80], tools[200], wifi[33], wifi_country[3] = "TH", look_user[33], host_key[200];
static char wrong[120];                                        // the first line that cannot be meant so. Never what stands behind the =

static bool made_of(const char *s, const char *letters) { return s[strspn(s, letters)] == 0; }
#define LETTERS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"

static bool address(const char *text, struct way *w, int usual)                 // 192.0.2.1 or 192.0.2.1:22. No names: there is nobody here to ask for them
{
    char host[64];
    struct in_addr a;
    snprintf(host, sizeof host, "%s", text);
    char *const colon = strchr(host, ':');
    if (colon) *colon = 0;
    const int port = colon ? atoi(colon + 1) : usual;
    if (inet_pton(AF_INET, host, &a) != 1 || port < 1 || port > 65535) return false;
    strcpy(w->host, host), w->port = port;
    return true;
}

static void settle(const char *name, char *value, bool spaces)
{
    const size_t n = strlen(value);
#define BAD(why) do { if (!*wrong) snprintf(wrong, sizeof wrong, "%s: %s", name, why); return; } while (0)
    if (!n) return;
    if (spaces) {
        char *const to = !strcmp(name, "wifi_password") ? wifi_password : !strcmp(name, "wifi_country") ? wifi_country : wifi;
        const size_t most = to == wifi_password ? 64 : to == wifi_country ? 2 : 32;
        if (n > most) BAD("too long");
        strcpy(to, value);
    } else if (!strcmp(name, "door")) {                        // http://192.0.2.1:6417/api/coding/paas/v4
        char host[64];
        if (!strncmp(value, "https://", 8)) {                  // https://NAME/PATH: with model.key, and without a token
            char *const name_ = value + 8, *const path = name_ + strcspn(name_, "/");
            if (strlen(path) >= sizeof base || !made_of(path, LETTERS "/._-")) BAD("not a name like https://door.example/v1");
            strcpy(base, path);
            for (size_t l = strlen(base); l && base[l - 1] == '/';) base[--l] = 0;
            *path = 0;
            char *const colon = strchr(name_, ':');
            if (colon) *colon = 0;
            if (strlen(name_) >= sizeof far_host || !strchr(name_, '.') || !made_of(name_, LETTERS ".-") ||
                (colon && (strlen(colon + 1) > 5 || !made_of(colon + 1, "0123456789") || atoi(colon + 1) < 1 || atoi(colon + 1) > 65535))) BAD("not a name like https://door.example/v1");
            strcpy(far_host, name_);
            if (colon) strcpy(far_port, colon + 1);
            return;
        }
        if (strncmp(value, "http://", 7)) BAD("it begins with http:// or https://");
        const size_t h = strcspn(value + 7, "/");
        if (h >= sizeof host || strlen(value + 7 + h) >= sizeof base || !made_of(value + 7 + h, LETTERS "/._-")) BAD("not an address like http://192.0.2.1:6417/v1");
        memcpy(host, value + 7, h), host[h] = 0;
        if (!address(host, &door, 80)) BAD("not an address like http://192.0.2.1:6417/v1");
        strcpy(base, value + 7 + h);
        for (size_t l = strlen(base); l && base[l - 1] == '/';) base[--l] = 0;
    } else if (!strcmp(name, "token")) {
        if (n < 32 || n >= sizeof token || !made_of(value, LETTERS "-._~+/=")) BAD("32 to 199 letters and digits");
        strcpy(token, value);
    } else if (!strcmp(name, "key") || !strcmp(name, "system")) {               // of boot.txt. Only for a loader that leaves no note
        if (*note.what) return;
        if (*name == 's') { if (n < sizeof note.system && made_of(value, LETTERS "-_.")) strcpy(note.system, value); return; }
        uint8_t key[32];
        if (n != 64 || !made_of(value, "0123456789abcdefABCDEF")) return;       // then the loader has said so already
        for (int i = 0; i < 32; i++) { unsigned v; sscanf(value + 2 * i, "%2x", &v), key[i] = (uint8_t)v; }
        memcpy(note.key, key, sizeof key), note.has_key = 1;
    } else if (!strcmp(name, "server")) {                      // of boot.txt
        address(value, &server, 6480);
    } else if (!strcmp(name, "model")) {
        if (n >= sizeof model - 4 || !made_of(value, LETTERS "-._/:")) BAD("letters and digits, - . _ / :");
        snprintf(model, sizeof model, "%s%s", strncmp(value, "oai/", 4) ? "oai/" : "", value);
    } else if (!strcmp(name, "tools")) {
        if (n >= sizeof tools || !made_of(value, LETTERS "_,")) BAD("all, or names with commas and no spaces");
        strcpy(tools, value);
    } else if (!strcmp(name, "time")) {
        if (n >= sizeof clock_name || !made_of(value, LETTERS ".-")) BAD("a name like time.example");
        strcpy(clock_name, value);
    } else if (!strcmp(name, "look")) {                        // nat@192.0.2.1
        char *const at = strchr(value, '@');
        if (!at || at == value || at - value > 32 || !address(at + 1, &look, 22)) BAD("like name@192.0.2.1");
        *at = 0;
        if (!made_of(value, LETTERS "-._") || *value == '-') BAD("like name@192.0.2.1");
        strcpy(look_user, value);
    } else if (!strcmp(name, "look_host_key")) {
        if (n >= sizeof host_key || strncmp(value, "ssh-ed25519 ", 12) || !made_of(value + 12, LETTERS "+/=")) BAD("ssh-ed25519 and one long word");
        strcpy(host_key, value);
    }
#undef BAD
}

static void read_file(const char *file)
{
    FILE *f = fopen(file, "re");
    char text[400], *value;
    while (f && fgets(text, sizeof text, f)) {
        text[strcspn(text, "\r\n")] = 0;
        if (*text == '#' || !(value = strchr(text, '='))) continue;
        *value++ = 0;
        text[strcspn(text, " \t")] = 0;
        value += strspn(value, " \t");
        for (size_t n = strlen(value); n && strchr(" \t", value[n - 1]);) value[--n] = 0;
        const bool air = !strncmp(text, "wifi", 4);            // to the end of the line: a name or a password may have a # in it
        if (!air) { char *const note = strstr(value, " #"); if (note) for (*note = 0, value[strcspn(value, "\t")] = 0; *value && value[strlen(value) - 1] == ' ';) value[strlen(value) - 1] = 0; }
        settle(text, value, air);
    }
    if (f) fclose(f);
    explicit_bzero(text, sizeof text);
}

static void settings(void)
{
    char for_what[10], orders_key[65];
    if (word(" claw.card=", for_what, sizeof for_what)) {      // here to upgrade the card (upgrade.c): then boot.txt stays closed, and the key came with the signed plan
        for_card = true, memset(note.key, 0, sizeof note.key), note.has_key = word(" claw.key=", orders_key, sizeof orders_key) && strlen(orders_key) == 64;
        for (int i = 0; i < 32 && note.has_key; i++) { unsigned v; if (sscanf(orders_key + 2 * i, "%2x", &v) != 1) note.has_key = 0; else note.key[i] = (uint8_t)v; }
        return;
    }
    say("asks the card");
    for (int i = 0; i < 100 && mount("/dev/mmcblk0p1", "/card", "vfat", MS_RDONLY | MS_NOEXEC | MS_NOSUID | MS_NODEV, "umask=077"); i++) pause_ms(100);
    read_file("/card/boot.txt"), read_file("/card/claw.txt");
    // A system can bring its own door and model in the words of its plan, which was signed. claw.txt stays as it is, for the other system that reads the same card
    char mine[200];
    if (word(" claw.door=", mine, sizeof mine)) door = (struct way){ 0 }, *base = *far_host = 0, strcpy(far_port, "443"), settle("door", mine, false);
    if (word(" claw.model=", mine, sizeof mine)) *model = 0, settle("model", mine, false);
    mkdir("/run/look", 0755);
    char key[1000];
    const int fd = open("/card/claw.key", O_RDONLY | O_CLOEXEC);                // for ssh, as dropbear writes it: bytes, not text
    const long n = fd < 0 ? 0 : read(fd, key, sizeof key);
    if (fd >= 0) close(fd);
    unlink("/run/look/key");
    const int to = n > 0 ? open("/run/look/key", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0400) : -1;
    if (to >= 0) { if (write(to, key, (size_t)n) != n || fchown(to, PI_USER, PI_USER)) unlink("/run/look/key"); close(to); }
    explicit_bzero(key, sizeof key);
    if (umount("/card")) say("the card stays open: %s", strerror(errno));
    if (server.port || door.port) put("/run/state/home", server.port ? server.host : door.host, 0400, 0);          // the recorder writes to it
    say("the card has answered");
    if (look.port && *host_key) {
        char text[400];
        snprintf(text, sizeof text, "127.0.0.1 %s\n", host_key);
        put("/run/look/known", text, 0444, 0), put("/run/look/user", look_user, 0444, 0);
    }
    if (*model) put("/run/state/model", model, 0444, 0);
    if (*tools) put("/run/state/tools", tools, 0444, 0);
    if (*wrong) say("SETTINGS: %s", wrong);
}

// ---- the two networks that lead nowhere

static void in_network(const char *name, int port, int *listener)               // makes it if it is not there, and listens in it
{
    char at[60];
    const int home = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
    snprintf(at, sizeof at, "/run/netns/%s", name);
    mkdir("/run/netns", 0755);
    int there = open(at, O_RDONLY | O_CLOEXEC);
    if (there < 0 || setns(there, CLONE_NEWNET)) {
        const int file = open(at, O_RDONLY | O_CREAT | O_CLOEXEC, 0444);
        close(file);
        if (unshare(CLONE_NEWNET) || mount("/proc/self/ns/net", at, NULL, MS_BIND, NULL)) { say("no network %s: %s", name, strerror(errno)); _exit(1); }
        const int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        struct ifreq r = { .ifr_name = "lo", .ifr_flags = IFF_UP | IFF_RUNNING };
        if (ioctl(s, SIOCSIFFLAGS, &r)) say("%s: lo: %s", name, strerror(errno));
        close(s);
    }
    const int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), yes = 1;
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (bind(s, (struct sockaddr *)&me, sizeof me) || listen(s, 16)) { say("%s: port %d: %s", name, port, strerror(errno)); _exit(1); }
    if (setns(home, CLONE_NEWNET)) _exit(1);                   // the socket stays where it was made
    close(home);
    if (there >= 0) close(there);
    *listener = s;
}

static int dial(const struct way *w, int ms)                   // -1: no
{
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)w->port) };
    struct pollfd p = { fd, POLLOUT, 0 };
    int bad = 0;
    socklen_t n = sizeof bad;
    if (fd < 0 || !w->port || inet_pton(AF_INET, w->host, &to.sin_addr) != 1) return close(fd), -1;
    if ((connect(fd, (struct sockaddr *)&to, sizeof to) && errno != EINPROGRESS) || poll(&p, 1, ms) != 1 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &bad, &n) || bad) return close(fd), -1;
    return fd;
}

static bool give(int fd, const char *from, size_t n)
{
    while (n) {
        const long gone = send(fd, from, n, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (gone > 0) { from += gone, n -= (size_t)gone; continue; }
        struct pollfd p = { fd, POLLOUT, 0 };
        if ((gone < 0 && errno != EAGAIN && errno != EINTR) || poll(&p, 1, 30000) != 1) return false;
    }
    return true;
}

static int *refused;                                           // shared with those who carry the questions: the door has just said 429. Then the keeper looks at once
static void both_ways(int a, int b, int quiet_ms)              // until both sides have ended, or nothing came for so long
{
    char piece[16384];
    struct pollfd p[2] = { { a, POLLIN, 0 }, { b, POLLIN, 0 } };
    for (int open = 2; open && poll(p, 2, quiet_ms) > 0;)
        for (int i = 0; i < 2; i++) {
            if (!p[i].revents) continue;
            const long n = recv(p[i].fd, piece, sizeof piece, MSG_DONTWAIT);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n >= 12 && i && !memcmp(piece, "HTTP/1.", 7) && !memcmp(piece + 8, " 429", 4)) __atomic_store_n(refused, 1, __ATOMIC_RELAXED);
            if (n > 0) { if (!give(i ? a : b, piece, (size_t)n)) return; continue; }
            shutdown(i ? a : b, SHUT_WR);
            p[i].fd = -1, open--;
            if (n < 0 || i) return;                            // the far side is done: so is this
        }
}

static void refuse(int fd, const char *status, const char *why)
{
    char text[400];
    const int n = snprintf(text, sizeof text, "HTTP/1.1 %s\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %d\r\n\r\n{\"error\":{\"message\":\"%s\"}}", status, (int)strlen(why) + 24, why);
    give(fd, text, (size_t)n);
    say("DOOR: refused: %s", why);
}

static void ask_door(int fd)                                   // one question of thClaws: its head gets the token, the rest goes through as it is
{
    static char head[HEAD + 1], out[HEAD + 600];
    size_t n = 0;
    char *end = NULL;
    struct pollfd p = { fd, POLLIN, 0 };
    while (n < HEAD && !end) {
        if (poll(&p, 1, 20000) != 1) return;
        const long got = recv(fd, head + n, HEAD - n, 0);
        if (got <= 0) return;
        head[n += (size_t)got] = 0;
        end = strstr(head, "\r\n\r\n");
    }
    if (!end) return refuse(fd, "431 Too Large", "the head of this question is too long");
    static const char only[] = "POST /v1/chat/completions HTTP/1.1\r\n";
    if (strncmp(head, only, sizeof only - 1)) return refuse(fd, "404 Not Found", "only questions to the model go through here");
    if (!door.port || !*token) return refuse(fd, "503 Service Unavailable", "claw.txt on the card names no door or no token");
    int o = snprintf(out, sizeof out, "POST %s/chat/completions HTTP/1.1\r\nHost: %s:%d\r\nAuthorization: Bearer %s\r\nConnection: close\r\n", base, door.host, door.port, token);
    *end = 0;
    for (char *l = head + sizeof only - 1, *next; l && l < end; l = next) {
        next = strstr(l, "\r\n");
        if (next) *next = 0, next += 2;
        if (!strncasecmp(l, "authorization:", 14) || !strncasecmp(l, "host:", 5) || !strncasecmp(l, "connection:", 11) || !strncasecmp(l, "proxy-", 6)) continue;
        o += snprintf(out + o, sizeof out - (size_t)o, "%s\r\n", l);
    }
    o += snprintf(out + o, sizeof out - (size_t)o, "\r\n");
    const int there = dial(&door, 8000);
    if (there < 0) return refuse(fd, "502 Bad Gateway", "the door does not answer");
    const int64_t begin = now_ms();
    if (give(there, out, (size_t)o) && give(there, end + 4, n - (size_t)(end + 4 - head))) both_ways(fd, there, 300000);
    explicit_bzero(out, sizeof out);
    close(there);
    say("DOOR: a question, %d.%d s", (int)((now_ms() - begin) / 1000), (int)((now_ms() - begin) / 100 % 10));
}

static void serve(int listener, bool model_way)                // a process of its own, without rights. For each connection another one
{
    int running = 0;
    if (orders_pipe >= 0) close(orders_pipe);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (setgroups(0, NULL) || setgid(DOOR_USER) || setuid(DOOR_USER) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    prctl(PR_SET_DUMPABLE, 0);                                 // the token is in its memory
    if (!model_way) explicit_bzero(token, sizeof token);
    explicit_bzero(wifi_password, sizeof wifi_password);
    for (;;) {
        while (waitpid(-1, NULL, running >= AT_ONCE ? 0 : WNOHANG) > 0) running--;
        struct pollfd p = { listener, POLLIN, 0 };
        if (poll(&p, 1, 1000) != 1) continue;
        const int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) continue;
        const pid_t child = fork();
        if (!child) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            close(listener);                                   // a long look at the other computer must not keep the port from a new keeper
            if (model_way) ask_door(fd);
            else { const int there = dial(&look, 8000); if (there >= 0) both_ways(fd, there, -1); }
            shutdown(fd, SHUT_WR);
            _exit(0);
        }
        running += child > 0;
        close(fd);
    }
}

// ---- the other way out: straight to the model, over TLS (direct/src/main.rs)

static int far_says = -1;                                      // what "direct" has to say: the end of a pipe
static char far_state[100] = "starts";
static int64_t far_since = -100000;

static pid_t direct_start(int listener)
{
    int key[2], says[2];
    const int64_t now = now_ms();
    if (now - far_since < 3000) return 0;
    far_since = now;
    if (pipe2(key, O_CLOEXEC)) return 0;
    if (pipe2(says, O_CLOEXEC | O_NONBLOCK)) return close(key[0]), close(key[1]), 0;
    const pid_t p = fork();
    if (p) {
        close(key[0]), close(key[1]), close(says[1]);
        if (far_says >= 0) close(far_says);
        far_says = says[0];
        return p > 0 ? p : 0;
    }
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    // The key of the model: this process reads it, gives it on and is gone. The keeper itself never has it
    if (!unshare(CLONE_NEWNS) && !mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL)) {
        for (int i = 0; i < 100 && mount("/dev/mmcblk0p1", "/card", "vfat", MS_RDONLY | MS_NOEXEC | MS_NOSUID | MS_NODEV, "umask=077"); i++) pause_ms(100);
        char text[4000];
        const int fd = open("/card/model.key", O_RDONLY | O_CLOEXEC);
        const long n = fd < 0 ? 0 : read(fd, text, sizeof text);
        if (n > 0 && write(key[1], text, (size_t)n) != n) _exit(1);                // a pipe holds more than that
        explicit_bzero(text, sizeof text);
        if (fd >= 0) close(fd);
        umount("/card");
    }
    const int log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC), nothing = open("/dev/null", O_RDWR | O_CLOEXEC);
    const int four[] = { listener, key[0], log, says[1] };
    int safe[4];
    for (int i = 0; i < 4; i++) safe[i] = fcntl(four[i], F_DUPFD_CLOEXEC, 20);     // out of the way first: one of them may lie where another one has to go
    for (int i = 0; i < 3; i++) dup2(nothing, i);
    for (int i = 0; i < 4; i++) dup2(safe[i], 3 + i);
    fcntl(6, F_SETFL, 0);
    close_range(7, ~0u, 0);
    if (setgroups(0, NULL) || setgid(KEY_USER) || setuid(KEY_USER) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    char *const what[] = { "direct", far_host, far_port, base, !strncmp(model, "oai/", 4) ? model + 4 : model, clock_name, NULL };
    char *const around[] = { "PATH=/bin", NULL };
    execve("/usr/bin/direct", what, around);
    _exit(127);
}

static void wire(const char *line)                             // "MS KIND TEXT" for the page Debug: the newest twelve, for talk and nobody else
{
    enum { LINES = 12, LONG = 200 };
    static char last[LINES][LONG], all[LINES * LONG];
    static int n;
    char *const to = last[n++ % LINES];
    size_t used = 0;
    snprintf(to, LONG, "%s", line);
    for (char *c = to; *c; c++) if (*c < ' ' || *c > '~') *c = '?';
    for (int i = n > LINES ? n - LINES : 0; i < n; i++) used += (size_t)snprintf(all + used, sizeof all - used, "%.*s\n", LONG - 2, last[i % LINES]);
    put("/run/state/wire", all, 0400, PI_USER);
}

static void direct_look(bool *clock_set)                       // "S words for the monitor", "T the time", "D" for the page Debug. It talks to the internet: believed is only what can be meant so
{
    char text[4096];
    const long n = far_says < 0 ? 0 : read(far_says, text, sizeof text - 1);
    if (n <= 0) return;
    text[n] = 0;
    for (char *l = strtok(text, "\n"); l; l = strtok(NULL, "\n")) {
        if (!strncmp(l, "S ", 2)) {
            snprintf(far_state, sizeof far_state, "%s", l + 2);
            for (char *c = far_state; *c; c++) if (*c < ' ' || *c > '~') *c = '?';
        } else if (!strncmp(l, "D ", 2)) {
            wire(l + 2);
        } else if (!strncmp(l, "T ", 2) && !*clock_set) {
            const struct timeval at = { strtoll(l + 2, NULL, 10), 0 };
            if (at.tv_sec <= BUILT || at.tv_sec > BUILT + 20ll * 366 * 86400 || settimeofday(&at, NULL)) { say("TIME: %s gave none that can be right", clock_name); continue; }
            struct tm t;
            gmtime_r(&at.tv_sec, &t);
            *clock_set = true, say("TIME: %04d-%02d-%02d %02d:%02d UTC, from %s", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, clock_name);
        }
    }
}

// ---- the network

static pid_t start(char *const command[])                      // in the background, without a word
{
    char *const around[] = { "PATH=/bin", NULL };
    const pid_t p = fork();
    if (p) return p;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    setsid();
    const int fd = open("/dev/null", O_RDWR);
    dup2(fd, 0), dup2(fd, 1), dup2(fd, 2);
    execve(command[0], command, around);
    _exit(127);
}
static void stop(pid_t *p) { if (*p > 0) kill(-*p, SIGKILL), kill(*p, SIGKILL); *p = 0; }

static bool line_of(const char *file, char *to, size_t size)
{
    const int fd = open(file, O_RDONLY | O_CLOEXEC);
    const long n = fd < 0 ? -1 : read(fd, to, size - 1);
    if (fd >= 0) close(fd);
    to[n > 0 ? n : 0] = 0;
    to[strcspn(to, "\r\n")] = 0;
    return n > 0;
}

// Switches a card on; or takes its address, and with it its routes. The driver works on that while the caller waits, so each time a process of its own does it, and says so before and after
static struct job { char name[IFNAMSIZ]; pid_t p; int64_t since, up; bool said; } jobs[6];
static void card_flags(const char *name, bool down)
{
    struct job *j = NULL;
    for (int i = 0; i < 6; i++) if (!strcmp(jobs[i].name, name)) j = &jobs[i];
    const int64_t now = now_ms();
    if (j && j->p) { if (now - j->since > 10000 && !j->said) j->said = true, say("NETWORK: %s: the driver does not come back", name); return; }
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct ifreq r = { 0 };
    strcpy(r.ifr_name, name);
    const bool is_up = !ioctl(fd, SIOCGIFFLAGS, &r) && r.ifr_flags & IFF_UP;                       // this one asks no driver
    if ((!down && is_up) || (!down && j && j->up && now - j->up < 3000)) { close(fd); return; }
    for (int i = 0; i < 6 && !j; i++) if (!jobs[i].p) j = &jobs[i];
    if (j) strcpy(j->name, name), j->since = now, j->up = down ? 0 : now, j->said = false;
    if (!j || (j->p = fork())) { if (j && j->p < 0) j->p = 0; close(fd); return; }
    say("NETWORK: %s: %s", name, down ? "gives back its address" : "gets switched on");
    int bad;
    if (down) memset(&r.ifr_addr, 0, sizeof r.ifr_addr), r.ifr_addr.sa_family = AF_INET, bad = ioctl(fd, SIOCSIFADDR, &r);
    else r.ifr_flags |= IFF_UP, bad = ioctl(fd, SIOCSIFFLAGS, &r);
    say("NETWORK: %s: %s after %d ms", name, bad ? strerror(errno) : "done", (int)(now_ms() - now));
    _exit(0);
}

struct cards { char cable[IFNAMSIZ], air[2][IFNAMSIZ]; bool plugged, joined[2]; };
static struct cards cards(void)                                // a cable goes first, then a Wi-Fi stick, then the Wi-Fi of the board
{
    DIR *d = opendir("/sys/class/net");
    struct cards c = { 0 };
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[320], at[200], text[12];
        const char *const name = e->d_name;
        snprintf(path, sizeof path, "/sys/class/net/%s/device", name);
        const long n = *name == '.' || strlen(name) >= IFNAMSIZ ? -1 : readlink(path, at, sizeof at - 1);
        if (n < 0) continue;
        at[n] = 0;
        snprintf(path, sizeof path, "/sys/class/net/%s/phy80211", name);
        const bool is_air = !access(path, F_OK);
        if (!is_air) card_flags(name, false);
        snprintf(path, sizeof path, "/sys/class/net/%s/%s", name, is_air ? "operstate" : "carrier");
        const bool good = line_of(path, text, sizeof text) && (is_air ? !strcmp(text, "up") : *text == '1');
        if (is_air) { const int own = strstr(at, "mmc") != NULL; strcpy(c.air[own], name), c.joined[own] = good; }
        else if (!*c.cable || (good && !c.plugged)) strcpy(c.cable, name), c.plugged = good;
    }
    if (d) closedir(d);
    return c;
}

static pid_t air_start(const char *name)
{
    char *const command[] = { "/usr/bin/wpa_supplicant", "-i", (char *)name, "-c", "/run/wifi.conf", "-D", "nl80211", NULL };
    char text[700];
    int n = snprintf(text, sizeof text, "country=%s\nap_scan=1\nnetwork={\n scan_ssid=1\n ssid=", wifi_country);
    for (const char *c = wifi; *c; c++) n += snprintf(text + n, sizeof text - (size_t)n, "%02x", (uint8_t)*c);
    if (!*wifi_password) n += snprintf(text + n, sizeof text - (size_t)n, "\n key_mgmt=NONE\n}\n");
    else n += snprintf(text + n, sizeof text - (size_t)n, strlen(wifi_password) == 64 ? "\n psk=%s\n key_mgmt=WPA-PSK WPA-PSK-SHA256\n ieee80211w=1\n}\n" : "\n psk=\"%s\"\n key_mgmt=WPA-PSK WPA-PSK-SHA256\n ieee80211w=1\n}\n", wifi_password);
    put("/run/wifi.conf", text, 0600, 0);
    explicit_bzero(text, sizeof text);
    return start(command);
}

// Is the door there? What it answers to a question without a body says the time, too: this board has no clock of its own
static char enough[6];                                         // "14:05": the door takes no more questions before that
static bool knock(bool *clock_set)
{
    char text[1200];
    const int fd = dial(&door, 2500);
    if (fd < 0) return false;
    const int n = snprintf(text, sizeof text, "GET %s/ HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", base, door.host, door.port);
    struct pollfd p = { fd, POLLIN, 0 };
    long got = 0;
    if (give(fd, text, (size_t)n) && poll(&p, 1, 2500) == 1) got = recv(fd, text, sizeof text - 1, 0);
    close(fd);
    if (got <= 0) return false;
    text[got] = 0;
    const char *const until = strcasestr(text, "\r\nX-Enough-Until: ");
    int hour, minute;
    *enough = 0;
    if (until && sscanf(until + 18, "%2d:%2d", &hour, &minute) == 2 && hour >= 0 && hour < 24 && minute >= 0 && minute < 60) snprintf(enough, sizeof enough, "%02d:%02d", hour, minute);
    struct tm t = { 0 };
    const char *const date = strcasestr(text, "\r\nDate: ");
    if (!*clock_set && date && strptime(date + 8, "%a, %d %b %Y %H:%M:%S GMT", &t)) {
        const struct timeval now = { timegm(&t), 0 };
        if (now.tv_sec > BUILT && !settimeofday(&now, NULL)) *clock_set = true, say("TIME: %04d-%02d-%02d %02d:%02d UTC, from the door", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
    }
    return true;
}

// ---- the button and the watchdog, as in ../../bare-metal/browser-pi/src/linux/main.c

static bool leaving;                                           // from now on the watchdog gets nothing, so that a restart that hangs is one all the same
static bool keep_mark;                                         // the loader shall count this as a failed start
static void restart(const char *why)
{
    if (!access(BROKEN, F_OK) || (trial_held() && (!trial_seconds() || now_ms() < (trial_seconds() + 600) * 1000ll))) return say("RESTART: not now, the card is being written (%s)", why);
    say("RESTART: %s", why);
    __atomic_store_n(&leaving, true, __ATOMIC_RELAXED);
    put("/run/state/line", "RESTART", 0444, 0);
    if (!keep_mark && !access("/proc/device-tree/reserved-memory/net-boot@61000", F_OK)) {    // the loader's note, whom it has started. It shall not take this for a failure
        const int fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        volatile uint32_t *const at = fd < 0 ? MAP_FAILED : mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0x61000);
        if (at != MAP_FAILED) for (int i = 0; i < 16; i++) at[i] = 0;
        else say("RESTART: the loader's note stays: %s", strerror(errno));
    }
    pause_ms(700);
    reboot(RB_AUTOBOOT);
}

static void *button(void *with)                                // of the ReSpeaker HAT, GPIO 17 to ground, held for three seconds
{
    struct gpio_v2_line_request r = { .offsets = { 17 }, .num_lines = 1, .consumer = "button" };
    struct gpio_v2_line_values v = { .mask = 1 };
    const int chip = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC);
    r.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    if (chip < 0 || ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &r) < 0) return say("no button: %s", strerror(errno)), with;
    bool was_up = false;
    for (int held = 0;; pause_ms(20)) {
        v.bits = 0;
        const bool read_ = !ioctl(r.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v), down = read_ && !(v.bits & 1);
        was_up |= read_ && !down;                              // before that it does not count: one that is stuck would restart the Pi for ever
        const int before = held;
        held = down && was_up ? held + 20 : 0;
        // For direct/src/bin/talk.rs. b: it is down, so no more of this answer, at once. u: it is up again, and it was short. n: held for a second, the next page
        const char what = held == 40 ? 'b' : held == 1000 ? 'n' : !held && before >= 40 && before < 1000 ? 'u' : 0;
        if (what) {
            const int fd = open("/run/talk/button", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd >= 0) { if (write(fd, &what, 1)) {} close(fd); }
        }
        if (held >= 3000) held = 0, restart("the button");
    }
}

static void trial_ends(void)                                   // back to the server: a loader that keeps systems would take this one from its card again and again
{
    const char *const bad = !*note.what || note.kept ? forget() : NULL;
    if (bad) keep_mark = true, say("TRIAL: %s. After three such starts the loader asks the server", bad);
    restart("the trial is over, and nobody said stay");
}

static int64_t alive;
static const char *volatile at = "the beginning";                // where the main loop is, for the one who finds it standing still
static void *feed(void *with)                                  // the watchdog starts the board again after 15 s without food; it gets it as long as the main loop comes by
{
    const int dog = open("/dev/watchdog", O_WRONLY | O_CLOEXEC), trial = trial_seconds();
    int seconds = 15;
    const struct sched_param first = { .sched_priority = 10 };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &first);  // whatever else has a lot to do here
    if (dog < 0 || ioctl(dog, WDIOC_SETTIMEOUT, &seconds)) say("no watchdog");
    for (bool said = false;; pause_ms(1000)) {
        const bool still = now_ms() - __atomic_load_n(&alive, __ATOMIC_RELAXED) > 10000;
        if (still && !said) say("THE KEEPER STANDS STILL, at: %s", at);
        said = still;
        if (dog >= 0 && !__atomic_load_n(&leaving, __ATOMIC_RELAXED) && !trial_over(now_ms(), trial, 30) && ((trial && access(STAY, F_OK)) || now_ms() - __atomic_load_n(&alive, __ATOMIC_RELAXED) < 60000) && write(dog, "", 1)) {}
    }
    return with;
}

static const char *no_adapter(void)                            // with what the USB port says of itself: 1 power, 5 or 7 at the end somebody is there. For the one who stands before the monitor
{
    static char text[40];
    static int64_t next;
    char is[60];
    unsigned port;
    if (*text && now_ms() < next) return text;                 // the driver writes a line into the log for each look, and the log has an end
    next = now_ms() + 5000;
    if (!line_of("/sys/devices/platform/soc/3f980000.usb/hprt0", is, sizeof is) || sscanf(is, "HPRT0 = %x", &port) != 1) return "NO ADAPTER";
    snprintf(text, sizeof text, "NO ADAPTER, port %05x", port & 0xff3ff);       // without the two lines, which change all the time
    return text;
}

int main(void)
{
    pthread_t t;
    pid_t ways[2] = { 0, 0 }, orders = 0, dhcp = 0, air = 0;
    int listener[2];
    char had[IFNAMSIZ] = "", air_on[IFNAMSIZ] = "", said[300] = "", ip[64], text[300];
    int64_t air_since = 0, asked = -100000, looked = -100000, was_there = now_ms(), power = 0;
    char waits[60];
    bool open_door = false, there_black = false, clock_set = false, own_turn = false;

    signal(SIGPIPE, SIG_IGN);
    const int me = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (me >= 0) { if (write(me, "-900", 4)) {} close(me); }
    const int trial = trial_seconds();
    say("%s %s", our_name(), VERSION);
    if (trial) say("TRIAL: restarts %d s after the start of Linux, unless a signed \"stay\" comes", trial);
    alive = now_ms();
    pthread_create(&t, NULL, feed, NULL), pthread_create(&t, NULL, button, NULL);
    mkdir("/run/state", 0755);
    note_read();
    at = "the settings on the card";
    settings();
    at = "the two ways out";
    refused = mmap(NULL, sizeof *refused, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    static int alone;
    if (refused == MAP_FAILED) refused = &alone;
    say("ORDERS: %s", note.has_key ? "with the right signature" : for_card ? "none, the plan has no key" : "none, there is no key in boot.txt");
    in_network("claw", 4000, &listener[0]), in_network("pi", 2222, &listener[1]);
    put("/run/netns/ready", "", 0444, 0);

    for (;; pause_ms(200)) {
        __atomic_store_n(&alive, now_ms(), __ATOMIC_RELAXED);
        for (pid_t p; (p = waitpid(-1, NULL, WNOHANG)) > 0;) {
            for (int i = 0; i < 2; i++) if (p == ways[i]) ways[i] = 0, say("a way out has ended. It opens again");
            for (int i = 0; i < 6; i++) if (p == jobs[i].p) jobs[i].p = 0;
            if (p == orders) orders = 0;
            if (p == card_work) card_work = 0;
            if (p == dhcp) dhcp = 0;
            if (p == air) air = 0;
        }
        for (int i = 0; i < 2; i++) {
            if (!ways[i] && !i && *far_host) ways[i] = direct_start(listener[i]);
            else if (!ways[i] && !(ways[i] = fork())) serve(listener[i], !i);
        }
        if (*far_host) direct_look(&clock_set);
        at = "the orders";
        if (!orders) orders = orders_start();
        orders_look();
        if (trial_over(now_ms(), trial, 0)) at = "the end of the trial", trial_ends();
        at = "which cards are there";
        const int64_t now = now_ms();
        const struct cards c = cards();
        at = "Wi-Fi";
        const bool by_air = !c.plugged && *wifi && (*c.air[0] || *c.air[1]);
        if (air && by_air && !c.joined[0] && !c.joined[1] && now - air_since > 40000) own_turn = !own_turn, stop(&air);     // the other one, if there are two
        const int which = *c.air[own_turn] ? own_turn : !own_turn;
        const char *const name = by_air ? c.air[which] : c.cable;
        if (air && (!by_air || strcmp(air_on, name))) stop(&air);
        if (by_air && !air) { if (now - air_since > 2000) air = air_start(name), air_since = now, strcpy(air_on, name); }
        // The drivers come one after the other (/etc/drivers). One that did not come back waits for an adapter that does not answer: then the power below may help
        char driver[40] = "";
        const bool stuck = line_of("/run/state/hung", driver, sizeof driver);
        if (*c.cable || by_air || (!stuck && access("/run/state/drivers", F_OK) && now < 60000)) was_there = now;
        // An adapter that the loader has used may not be seen by Linux. The power of the USB port off and on again is what a hand would do. QEMU does not play this part:
        // there only a hand helps
        else if (power < 3 && now - was_there > 4000) {
            at = "the power of the USB port";
            static const char bus[] = "/sys/devices/platform/soc/3f980000.usb/buspower";
            const int fd = open(bus, O_WRONLY | O_CLOEXEC);
            if (fd >= 0) { if (write(fd, "0", 1)) {} pause_ms(300); if (write(fd, "1", 1)) {} close(fd); }
            power++, was_there = now, say("NETWORK: no adapter. Power of the USB port off and on: %s", fd < 0 ? "not possible" : "done");
        }
        if (strcmp(name, had)) { stop(&dhcp), unlink("/run/address"); if (*had) card_flags(had, true); strcpy(had, name); }
        const bool linked = *name && (by_air ? c.joined[which] : c.plugged);
        at = "the address";
        const char *state = NULL;
        *ip = 0;
        if (!linked) {
            stop(&dhcp), unlink("/run/address"), open_door = there_black = false, asked = looked = -100000;
            state = by_air ? "JOINS THE WI-FI" : *name ? "NO CABLE" : no_adapter();
            if (stuck) snprintf(waits, sizeof waits, "DRIVER %s DOES NOT COME BACK", driver), state = waits;
        } else {
            char host[40];
            snprintf(host, sizeof host, "hostname:%s", our_name());
            char *const ask[] = { "/bin/busybox", "udhcpc", "-f", "-i", had, "-s", "/etc/dhcp", "-t", "4", "-T", "2", "-A", "3", "-x", host, NULL };
            if (!dhcp) dhcp = start(ask);
            if (!line_of("/run/address", ip, sizeof ip)) state = "NO ADDRESS", open_door = there_black = false, asked = looked = -100000;
        }
        if (!state) {
            at = "the question to the door";
            if (__atomic_exchange_n(refused, 0, __ATOMIC_RELAXED)) asked = -100000;
            if (door.port && now - asked > (open_door ? 30000 : 3000)) open_door = knock(&clock_set), asked = now_ms();
            at = "the look at the other computer";
            if (look.port && now - looked > (there_black ? 30000 : 3000)) { const int fd = dial(&look, 1500); there_black = fd >= 0, looked = now_ms(); if (fd >= 0) close(fd); }
        }
        char over_there[40] = "";                              // nothing to look at is no fault: then the line does not speak of it
        if (look.port) snprintf(over_there, sizeof over_there, " | look: %s", access("/run/look/key", F_OK) ? "no claw.key" : !*host_key ? "no look_host_key" : there_black ? "there" : "no answer");
        char on_trial[40] = "";
        if (trial && access(STAY, F_OK)) snprintf(on_trial, sizeof on_trial, " | on trial, %d s", trial);
        char hour_is_full[50];
        snprintf(hour_is_full, sizeof hour_is_full, "enough for this hour, until %s", enough);
        snprintf(text, sizeof text, "%s | door: %s%s%s%s%s", state ? state : ip, *far_host ? (*model ? far_state : "no model in claw.txt") : !door.port ? "not in claw.txt" : !*token ? "no token in claw.txt" : open_door ? *enough ? hour_is_full : "there" : "no answer",
                 over_there, on_trial, *wrong ? " | claw.txt: " : "", wrong);
        if (for_card) snprintf(text, sizeof text, "%s | card-upgrade%s", state ? state : ip, on_trial);
        if (!access("/run/state/torn", F_OK)) { const size_t n = strlen(text); snprintf(text + n, sizeof text - n, " | NOT ALL OF THE SYSTEM IS HERE"); }
        if (strcmp(text, said)) strcpy(said, text), put("/run/state/line", text, 0444, 0), say("STATE: %s", text);
    }
}
