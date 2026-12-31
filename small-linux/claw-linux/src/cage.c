// cage [ARGUMENT ...]: thClaws, where it can do little harm. Its own limits for tools did not hold once (0.9.4), so nothing here relies on them.
// Belongs to root with the setuid bit, and only the group "pi" may call it. It takes its arguments for thClaws and nothing else from whoever calls it.
//   user       "claw", without any right, and without a way to get one (no capabilities, no new privileges, no user namespaces: /etc/rc)
//   network    one of its own: nothing but 127.0.0.1:4000 in it, where src/keeper.c listens and goes on to the door with the token. The token never gets here
//   files      all of the system is read-only. It writes into /claw, 64 MB in the memory. The settings, the key for black and /sys are not there
//   processes  it sees only its own; 96 of them and 200 MB at most (/etc/rc), and they end with it
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { PI_USER = 1000, CLAW_USER = 101 };

static void need(int good, const char *what)
{
    if (good) return;
    fprintf(stderr, "cage: %s: %s\n", what, strerror(errno));
    _exit(120);
}

static void limit(int which, rlim_t most) { need(!setrlimit(which, &(struct rlimit){ most, most }), "setrlimit"); }

static int ended(pid_t child)                                  // waits for it, and for whatever it leaves behind
{
    for (int how;;) {
        const pid_t p = waitpid(-1, &how, 0);
        if (p < 0 && errno == EINTR) continue;
        if (p < 0) return 121;
        if (p == child) return WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
    }
}

int main(int argc, char **argv)
{
    char model[80] = "none", term[40], line[16];
    need(getuid() == PI_USER || getuid() == 0, "not for this user");
    const char *const t = getenv("TERM");
    snprintf(term, sizeof term, "TERM=%s", t && strlen(t) < 30 && strspn(t, "abcdefghijklmnopqrstuvwxyz0123456789-") == strlen(t) ? t : "xterm-256color");
    clearenv();
    for (int fd = 3; fd < 1024; fd++) close(fd);
    for (int i = 1; i < 32; i++) signal(i, SIG_DFL);
    umask(077);

    const int m = open("/run/state/model", O_RDONLY | O_CLOEXEC);               // the keeper has written it, and looked at every letter
    const long n = m < 0 ? 0 : read(m, model, sizeof model - 1);
    if (n > 0) model[n] = 0, model[strcspn(model, "\n")] = 0;
    if (m >= 0) close(m);

    const int group = open("/sys/fs/cgroup/claw/cgroup.procs", O_WRONLY | O_CLOEXEC);
    snprintf(line, sizeof line, "%d", (int)getpid());
    need(group >= 0 && write(group, line, strlen(line)) > 0, "no limit for the memory");
    close(group);
    const int score = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);   // is the memory short all the same? Then this one goes, not the ears
    need(score >= 0 && write(score, "800", 3) == 3, "oom_score_adj");
    close(score);
    const int net = open("/run/netns/claw", O_RDONLY | O_CLOEXEC);
    need(net >= 0 && !setns(net, CLONE_NEWNET), "no network of its own");
    close(net);
    need(!unshare(CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWIPC | CLONE_NEWUTS), "unshare");
    need(!mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL), "private");
    need(!mount("/claw/tmp", "/tmp", NULL, MS_BIND, NULL) && !mount("/claw/tmp", "/dev/shm", NULL, MS_BIND, NULL), "tmp");
    static const char *const hidden[] = { "/run", "/sys", "/card", "/home" };
    for (int i = 0; i < 4; i++) need(!mount("nothing", hidden[i], "tmpfs", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=4k,mode=755"), hidden[i]);
    need(!mount(NULL, "/", NULL, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID, NULL), "read-only");

    const pid_t first = fork();
    need(first >= 0, "fork");
    if (first) {                                               // outside. Ctrl-C is for thClaws, which gets it, too
        signal(SIGINT, SIG_IGN), signal(SIGQUIT, SIG_IGN), signal(SIGTSTP, SIG_IGN);
        return ended(first);
    }
    prctl(PR_SET_PDEATHSIG, SIGKILL);                          // process 1 in there: when it goes, all the others go
    need(!mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, "hidepid=2"), "proc");
    static const char *const shut[] = { "/proc/sys", "/proc/sysrq-trigger" };
    for (int i = 0; i < 2; i++) need(!mount(shut[i], shut[i], NULL, MS_BIND, NULL) && !mount(NULL, shut[i], NULL, MS_REMOUNT | MS_BIND | MS_RDONLY, NULL), shut[i]);
    const pid_t child = fork();
    need(child >= 0, "fork");
    if (child) {
        signal(SIGINT, SIG_IGN), signal(SIGQUIT, SIG_IGN), signal(SIGTSTP, SIG_IGN);
        _exit(ended(child));
    }
    limit(RLIMIT_CORE, 0), limit(RLIMIT_NOFILE, 512), limit(RLIMIT_FSIZE, 32 << 20), limit(RLIMIT_MEMLOCK, 0);
    for (int cap = 0; cap < 64; cap++) if (prctl(PR_CAPBSET_DROP, cap, 0, 0, 0) && errno == EINVAL) break;
    need(!setgroups(0, NULL) && !setresgid(CLAW_USER, CLAW_USER, CLAW_USER) && !setresuid(CLAW_USER, CLAW_USER, CLAW_USER), "setuid");
    need(!prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) && setuid(0) && !chdir("/claw/work"), "no way back");
    char **const with = calloc((size_t)argc + 4, sizeof *with);
    need(with != NULL, "memory");
    int k = 0;
    with[k++] = "thclaws", with[k++] = "--model", with[k++] = model;
    for (int i = 1; i < argc; i++) with[k++] = argv[i];
    // The key is a word that says nothing: the keeper puts the token in its place, outside of here
    char *const around[] = { "HOME=/claw", "USER=claw", "PATH=/usr/bin:/bin", "SHELL=/bin/sh", term, "COLORTERM=truecolor", "LANG=C.UTF-8", "TMPDIR=/tmp",
        "OPENAI_COMPAT_BASE_URL=http://127.0.0.1:4000/v1", "OPENAI_COMPAT_API_KEY=the-keeper-has-it", "THCLAWS_DISABLE_KEYCHAIN=1", "THCLAWS_UPDATE_CHECK=0", NULL };
    execve("/usr/bin/thclaws-cli", with, around);
    need(0, "thclaws-cli");
}
