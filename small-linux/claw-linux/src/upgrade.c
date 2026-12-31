// The card of net-boot-pi gets a newer loader while it lies in the Pi. card.c knows the card; this is the Linux around it: the device, claw.txt, the words.
//
//   upgrade look [ADDRESS PORT SHA256]    works out every write, and names the SHA-256 of that list. With the three, claw.txt comes from there first, and belongs to it. Writes nothing
//   upgrade go LIST                       makes these writes, if the list still has that SHA-256
//
// Nothing gets mounted, and boot.txt is not opened
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/fs.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include "card.h"
#include "sha256.h"
#include "trial.h"
#ifndef CARD
#define CARD "/dev/mmcblk0"
#define LOADER "/usr/share/loader/kernel8.img"
#define CLAW "/run/claw-for-the-card"
#endif

static struct card_plan p;
static void tell(const char *format, ...)                      // to the report, which the keeper sends to whoever asks and the monitor shows, and to the kernel's log, as say() in keeper.c
{
    char text[300];
    va_list a;
    va_start(a, format);
    const int n = vsnprintf(text, sizeof text - 1, format, a);
    va_end(a);
    const size_t l = n < (int)sizeof text - 1 ? (size_t)n : sizeof text - 2;
    text[l] = '\n';
    if (write(1, text, l + 1) < 0 || write(2, text, l + 1) < 0) {}
#ifndef TEST                                                   // standard error leads nowhere since nobody but the recorder writes to the serial port: for a while no log had a word of all this
    char line[sizeof text + 20];
    const int log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC), m = snprintf(line, sizeof line, "<5>claw: CARD: %s", text);
    if (log >= 0) { if (write(log, line, (size_t)m)) {} close(log); }
#endif
}
static void step(const char *done) { tell("%s", done); }
static _Noreturn void stop(const char *format, ...)
{
    char text[200];
    va_list a;
    va_start(a, format), vsnprintf(text, sizeof text, format, a), va_end(a);
    tell("STOP: %s%s", text, p.wrote ? "" : ". Nothing was written");
    exit(1);
}

static char why[80];                                           // what the last access that failed was, and how long it took
static bool raw_(void *with, uint32_t at, void *data, uint32_t n, bool in)      // past the memory of Linux. n: 128 at most
{
    static _Alignas(4096) uint8_t block[128 * SECTOR];
    const int fd = *(int *)with;
    const long bytes = (long)n * SECTOR;
    if (n > 128) return false;
#ifdef TEST                                                    // "FIRST TIMES": the card does not answer, from access number FIRST on, so many times
    static int access_;
    const char *const fail = getenv("FAIL");
    int first, times;
    access_++;
    if (getenv("ACCESSES")) fprintf(stderr, "access %d %c\n", access_, in ? 'r' : 'w');
    if (fail && sscanf(fail, "%d %d", &first, &times) == 2 && access_ >= first && access_ < first + times) return errno = EIO, false;
#endif
    if (in) return pread(fd, block, (size_t)bytes, (off_t)at * SECTOR) == bytes && memcpy(data, block, (size_t)bytes);
    memcpy(block, data, (size_t)bytes);
#ifdef TEST                                                    // the power goes off at write number CUT, in the middle of it if it is a long one
    static int count;
    const char *const cut = getenv("CUT");
    const char *const spoil = getenv("SPOIL");                 // "SECTOR TIMES": the card says yes, and has something else there
    static int spoilt;
    unsigned s_at; int s_times;
    if (spoil && sscanf(spoil, "%u %d", &s_at, &s_times) == 2 && s_at == at && spoilt < s_times) spoilt++, memset(block, 0xa5, sizeof block);
    if (cut && ++count == atoi(cut)) { if (pwrite(fd, block, n / 2 * SECTOR, (off_t)at * SECTOR)) {} _exit(99); }
    if (getenv("WRITES")) fprintf(stderr, "%u %u\n", at, n);
#endif
    return pwrite(fd, block, (size_t)bytes, (off_t)at * SECTOR) == bytes;
}
static bool raw(void *with, uint32_t at, void *data, uint32_t n, bool in)
{
    struct timespec a, e;
    errno = 0, clock_gettime(CLOCK_MONOTONIC, &a);
    if (raw_(with, at, data, n, in)) return true;
    const int no = errno;
    clock_gettime(CLOCK_MONOTONIC, &e);
    snprintf(why, sizeof why, " (%s sector %u, %u long: %s, after %d s)", in ? "reading" : "writing", at, n, no ? strerror(no) : "not all of it", (int)(e.tv_sec - a.tv_sec));
    return false;
}
static bool raw_in(void *with, uint32_t at, void *to, uint32_t n) { return raw(with, at, to, n, true); }
static bool raw_out(void *with, uint32_t at, const void *from, uint32_t n) { return raw(with, at, (void *)from, n, false); }
static bool flush(void *with) { return !fsync(*(int *)with); }

static void hex(const uint8_t sum[32], char to[65]) { for (int i = 0; i < 32; i++) sprintf(to + 2 * i, "%02x", sum[i]); }
static void unhex(const char *from, uint8_t sum[32]) { for (int i = 0; i < 32; i++) { unsigned x = 0; sscanf(from + 2 * i, "%2x", &x), sum[i] = (uint8_t)x; } }
static void sum_of(const uint8_t *data, uint32_t n, uint8_t sum[32]) { struct sha256 s; sha256_begin(&s), sha256_more(&s, data, n), sha256_end(&s, sum); }

static uint8_t *whole(const char *file, uint32_t *n)           // NULL: it is not there
{
    struct stat st;
    const int fd = open(file, O_RDONLY | O_CLOEXEC);
    uint8_t *to = NULL;
    if (fd >= 0 && !fstat(fd, &st) && st.st_size > 0 && st.st_size < 16 << 20 && (to = malloc((size_t)st.st_size)) && read(fd, to, (size_t)st.st_size) != st.st_size) free(to), to = NULL;
    if (fd >= 0) close(fd);
    if (to) *n = (uint32_t)st.st_size;
    return to;
}

static void fetch(const char *address, const char *port, const char *sum)       // claw.txt. The order was signed and names the SHA-256, so it does not matter who answers
{
    static uint8_t in[10000];
    const struct timeval patience = { 5, 0 };
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(port)) };
    static const char ask[] = "GET /claw.txt HTTP/1.0\r\n\r\n";
    const int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    size_t got = 0;
    const time_t until = time(NULL) + 20;                      // for all of it: the next one who gives an order waits for this
    uint8_t is[32], want[32];
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience), setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
    if (inet_pton(AF_INET, address, &to.sin_addr) != 1 || connect(s, (struct sockaddr *)&to, sizeof to) || send(s, ask, sizeof ask - 1, MSG_NOSIGNAL) != sizeof ask - 1)
        stop("claw.txt: %s:%s does not answer (%s)", address, port, strerror(errno));
    for (long some; got < sizeof in && time(NULL) < until && (some = recv(s, in + got, sizeof in - got, 0)) > 0;) got += (size_t)some;
    close(s);
    uint8_t *const body = memmem(in, got, "\r\n\r\n", 4);
    if (!body || got == sizeof in) stop("claw.txt did not come");
    const size_t n = (size_t)(in + got - body - 4);
    sum_of(body + 4, (uint32_t)n, is), unhex(sum, want);
    if (!n || memcmp(is, want, 32)) stop("claw.txt is not the one of the order (SHA-256)");
    const int fd = open(CLAW, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, body + 4, n) != (long)n) stop("claw.txt cannot be kept until \"go\"");
    close(fd);
}

int main(int argc, char **argv)
{
    const bool go = argc == 3 && !strcmp(argv[1], "go") && strlen(argv[2]) == 64;
    if (!go && !((argc == 2 || argc == 5) && !strcmp(argv[1], "look"))) stop("upgrade look [ADDRESS PORT SHA256] | go LIST");
    if (go && !trial_hold()) stop("the end of the trial cannot be put off");    // from here on nobody restarts the Pi, until this process has ended
    const int never = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);       // short of memory? Then somebody else goes, not the one who writes
    if (never >= 0) { if (write(never, "-1000", 5)) {} close(never); }
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int trial = trial_seconds();
    if (go && trial && access(STAY, F_OK) && trial - t.tv_sec < 30) stop("this system restarts in %d s, that is too short. Wait for the next start", trial - (int)t.tv_sec);
    FILE *const f = fopen("/proc/self/mounts", "re");
    char line[512];
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, CARD, sizeof CARD - 1)) stop("the card is mounted");
    if (f) fclose(f);

    int fd = open(CARD, (go ? O_RDWR : O_RDONLY) | O_DIRECT | O_SYNC | O_CLOEXEC);
    struct stat st;
    uint64_t size = 0;
    if (fd < 0 || fstat(fd, &st)) stop("the card does not open: %s", strerror(errno));
    if (!S_ISBLK(st.st_mode)) size = (uint64_t)st.st_size;
    else if (ioctl(fd, BLKGETSIZE64, &size)) stop("the card does not say its size");
    if (!go) { unlink(CLAW); if (argc == 5) fetch(argv[2], argv[3], argv[4]); }

    struct card_wish wish = { .sectors = size / SECTOR > UINT32_MAX ? UINT32_MAX : (uint32_t)(size / SECTOR) };
    uint8_t sum[32];
    char list[65];
    unhex(LOADER_SUM, wish.loader_sum), unhex(OLD_LOADER_SUM, wish.old_sum);
    if (!(wish.loader = whole(LOADER, &wish.loader_n))) stop("the new loader is not in this system");
    sum_of(wish.loader, wish.loader_n, sum);
    if (memcmp(sum, wish.loader_sum, 32)) stop("the new loader is not the one that was proven");
    wish.claw = whole(CLAW, &wish.claw_n);
    struct keep_card card = { &fd, raw_in, raw_out, 0 };
    const char *wrong = card_plan(&p, &card, &wish);
    if (wrong) stop("%s%s", wrong, why);
    hex(p.sum, list);
    if (!go) {
        tell("the card is that of net-boot-pi, id 4e455442. kernel8.img is the %s loader, %.16s", p.has_loader ? "NEW" : "old", p.has_loader ? LOADER_SUM : OLD_LOADER_SUM);
        if (!p.n) return tell("LOOK: nothing to do, all of it is there"), 0;
        static const char *const what[] = { "", "new file", "chains", "empty", "MBR", "root, the switch" };
        for (int i = 0; i < p.n; i++) tell("write %d: sector %u, %u long: %s", i + 1, p.write[i].at, p.write[i].n, what[p.write[i].step]);
        return tell("LOOK: ready%s. list %s", wish.claw ? ", with claw.txt" : "", list), 0;
    }
    if (!p.n) return tell("DONE: all of it was there already. Nothing was written"), 0;
    if (strcmp(list, argv[2])) stop("the list of writes is another one than that of the order. Say \"look\" again");
    if ((wrong = card_do(&p, &wish, flush, step)) && p.broken) {
        const int no = open(BROKEN, O_WRONLY | O_CREAT | O_CLOEXEC, 0444);      // from now on nobody restarts this Pi, however long it takes
        if (no >= 0) close(no);
        tell("DO NOT RESTART AND DO NOT PULL THE PLUG: %s%s. It goes on trying", wrong, why);
        while (!card_mend(&p, flush)) sleep(5);
        unlink(BROKEN);
        stop("mended: the old state is there again, and the card starts. Do not trust this card");
    }
    if (wrong) stop("%s%s", wrong, why);
    // And once more from the beginning: there must be nothing left to do
    if ((wrong = card_plan(&p, &card, &wish)) || p.n || !p.has_loader || !p.has_place) p.wrote = true, stop("the card reads back as something else than what was written: %s", wrong ? wrong : "it is not complete");
    unlink(CLAW);
    tell("DONE: loader %.16s and a place to keep a system%s. All read back, boot.txt was not opened", LOADER_SUM, wish.claw ? ", and claw.txt" : "");
    return 0;
}
