// The one program that has the sound chip of the HAT (TLV320AIC3104, ReSpeaker 2-Mics Pi HAT V2.0). What the microphones hear goes to stdout: 48000 frames a second, 16 bits,
// left and right. What comes from stdin is said: the same, but one channel. SIGUSR1: be quiet at once.
//
//   hat [--limit DB] [--show FILE]
//
//   --limit DB            for the loudspeaker, -12.5 if nobody says otherwise. -6.5 is the most that is taken, whoever asks
//   --show FILE           the newest sound for the orb, see show.h
//
// The registers and their order are those of Flow OS (Circle's driver and ../../../bare-metal/flow-os-pi/patches/90-hat-speaks.patch), where they have proved themselves on the
// real board. Behind the left line output sits an amplifier that nothing can switch off: its limit, register 82, is written and read back before that output opens.
//
// Both directions run in step, as many frames out as in, silence too: the clock is the same, so nothing drifts. And preparing one direction halts the other for a moment, which
// may swap left and right: so it happens only here at the start.
#define _GNU_SOURCE
#include "show.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sound/asound.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

enum { RATE = 48000, PERIOD = 480, PERIODS = 20, AHEAD = 4, WHO = 104, ADDRESS = 0x18, GAIN = 28, LOUDEST = 13, USUAL = 25 };  // LOUDEST, USUAL: half dB below full
static int bus = -1, ears = -1, mouth = -1;
static volatile sig_atomic_t over, hush;

static void say(const char *f, ...)
{
    char s[256]; va_list a;
    va_start(a, f); int n = vsnprintf(s, sizeof s - 1, f, a); va_end(a);
    if (n > (int)sizeof s - 2) n = sizeof s - 2;
    s[n++] = '\n';
    if (write(2, s, n) < 0) { }
}
static void wait_ms(int ms) { struct timespec t = { ms / 1000, ms % 1000 * 1000000L }; while (nanosleep(&t, &t) && errno == EINTR); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

// ---- the chip

static bool put(uint8_t reg, uint8_t value) { uint8_t b[] = { reg, value }; return write(bus, b, 2) == 2; }
static bool get(uint8_t reg, uint8_t *value)
{
    struct i2c_msg m[] = { { ADDRESS, 0, 1, &reg }, { ADDRESS, I2C_M_RD, 1, value } };
    struct i2c_rdwr_ioctl_data d = { m, 2 };
    return ioctl(bus, I2C_RDWR, &d) == 2;
}
static bool puts_(const uint8_t (*r)[2], int n) { for (int i = 0; i < n; i++) if (!put(r[i][0], r[i][1])) return false; return true; }
#define ALL(...) puts_((const uint8_t[][2]){ __VA_ARGS__ }, sizeof (uint8_t[][2]){ __VA_ARGS__ } / 2)

static bool is_it(void)                                        // after a reset it has these values. No other chip at this address does
{
    static const uint8_t is[][2] = { { 0, 0 }, { 3, 0x10 }, { 15, 0x80 }, { 16, 0x80 }, { 19, 0x78 }, { 22, 0x78 }, { 43, 0x80 }, { 44, 0x80 } };
    int good = 0; uint8_t v;
    for (unsigned i = 0; i < sizeof is / sizeof *is; i++) good += get(is[i][0], &v) && v == is[i][1];
    return good >= 7;
}
static bool volume(int db) { return ALL({ 15, db * 2 }, { 16, db * 2 }); }
static bool mute(bool on) { return put(43, on ? 0x80 : 0); }

static const char *chip(int limit)                             // NULL: it runs
{
    if (!ALL({ 0, 0 }, { 1, 0x80 })) return "nobody answers at the I2C address 0x18";
    wait_ms(2);
    if (!is_it()) return "what answers at the I2C address 0x18 is no TLV320AIC3104";
    uint8_t route = 0;
    if (!ALL({ 3, 0x20 }, { 102, 0x02 }, { 101, 0x01 },        // 24.576 MHz / (128 * 4), without the PLL
             { 8, 0xc0 }, { 9, 0x30 },                         // it makes both clocks: I2S, 32 bits for each side
             { 0, 1 }, { 65, 0x7f }, { 66, 0xd5 }, { 67, 0x80 }, { 68, 0x2b }, { 69, 0x7f }, { 70, 0xaa },       // nothing below 20 Hz: left, and right
             { 71, 0x7f }, { 72, 0xd5 }, { 73, 0x80 }, { 74, 0x2b }, { 75, 0x7f }, { 76, 0xaa }, { 0, 0 }, { 107, 0xf0 }, { 12, 0x50 },
             { 25, 0x80 }, { 15, 0 }, { 16, 0 }, { 19, 0x04 }, { 22, 0x04 },                                      // microphones and converters: the clocks begin
             { 43, 0x80 }, { 7, 0x08 }, { 82, 0x80 | limit })) return "the sound chip stopped answering";
    if (!get(82, &route) || route != (0x80 | limit)) return "the limit for the loudspeaker does not hold: its output stays shut";
    if (!ALL({ 37, 0x80 }, { 86, 0x09 })) return "the sound chip stopped answering";
    wait_ms(1200);                                             // the capacitors before the microphones get charged, best at the lowest gain
    if (!volume(GAIN)) return "the sound chip stopped answering";
    wait_ms(100);
    return NULL;
}
static void chip_off(void) { if (bus >= 0) { put(0, 0); mute(true); wait_ms(5); put(86, 0); put(1, 0x80); } }

// ---- the samples

static void mask(struct snd_pcm_hw_params *p, int what, unsigned bit) { struct snd_mask *m = &p->masks[what - SNDRV_PCM_HW_PARAM_FIRST_MASK]; memset(m, 0, sizeof *m); m->bits[bit / 32] = 1u << bit % 32; }
static void number(struct snd_pcm_hw_params *p, int what, unsigned n) { struct snd_interval *i = &p->intervals[what - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; memset(i, 0, sizeof *i); i->min = i->max = n, i->integer = 1; }

static int device(bool out)
{
    char name[32];                                             // which of the two comes first is up to the kernel
    int fd = -1;
    for (int i = 0; i < 200 && fd < 0; i++) {
        snprintf(name, sizeof name, "/dev/snd/pcmC0D%d%c", i & 1, out ? 'p' : 'c');
        if ((fd = open(name, O_RDWR | O_CLOEXEC)) < 0 && errno != ENOENT) return -1;
        if (fd < 0 && i & 1) wait_ms(100);                     // the driver may still be on its way
    }
    if (fd < 0) return -1;
    struct snd_pcm_hw_params h; memset(&h, 0, sizeof h);
    for (unsigned i = 0; i < sizeof h.masks / sizeof *h.masks; i++) memset(&h.masks[i], 0xff, sizeof *h.masks);
    for (unsigned i = 0; i < sizeof h.intervals / sizeof *h.intervals; i++) h.intervals[i].max = ~0u;
    h.rmask = ~0u, h.info = ~0u;
    mask(&h, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED); mask(&h, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S32_LE); mask(&h, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    number(&h, SNDRV_PCM_HW_PARAM_CHANNELS, 2); number(&h, SNDRV_PCM_HW_PARAM_RATE, RATE); number(&h, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, PERIOD); number(&h, SNDRV_PCM_HW_PARAM_PERIODS, PERIODS);
    struct snd_pcm_sw_params s = { .period_step = 1, .avail_min = PERIOD, .start_threshold = out ? PERIOD * AHEAD : 1, .stop_threshold = PERIOD * PERIODS, .boundary = PERIOD * PERIODS };
    while (s.boundary * 2 < 0x40000000) s.boundary *= 2;
    if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &h) || ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &s) || ioctl(fd, SNDRV_PCM_IOCTL_PREPARE)) { close(fd); return -1; }
    return fd;
}
static bool frames(int fd, bool out, int32_t (*at)[2], int n)
{
    struct snd_xferi x = { 0, at, n };
    int r;
    while ((r = ioctl(fd, out ? SNDRV_PCM_IOCTL_WRITEI_FRAMES : SNDRV_PCM_IOCTL_READI_FRAMES, &x)) && errno == EINTR && !over) x.buf = at;
    return !r && x.result == n;
}
static bool start(void)                                        // both prepared; then a little silence ahead, and both run
{
    static int32_t none[PERIOD][2];
    if (ioctl(mouth, SNDRV_PCM_IOCTL_DROP) && errno != EBADFD) return false;
    if (ioctl(ears, SNDRV_PCM_IOCTL_DROP) && errno != EBADFD) return false;
    if (ioctl(mouth, SNDRV_PCM_IOCTL_PREPARE) || ioctl(ears, SNDRV_PCM_IOCTL_PREPARE)) return false;
    for (int i = 0; i < AHEAD; i++) if (!frames(mouth, true, none, PERIOD)) return false;
    return !ioctl(ears, SNDRV_PCM_IOCTL_START);
}
// Only the loudspeaker has run dry: it begins again with a little silence and the piece that did not go out, and what somebody says meanwhile is not lost
static bool mouth_again(int32_t (*piece)[2])
{
    static int32_t none[PERIOD][2];
    if ((ioctl(mouth, SNDRV_PCM_IOCTL_DROP) && errno != EBADFD) || ioctl(mouth, SNDRV_PCM_IOCTL_PREPARE)) return false;
    for (int i = 1; i < AHEAD; i++) if (!frames(mouth, true, none, PERIOD)) return false;
    return frames(mouth, true, piece, PERIOD);
}

static void ends(int s) { (void)s; over = 1; }
static void quiet(int s) { (void)s; hush = 1; }

int main(int n, char **a)
{
    if (n == 2 && !strcmp(a[1], "--there")) {                  // 0: the chip answers. Nothing in it is changed
        for (int i = 0; i < 30 && (bus = open("/dev/i2c-1", O_RDWR | O_CLOEXEC)) < 0; i++) wait_ms(100);
        char page = 0;
        return bus >= 0 && !ioctl(bus, I2C_SLAVE, ADDRESS) && read(bus, &page, 1) == 1 ? 0 : 3;
    }
    int limit = USUAL, wishes = -1;                            // wishes: whoever may not send us a signal writes a letter there
    struct show *show = NULL;
    for (int i = 1; i < n; i += 2) if (i + 1 < n && !strcmp(a[i], "--limit")) {
        char *e; const double db = strtod(a[i + 1], &e);
        if (*e || e == a[i + 1] || !(db <= -LOUDEST / 2. && db >= -40)) { say("hat: --limit: from -40 to %.1f dB, nothing louder", -LOUDEST / 2.); return 2; }
        limit = (int)(-db * 2 + .999);                         // rather quieter than asked
    } else if (i + 1 < n && !strcmp(a[i], "--show")) {
        const int fd = open(a[i + 1], O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (fd < 0 || ftruncate(fd, sizeof *show) || (show = mmap(NULL, sizeof *show, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) { say("hat: --show %s: %s", a[i + 1], strerror(errno)); return 1; }
        close(fd);
    } else if (i + 1 < n && !strcmp(a[i], "--quiet")) {
        wishes = atoi(a[i + 1]);
        if (wishes < 3 || fcntl(wishes, F_SETFL, O_NONBLOCK)) { say("hat: --quiet: the number of an open file"); return 2; }
    } else { say("hat --there | [--limit DB] [--show FILE] [--quiet FD]"); return 2; }
    sigaction(SIGTERM, &(struct sigaction){ .sa_handler = ends }, NULL); sigaction(SIGINT, &(struct sigaction){ .sa_handler = ends }, NULL);
    sigaction(SIGUSR1, &(struct sigaction){ .sa_handler = quiet }, NULL); signal(SIGPIPE, SIG_IGN);

    for (int i = 0; i < 100 && (bus = open("/dev/i2c-1", O_RDWR | O_CLOEXEC)) < 0 && errno == ENOENT; i++) wait_ms(100);
    if (bus < 0 || ioctl(bus, I2C_SLAVE, ADDRESS)) { say("hat: no I2C bus: %s", strerror(errno)); return 1; }
    const char *why = chip(limit);
    if (why) { say("hat: %s", why); chip_off(); return 1; }
    if ((mouth = device(true)) < 0 || (ears = device(false)) < 0) { say("hat: no sound device: %s", strerror(errno)); chip_off(); return 1; }
    // It has 10 ms for each piece, and does little in them: before all that calculates. Without this the ears on a busy Pi make the sound stop
    if (sched_setscheduler(0, SCHED_FIFO, &(struct sched_param){ .sched_priority = 10 })) say("hat: no better place in the queue for the processor: %s", strerror(errno));
    if (!getuid() && (setgroups(0, NULL) || setgid(WHO) || setuid(WHO) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))) { say("hat: it stays root: no"); chip_off(); return 1; }
    if (wishes >= 0) prctl(PR_SET_PDEATHSIG, SIGTERM);        // talk has started it, and it ends with it. A new user has made the kernel forget that
    fcntl(0, F_SETFL, O_NONBLOCK); fcntl(1, F_SETFL, O_NONBLOCK); fcntl(1, F_SETPIPE_SZ, 1 << 18);

    static int32_t in[PERIOD][2], out[PERIOD][2];
    static int16_t heard[PERIOD][2], voice[PERIOD];
    bool runs = false, talks = false, listens = true; int part = 0, still = 0, stops = 0; long lost = 0, all = 0; double since = 0, good = now();       // good: the last time that half a second had come in one piece
    while (!over) {
        if (!runs) {
            // A busy Pi can be late even for this. Whoever ends here takes the question along that is on its way: so only when it has not helped for 20 s
            if (now() - good > 20) { say("hat: the sound does not start: %s", strerror(errno)); break; }
            if (!start()) { wait_ms(50); continue; }
            runs = true, all = 0, since = now();
        }
        // A second without a sound: a clock that stands still, or a Pi that was held up. It begins again; "good" ends it if that never helps
        if (!poll(&(struct pollfd){ ears, POLLIN, 0 }, 1, 1000)) { stops++; runs = false; say("hat: no sound has come for a second (%d), it begins again", stops); continue; }
        if (!frames(ears, false, in, PERIOD)) { if (over) break; stops++; runs = false; say("hat: the sound has stopped (%d), it begins again", stops); continue; }
        if ((all += PERIOD) == RATE * 2L) {
            const double rate = all / (now() - since);
            say("hat: listening, %.0f frames a second, the loudspeaker at %.1f dB at most", rate, -limit / 2.);
        }
        if (all > RATE / 2) good = now();
        for (int i = 0; i < PERIOD; i++) for (int s = 0; s < 2; s++) { const int32_t v = in[i][s] >> 15; heard[i][s] = (int16_t)(v + 1 > 65535 ? 32767 : (v + 1) >> 1); }
        if (show) {
            uint32_t at = show->n;
            for (int i = 0; i < PERIOD; i++) show->sound[at++ % SHOWN] = (heard[i][0] + heard[i][1]) / 2;
            __atomic_store_n(&show->n, at, __ATOMIC_RELEASE);
        }
        const ssize_t w = write(1, heard, sizeof heard);       // a pipe takes 1920 bytes whole or not at all
        if (w < 0 && errno == EPIPE) break;
        if (w < 0 && !(lost++ % 100)) say("hat: nobody takes the sound: %ld ms lost", lost * PERIOD * 1000L / RATE);

        char wish[16];
        if (wishes >= 0 && read(wishes, wish, sizeof wish) > 0) hush = 1;
        if (hush) { char rest[4096]; hush = 0; part = 0; while (read(0, rest, sizeof rest) > 0); if (talks) mute(true), talks = false; }
        for (ssize_t r; listens && part < (int)sizeof voice && (r = read(0, (char *)voice + part, sizeof voice - part)) != -1; part += r) if (!r) { listens = false; break; }
        const int have = part / 2 == PERIOD || (part && (!listens || still)) ? part / 2 : 0;                                  // wait 10 ms for the rest of a piece, no more
        still = have ? 0 : still + 1;
        if (have && !talks) mute(false), talks = true;
        for (int i = 0; i < PERIOD; i++) out[i][0] = out[i][1] = i < have ? voice[i] * 65536 : 0;
        if (have) part = 0;
        if (talks && still > AHEAD + 10) mute(true), talks = false;                                                         // when all of it has been heard
        if (!frames(mouth, true, out, PERIOD)) {
            if (over) break;
            stops++, runs = mouth_again(out);
            say("hat: the voice has stopped (%d), %s", stops, runs ? "it goes on, and the ears have not stopped" : "it begins again");
        }
    }
    chip_off();
    say("hat: over");
    return over ? 0 : 1;
}
