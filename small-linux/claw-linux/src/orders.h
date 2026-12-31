// Orders over the network for a system that net-boot-pi has started: restart, and factory reset. The Linux side of ../../../bare-metal/net-boot-pi/src/door.h, which has the words,
// the numbers and the mark on the card; tools/remote.py over there gives the orders. As door-task.h does it for the systems without Linux.
//
// Whoever is in this network can send something here. So a process without rights reads it, and checks the signature. It can ask the keeper for two things only: forget, and restart
#pragma once
#include "door.h"
#include "door.c"
#include <linux/fs.h>
#include <monocypher-ed25519.h>
#include <netinet/in.h>
#include <sys/random.h>
#include <sys/socket.h>

static struct note note;
static int orders_pipe = -1;                                   // the keeper's end

// What the loader has left in the memory. It gets read once, and wiped: memory can outlive a restart, and then it may be wrong. A new keeper finds it in /run
static void note_read(void)
{
    static const char file[] = "/run/note";
    _Static_assert(sizeof note % 4 == 0 && (NOTE_AT & 0xfff) + sizeof note <= 0x1000, "one page, in words");
    int fd = open(file, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        if (read(fd, &note, sizeof note) != sizeof note || !note_good(&note)) memset(&note, 0, sizeof note);
        close(fd);
        return;
    }
    if (!access("/proc/device-tree/reserved-memory/net-boot@61000", F_OK) && (fd = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC)) >= 0) {
        void *const page = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, NOTE_AT & ~0xfff);
        if (page != MAP_FAILED) {
            volatile uint32_t *const at = (volatile uint32_t *)page + (NOTE_AT & 0xfff) / 4;                  // word by word: this memory takes nothing else
            for (size_t i = 0; i < sizeof note / 4; i++) ((uint32_t *)&note)[i] = at[i], at[i] = 0;
            munmap(page, 4096);
        }
        close(fd);
    }
    if (!note_good(&note)) memset(&note, 0, sizeof note);      // a loader from before 29 December 2026 leaves none
    fd = open(file, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) { if (write(fd, &note, sizeof note) != sizeof note) unlink(file); close(fd); }
}

// ---- the card, past the memory of Linux: what is read back comes from the card

static bool raw(void *with, uint32_t sector, void *data, uint32_t n, bool in)
{
    static _Alignas(4096) char block[4096];
    const int fd = *(int *)with;
    for (uint32_t i = 0; i < n; i++) {
        char *const at = (char *)data + (size_t)i * SECTOR;
        if (!in) memcpy(block, at, SECTOR);
        if ((in ? pread(fd, block, SECTOR, (off_t)(sector + i) * SECTOR) : pwrite(fd, block, SECTOR, (off_t)(sector + i) * SECTOR)) != SECTOR) return false;
        if (in) memcpy(at, block, SECTOR);
    }
    return true;
}
static bool raw_read(void *with, uint32_t sector, void *to, uint32_t n) { return raw(with, sector, to, n, true); }
static bool raw_write(void *with, uint32_t sector, const void *from, uint32_t n) { return raw(with, sector, (void *)from, n, false); }

static const char *forget(void)                                // NULL: it stands on the card. As door_forget() in ../../../bare-metal/claw-pi/src/door-flow.cpp
{
    const bool good = *note.what;
    if (good && !note.first) return NULL;                      // nothing is ever kept there: a restart asks the server anyway
    int fd = open("/dev/mmcblk0", O_RDWR | O_DIRECT | O_SYNC | O_CLOEXEC);
    uint64_t size = 0;
    struct keep_card c = { &fd, raw_read, raw_write, 0 };
    struct keep_mark m;
    const char *wrong = NULL;
    if (fd < 0 || ioctl(fd, BLKGETSIZE64, &size) || ((!keep_find(&c, size / SECTOR) || c.first != note.first) && good)) wrong = "the card in the socket is not the one of the start";
    // Without a note: a loader from before, which keeps nothing. But if there is a place for a system on the card, one may be kept, and nobody here knows its number
    else if (!good) wrong = c.first ? "the note of the loader is gone. Hold the button of the HAT while it starts" : NULL;
    else if (!note.kept && !keep_mark_read(&c, &m)) {}
    else if (!keep_forget(&c, note.number)) wrong = "the card does not take it, nothing is forgotten";
    if (fd >= 0) close(fd);
    return wrong;
}

// ---- the process without rights

// The orders that only this system knows. They look like the others: another word behind "do". "stay" ends a trial (trial.h)
enum { STAY_HERE = FACTORY_RESET + 1 };
static const char *own_order(struct order *o, const char *in, size_t n)
{
    static const char begin[] = "net-boot-pi order 1\ndo ", stay[] = "stay\n", known[] = "reboot\n";
    char same[ORDER_LONGEST + 8];
    const size_t b = sizeof begin - 1, s = sizeof stay - 1, k = sizeof known - 1;
    if (n > ORDER_LONGEST || n < b + s || memcmp(in, begin, b) || memcmp(in + b, stay, s)) return order_read(o, in, n);
    memcpy(same, in, b), memcpy(same + b, known, k), memcpy(same + b + k, in + b + s, n - b - s);    // so there is one reader for all of them
    const char *const bad = order_read(o, same, n - s + k);
    o->is_signed += s - k;                                     // the signature is for what came
    o->what = (enum what)STAY_HERE;
    return bad;
}

// Orders for the card, if this system was started for that (upgrade.c). A text of its own, because it says more than one word:
//   net-boot-pi upgrade 1 / do look | do look PORT SHA256 | do go LIST / to ADDRESS / number HEX / signature HEX
#define REPORT "/run/state/report"
static bool for_card;
static const char *card_order(struct order *o, const char *in, size_t n, char own[100])           // own: what stands behind "do". Empty: it is no such order
{
    static const char foreign[] = "this is no order for a card";
    const char *at = in, *const end = in + n;
    char sum[65], more;
    unsigned port;
    *own = 0;
    if (!for_card || n > ORDER_LONGEST || !skip(&at, end, "net-boot-pi upgrade 1\ndo ")) return NULL;
    memset(o, 0, sizeof *o);
    const char *const line = memchr(at, '\n', (size_t)(end - at));
    if (!line || line - at >= 100) return foreign;
    memcpy(own, at, (size_t)(line - at)), own[line - at] = 0;
    const bool look = !strcmp(own, "look") || (sscanf(own, "look %5u %64[0-9a-f]%c", &port, sum, &more) == 2 && port && port < 65536 && strlen(sum) == 64);
    const bool go = sscanf(own, "go %64[0-9a-f]%c", sum, &more) == 1 && strlen(sum) == 64;
    if (strlen(own) != (size_t)(line - at) || !(look || go)) return foreign;
    at = line + 1;
    if (!skip(&at, end, "to ") || !address_line(&at, end, o->to) || !skip(&at, end, "number ") || !hex_line(&at, end, o->number, sizeof o->number)) return foreign;
    o->is_signed = (size_t)(at - in);
    if (at == end) return "it is not signed";
    return skip(&at, end, "signature ") && hex_line(&at, end, o->signature, sizeof o->signature) && at == end ? NULL : foreign;
}

static uint32_t orders_ms(void) { return (uint32_t)now_ms(); }

static const char *orders_answer(const char *in, size_t n, const uint8_t me[4], const struct sockaddr_in *from, char *out, size_t size, enum what *then, int keeper)
{
    static struct numbers numbers;
    struct order o;
    char back[100] = "", own[100];
    const char *wrong = card_order(&o, in, n, own);
    if (!wrong && !*own) wrong = own_order(&o, in, n);
    if (wrong) return wrong;
    if (o.what == STATUS && !*own) {
        uint8_t number[NUMBER];
        if (getrandom(number, sizeof number, GRND_NONBLOCK) != sizeof number) return "there are no random numbers yet";
        number_out(&numbers, number, orders_ms());
        const uint8_t *s = note.sum;
        char sum[9] = "-";
        if (*note.what) snprintf(sum, sizeof sum, "%02x%02x%02x%02x", s[0], s[1], s[2], s[3]);
        const int seconds = trial_seconds(), left = seconds - (int)(orders_ms() / 1000);
        char trial[40] = "no";
        if (seconds && !access(STAY, F_OK)) strcpy(trial, "no more, it stays");
        else if (seconds) snprintf(trial, sizeof trial, "restarts in %d s without \"stay\"", left > 0 ? left : 0);
        int at = snprintf(out, size, "net-boot-pi answer 1\nstate running\nsystem %s\nversion %s\nfrom %s\nkept %s\nchecksum %s\nruns %s %s\ntrial %s\nup %u\norders %s\nnumber ", *note.system ? note.system : "-",
                          *note.version ? note.version : "-", note.from_card ? "card" : "server", note.kept ? "yes" : "no", sum, our_name(), VERSION, trial, orders_ms() / 1000, note.has_key ? "signed" : "none");
        for (int i = 0; i < NUMBER; i++) at += snprintf(out + at, size - (size_t)at, "%02x", number[i]);
        at += snprintf(out + at, size - (size_t)at, "\n");
        FILE *const f = for_card ? fopen(REPORT, "re") : NULL;                  // what upgrade.c has said so far
        char line[160];
        while (f && size - (size_t)at > sizeof line + 8 && fgets(line, sizeof line, f)) line[strcspn(line, "\n")] = 0, at += snprintf(out + at, size - (size_t)at, "card %s\n", line);
        if (f) fclose(f);
        return NULL;
    }
    // Nothing of what this says helps somebody without the key
    if (!note.has_key) return "there is no key in boot.txt, so nobody can give orders";
    if (memcmp(o.to, me, 4)) return "it is for another address";
    if (!number_known(&numbers, o.number, orders_ms())) return "its number is old, was used, or is not from here";
    if (crypto_ed25519_check(o.signature, note.key, (const uint8_t *)in, o.is_signed)) return "the signature is wrong";
    number_used(&numbers, o.number);
    if (o.what == FACTORY_RESET) {
        static char why[100];
        if (write(keeper, "F", 1) != 1 || read(keeper, back, sizeof back - 1) < 1) return "nobody here can do it now";
        if (strcmp(back, "ok")) return strcpy(why, back);
    }
    if (*own) {
        char ask[140], ip[20];
        static char why[100];
        const int l = snprintf(ask, sizeof ask, "%s %s", own, inet_ntop(AF_INET, &from->sin_addr, ip, sizeof ip));
        if (write(keeper, ask, (size_t)l) != l || read(keeper, back, sizeof back - 1) < 1) return "nobody here can do it now";
        if (strcmp(back, "ok")) return strcpy(why, back);
        snprintf(out, size, "net-boot-pi answer 1\nbegun\n");
        return NULL;
    }
    if ((int)o.what != STAY_HERE && for_card) {                // the keeper knows whether the card gets written just now: a restart would be a cut
        if (write(keeper, "H", 1) != 1 || read(keeper, back, sizeof back - 1) < 1 || strcmp(back, "ok")) return "it works on the card just now";
        memset(back, 0, sizeof back);
    }
    if ((int)o.what == STAY_HERE) {
        if (write(keeper, "S", 1) != 1 || read(keeper, back, sizeof back - 1) < 1 || strcmp(back, "ok")) return "nobody here can do it now";
        snprintf(out, size, "net-boot-pi answer 1\nstays\n");
        return NULL;
    }
    *then = o.what;
    snprintf(out, size, "net-boot-pi answer 1\n%s\n", o.what == REBOOT ? "restarting" : "resetting");
    return NULL;
}

static void orders_process(int keeper)
{
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), yes = 1;
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(DOOR_PORT) };
    if (fd < 0 || setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &yes, sizeof yes) || bind(fd, (struct sockaddr *)&at, sizeof at)) { say("ORDERS: port %d: %s", DOOR_PORT, strerror(errno)); pause_ms(5000); _exit(1); }
    explicit_bzero(token, sizeof token), explicit_bzero(wifi_password, sizeof wifi_password);
    if (setgroups(0, NULL) || setgid(DOOR_USER) || setuid(DOOR_USER) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) _exit(1);
    prctl(PR_SET_PDEATHSIG, SIGKILL), prctl(PR_SET_DUMPABLE, 0);
    for (;;) {
        char in[ORDER_LONGEST + 1], out[1400], more[CMSG_SPACE(sizeof(struct in_pktinfo))];
        struct sockaddr_in from;
        struct iovec v = { in, sizeof in };
        struct msghdr m = { .msg_name = &from, .msg_namelen = sizeof from, .msg_iov = &v, .msg_iovlen = 1, .msg_control = more, .msg_controllen = sizeof more };
        const long n = recvmsg(fd, &m, 0);
        if (n < 0) { pause_ms(100); continue; }
        uint8_t me[4] = { 0 };                                 // the address of ours that this came to
        for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
            if (c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_PKTINFO) memcpy(me, &((struct in_pktinfo *)CMSG_DATA(c))->ipi_spec_dst, 4);
        enum what then = STATUS;
        const char *const wrong = n > ORDER_LONGEST ? "this is too long" : orders_answer(in, (size_t)n, me, &from, out, sizeof out, &then, keeper);
        if (wrong) snprintf(out, sizeof out, "net-boot-pi answer 1\nrefused: %s\n", wrong), say("ORDERS: refused, %s", wrong);
        for (int i = 0; i < (then == STATUS ? 1 : 3); i++) {   // after an order nobody is here to say it again
            sendto(fd, out, strlen(out), 0, (struct sockaddr *)&from, sizeof from);
            if (then != STATUS) pause_ms(100);
        }
        if (then != STATUS && write(keeper, "R", 1)) {}
    }
}

static pid_t orders_start(void)
{
    int both[2];
    if (orders_pipe >= 0) close(orders_pipe);
    orders_pipe = -1;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, both)) return 0;
    const pid_t p = fork();
    if (!p) close(both[0]), orders_process(both[1]);
    close(both[1]);
    if (p < 0) return close(both[0]), 0;
    orders_pipe = both[0];
    return p;
}

static void restart(const char *why);
static pid_t card_work;
static void card_begin(const char *order)                      // upgrade.c, in a process of its own: here the watchdog wants its food. It goes on if the keeper ends
{
    char first[8] = "", a[8] = "", sum[65] = "", from[20] = "";
    const bool go = *order == 'g', claw = !go && sscanf(order, "%7s %7s %64s %19s", first, a, sum, from) == 4;
    if (go) sscanf(order, "go %64s", sum);
    char *const command[] = { "/usr/bin/upgrade", go ? "go" : "look", go ? sum : claw ? from : NULL, claw ? a : NULL, sum, NULL };
    if ((card_work = fork())) return;
    setsid();
    unlink(REPORT);
    const int fd = open(REPORT, O_WRONLY | O_CREAT | O_EXCL | O_APPEND, 0444);
    dup2(fd, 1);
    execv(*command, command);
    _exit(127);
}
static void orders_look(void)                                  // the keeper, whenever it comes by
{
    char order[140] = "";
    if (orders_pipe < 0 || recv(orders_pipe, order, sizeof order - 1, MSG_DONTWAIT) < 1) return;
    const char what = *order;
    const bool busy = card_work > 0 || trial_held() || !access(BROKEN, F_OK);
    if (what == 'l' || what == 'g' || what == 'H') {
        if (!busy && what != 'H') say("ORDERS: the card: %.4s", order), card_begin(order);
        if (send(orders_pipe, busy ? "it works on the card just now" : "ok", busy ? 29 : 2, MSG_NOSIGNAL)) {}
    }
    if (what == 'R') restart("a signed order");
    if (what == 'S') {
        const int fd = open(STAY, O_WRONLY | O_CREAT | O_CLOEXEC, 0444);
        if (fd >= 0) close(fd), say("ORDERS: it stays");
        if (send(orders_pipe, fd < 0 ? "no" : "ok", 2, MSG_NOSIGNAL)) {}
    }
    if (what == 'F') {
        const char *const wrong = busy ? "it works on the card just now" : forget();
        say("ORDERS: factory reset: %s", wrong ? wrong : note.first ? "forgotten" : "nothing is kept on this card");
        if (send(orders_pipe, wrong ? wrong : "ok", strlen(wrong ? wrong : "ok"), MSG_NOSIGNAL)) {}
    }
}
