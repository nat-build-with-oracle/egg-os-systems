// On trial: with claw.try=SECONDS among the words of the plan, this system restarts by itself unless a signed order "stay" has come by then. So a board that nobody can reach any
// more finds back to the server without a hand. Counted from the start of Linux
#pragma once
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>
#define STAY "/run/stay"

static bool word(const char *name, char *to, size_t size)      // " NAME=" on the command line of the kernel, which was signed with the plan
{
    char words[4096];
    const int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);
    const long n = fd < 0 ? 0 : read(fd, words, sizeof words - 1);
    if (fd >= 0) close(fd);
    words[n > 0 ? n : 0] = 0;
    const char *at = strstr(words, name);
    if (!at) return false;
    at += strlen(name);
    const size_t l = strcspn(at, " \n");
    if (l >= size) return false;
    memcpy(to, at, l), to[l] = 0;
    return true;
}
__attribute__((unused)) static const char *our_name(void)      // of the whole system: ../claw-openwrt has these programs too, and says so in /etc/claw-name
{
    static char name[24];
    if (*name) return name;
    const int fd = open("/etc/claw-name", O_RDONLY | O_CLOEXEC);
    const long n = fd < 0 ? 0 : read(fd, name, sizeof name - 1);
    if (fd >= 0) close(fd);
    name[n > 0 ? n : 0] = 0, name[strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-")] = 0;
    return *name ? name : strcpy(name, "claw-linux");
}
static int trial_seconds(void)                                 // 0: not on trial. What cannot be meant so is 300: better one restart too many
{
    char is[12];
    if (!word(" claw.try=", is, sizeof is)) return 0;
    const int s = atoi(is);
    return s < 30 || s > 86400 ? 300 : s;
}

// Whoever writes on the card (upgrade.c) holds this lock, and nobody restarts the Pi. It goes with the process, whatever ends that. After ten minutes nobody waits any more: then
// the card does not answer
#ifndef HOLD
#define HOLD "/run/hold"
#endif
#ifndef BROKEN
#define BROKEN "/run/broken-card"                              // upgrade.c: as it is now, the card does not start. Then nobody ends this system, not after ten minutes either
#endif
static inline bool trial_hold(void) { const int fd = open(HOLD, O_RDONLY | O_CREAT | O_CLOEXEC, 0400); return fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB); }
static inline bool trial_held(void)
{
    const int fd = open(HOLD, O_RDONLY | O_CLOEXEC);
    const bool held = fd >= 0 && flock(fd, LOCK_SH | LOCK_NB);
    if (fd >= 0) close(fd);
    return held;
}
static inline bool trial_over(int64_t now, int seconds, int more)
{
    return seconds && now > (seconds + more) * 1000ll && access(STAY, F_OK) && access(BROKEN, F_OK) && (now > (seconds + more + 600) * 1000ll || !trial_held());
}
