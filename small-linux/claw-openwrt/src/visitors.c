// Who may knock at port 22 (#194). It takes a connection, looks where it comes from, and passes it on to dropbear, which asks for the key and listens inside the Pi only:
// OpenWrt's dropbear cannot take over a connection (-i), and cannot be told who may come.
// Only from the network that this Pi is in itself, and only if that is a private one: a router that passes port 22 on from the internet leads nowhere.
// At most MOST at once. When the memory is short, what a visitor has started goes before the ears do
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#define MOST 5                                                 // dropbear itself takes no more than five that have not shown a key yet
#define INSIDE 2200

static void say(const char *what, const char *more)
{
    char line[200];
    const int n = snprintf(line, sizeof line, "<5>claw: SSH: %s%s\n", what, more), fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) { if (write(fd, line, (size_t)n) < 0) {} close(fd); }
}

static bool private_one(uint32_t a) { return a >> 24 == 10 || a >> 20 == (172 << 4 | 1) || a >> 16 == (192 << 8 | 168); }

static bool neighbour(int s)                                   // the other end is in the network of the address that it has called
{
    struct sockaddr_in here, there;
    socklen_t a = sizeof here, b = sizeof there;
    if (getsockname(s, (struct sockaddr *)&here, &a) || getpeername(s, (struct sockaddr *)&there, &b) || there.sin_family != AF_INET) return false;
    struct ifaddrs *all;
    if (getifaddrs(&all)) return false;
    bool good = false;
    for (const struct ifaddrs *i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != AF_INET || i->ifa_flags & IFF_LOOPBACK) continue;
        const uint32_t mine = ntohl(((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr), mask = ntohl(((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr), it = ntohl(there.sin_addr.s_addr);
        if (mine == ntohl(here.sin_addr.s_addr) && it != mine && mask >= 0xffff0000 && (mine & mask) == (it & mask) && private_one(it)) good = true;
    }
    freeifaddrs(all);
    return good;
}

static int inner(void) { return socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0); }

static pid_t dropbear(void)
{
    const pid_t p = fork();
    if (p) return p;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    const int score = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC), log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (score < 0 || write(score, "500", 3) != 3 || log < 0) _exit(1);
    dup2(log, 2);
    // -s: no password, for nobody. -j -k: nothing is passed on, in neither direction. -T: three keys, then it closes. -K, -I: who is gone, or silent for half an hour, makes room
    execl("/usr/sbin/dropbear", "dropbear", "-F", "-E", "-s", "-j", "-k", "-T", "3", "-K", "60", "-I", "1800", "-r", "/tmp/ssh/host", "-P", "/tmp/ssh/pid", "-p", "127.0.0.1:2200", NULL);
    _exit(1);
}

static void pass_on(int out)                                   // until both have said all
{
    const int in = inner();
    const struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(INSIDE), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (in < 0 || connect(in, (const struct sockaddr *)&to, sizeof to)) return;
    static char some[16384];
    struct pollfd p[2] = { { .fd = out, .events = POLLIN }, { .fd = in, .events = POLLIN } };
    while (p[0].fd >= 0 || p[1].fd >= 0) {
        if (poll(p, 2, -1) < 0) return;
        for (int i = 0; i < 2; i++) {
            if (p[i].fd < 0 || !p[i].revents) continue;
            const int other = i ? out : in;
            const ssize_t n = read(p[i].fd, some, sizeof some);
            if (n < 0) return;
            if (!n) { shutdown(other, SHUT_WR); p[i].fd = -1; if (i) return; continue; }
            for (ssize_t k = 0, w; k < n; k += w) if ((w = write(other, some + k, (size_t)(n - k))) <= 0) return;
        }
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    const int s = inner(), on = 1;
    const struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(22) };
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (s < 0 || bind(s, (const struct sockaddr *)&me, sizeof me) || listen(s, 4)) return say("port 22: ", strerror(errno)), 1;
    const pid_t asks = dropbear();
    for (int inside = 0;;) {
        struct pollfd p = { .fd = s, .events = POLLIN };
        const int some = poll(&p, 1, 2000);
        for (pid_t gone; (gone = waitpid(-1, NULL, WNOHANG)) > 0; inside--) if (gone == asks) return say("dropbear has ended: both start again", ""), 1;
        if (some <= 0) continue;
        const int c = accept4(s, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) { sleep(1); continue; }
        if (!neighbour(c)) { say("not from this network: closed", ""); close(c); continue; }
        if (inside >= MOST) { say("too many at once: closed", ""); close(c); continue; }
        const pid_t child = fork();
        if (!child) { close(s); pass_on(c); _exit(0); }
        if (child > 0) inside++;
        close(c);
    }
}
