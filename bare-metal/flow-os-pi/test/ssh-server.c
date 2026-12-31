// src/core/ssh.c on this computer, for the clients of others (ssh.py): one connection, from the standard input to the standard output, as
// ssh -o ProxyCommand wants it. In place of the shell of the Pi there are some commands that are good for tests.
//   ssh-server FLOW_TXT SEED [PIECE]        the keys that may come in, and 64 hexadecimal digits for the key of the server. PIECE: it reads at
//                                           most so many bytes at once
#include "../src/core/ssh.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

static struct ssh s;
static char came[1 << 16];
static size_t came_n, came_at, piece = sizeof came;
static bool closed;

static void numbers(void *to, size_t n) { if (getrandom(to, n, 0) != (ssize_t)n) abort(); }

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void turn(int ms)                                       // moves what can be moved, and waits up to so long for more
{
    static double silent, since;
    static unsigned packets;
    const uint8_t *from;
    if (s.packets != packets || !since) packets = s.packets, since = silent = seconds();
    if (seconds() - silent > 5) ssh_ask(&s), silent = seconds();
    if (seconds() - since > 20) ssh_hang_up(&s, "silence");
    size_t give = ssh_give(&s, &from);
    struct pollfd p[] = { { came_at == came_n && !closed ? 0 : -1, POLLIN, 0 }, { give ? 1 : -1, POLLOUT, 0 } };
    if (poll(p, 2, ms) < 0) abort();
    if (p[1].revents) {
        ssize_t n = write(1, from, give);
        if (n > 0) ssh_given(&s, (size_t)n);
        else if (errno != EAGAIN) exit(3);
    }
    if (p[0].revents) {
        ssize_t n = read(0, came, piece);
        came_at = 0, came_n = n > 0 ? (size_t)n : 0;
        if (n <= 0) closed = true;
    }
    while (came_at < came_n) {
        size_t n = ssh_take(&s, came + came_at, came_n - came_at);
        came_at += n;
        if (!n && !ssh_work(&s)) break;
    }
    while (ssh_work(&s)) { }
    if (closed) ssh_gone(&s);
}

static void print(const char *text, size_t n)
{
    while (n && s.state != SSH_OVER) {
        size_t done = ssh_print(&s, text, n);
        text += done, n -= done;
        turn(done ? 0 : 100);
    }
}

static void print_line(const char *a, const char *b)
{
    char line[600];
    print(line, (size_t)snprintf(line, sizeof line, "%s%s%s", a, b, s.terminal ? "\r\n" : "\n"));
}

static int run(char *line)                                     // returns the exit status
{
    char some[5000];
    if (!*line) return 0;
    if (!strncmp(line, "echo ", 5)) return print_line(line + 5, ""), 0;
    if (!strncmp(line, "status ", 7)) return atoi(line + 7);
    if (!strncmp(line, "count ", 6)) {                         // so many lines
        for (long i = 0, n = atol(line + 6); i < n && s.state != SSH_OVER; i++) {
            snprintf(some, sizeof some, "%ld: the quick brown fox jumps over the lazy dog", i);
            print_line(some, "");
        }
        return 0;
    }
    if (!strncmp(line, "wait ", 5)) {
        for (double end = seconds() + atof(line + 5); seconds() < end && s.state != SSH_OVER;) turn(50);
        return 0;
    }
    if (!strcmp(line, "mirror") || !strncmp(line, "swallow ", 8)) {                             // what comes in goes out again
        for (int n; (n = ssh_typed(&s, some, sizeof some)) >= 0;) {
            if (n) print(some, (size_t)n);
            else turn(100);
        }
        return 0;
    }
    if (!strcmp(line, "who")) return print_line(s.keys[s.key].name, s.terminal ? ", at a terminal" : ""), 0;
    print_line(line, "?");
    return 127;
}

int main(int argc, char **argv)
{
    static struct settings settings;
    static char file[20000];
    struct ssh_host host;
    uint8_t seed[32];
    if (argc < 3) return 2;
    if (argc > 3) piece = (size_t)atoi(argv[3]);
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    settings_read(&settings, file, fread(file, 1, sizeof file, f));
    fclose(f);
    if (*settings.error) fprintf(stderr, "%s\n", settings.error);
    for (int i = 0; i < 32; i++) sscanf(argv[2] + 2 * i, "%2hhx", &seed[i]);
    ssh_host_make(&host, seed);
    fcntl(0, F_SETFL, O_NONBLOCK);
    fcntl(1, F_SETFL, O_NONBLOCK);

    ssh_start(&s, &host, settings.ssh_key, settings.ssh_keys, numbers);
    s.takes = "swallow ";                                      // what comes along with this command reaches it
    const double begin = seconds();
    while (s.state != SSH_OVER && !s.wants) {
        turn(100);
        if (s.state == SSH_OUTSIDE && seconds() - begin > 30) ssh_hang_up(&s, "no login in 30 seconds");
    }
    int status = 0;
    if (s.wants == SSH_COMMAND) {
        status = run(s.command);
    } else if (s.wants == SSH_SHELL) {
        struct editor keys = { 0 };
        char c;
        if (s.terminal) print("test> ", 6);
        for (int n; (n = ssh_typed(&s, &c, 1)) >= 0;) {
            if (!n) turn(100);
            if (!n || (s.terminal && c == 4)) { if (n) break; else continue; }
            if (editor_key(&keys, c) != EDIT_DONE) continue;
            if (!strcmp(keys.line, "exit")) break;
            if (s.terminal) print_line(keys.line, "");
            status = run(keys.line);
            if (s.terminal) print("test> ", 6);
        }
        if (keys.n) status = run(keys.line);                   // the last line had no end
    }
    ssh_finish(&s, status);
    for (const double end = seconds() + 10; s.state != SSH_OVER && seconds() < end;) turn(100);
    // The client has a last word as well. If nobody is there to hear it, OpenSSH loses the exit status
    for (const double end = seconds() + 2; !closed && seconds() < end;) turn(100);
    if (s.why) fprintf(stderr, "ssh-server: %s\n", s.why);
    ssh_wipe(&s);
    return 0;
}
