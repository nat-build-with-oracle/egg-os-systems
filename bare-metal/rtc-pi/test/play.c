// Plays the Pi on this computer: the core of ../src with a UDP socket, a made-up picture and a made-up sound. ../try and peer.py start it.
//
//   play [--port N] [--loss PERCENT] [--fps N] [--size WxH] [--bytes N] [--still] [--old]        old: it does not know G.722, and says nothing about that
//
// On its standard input comes a line for each browser:    offer NAME PASSWORD FINGERPRINT-IN-HEX PICTURE SOUND
// and on its standard output a line back:                 answer NAME PASSWORD FINGERPRINT PORT PICTURE SOUND
// The newest one counts. The end of its input ends it. What comes over the data channel goes back with "echo: " before it, bytes as they are.
//
// The picture: a bar that wanders, and in its upper left corner 16 fields, white for 1 and black for 0: the number of the picture. So who looks at it
// can say which one this is, and how old. The sound: 440 Hz, with a beat every second; if the browser
// takes G.722, also a soft tone of 6000 Hz, which no telephone brings.
#include "rtc.h"
#include "g722.h"
#include "minih264e.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { FIELD = 16, FIELDS = 16 };

static int s, loss, whole = 1, sent, thrown, heard;
static double loud;

static uint32_t now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static int from_system(void *user, uint8_t *to, size_t n)
{
    static int f = -1;
    if (f < 0) f = open("/dev/urandom", O_RDONLY);
    while (n) {
        ssize_t got = read(f, to, n);
        if (got <= 0) return -1;
        to += got, n -= (size_t)got;
    }
    return 0;
}

static void out(void *user, const struct rtc_address *to, const uint8_t *packet, size_t n)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(to->port) };
    memcpy(&a.sin_addr, to->ip, 4);
    if (rand() % 100 < loss) { thrown++; return; }             // as Wi-Fi does it
    sent++;
    if (sendto(s, packet, n, 0, (struct sockaddr *)&a, sizeof a) < 0) fprintf(stderr, "send: %s\n", strerror(errno));
}

static struct rtc *r;
static char *back;
static size_t back_n;
static int back_text;

static void opened(void *user, const char *label) { fprintf(stderr, "open \"%s\"\n", label); }
static void message(void *user, const uint8_t *data, size_t n, bool text)
{
    size_t head = text ? 6 : 0;
    if (n == 7 && text && !memcmp(data, "hang up", 7)) { back_text = -1; return; }
    char *more = realloc(back, head + n + 1);                  // it goes out when the core has done its work
    if (!more) return;
    memcpy(back = more, "echo: ", head), memcpy(back + head, data, n), back_n = head + n, back_text = text ? 1 : 2;
}
static void whole_one(void *user) { whole = 1; }
static struct g722 to_them, from_them;
static int wide, old;                                          // the browser gets G.722; or this plays a Pi that has never heard of it
static void sound(void *user, const uint8_t *data, size_t n, uint32_t stamp)
{
    int16_t x[320];
    heard++;
    if (wide && n == 160) {
        g722_sound(&from_them, data, 160, x);
        for (int i = 0; i < 320; i++) loud = loud * .9995 + .0005 * x[i] * x[i];
        return;
    }
    for (size_t i = 0; i < n; i++) {                           // G.711, µ-law
        int u = ~data[i] & 0xff, v = (((u & 15) << 3) + 0x84) << (u >> 4 & 7);
        loud = loud * .999 + .001 * (v - 0x84) * (v - 0x84);
    }
}

static uint8_t mu_law(int v)
{
    int sign = v < 0 ? 0x80 : 0, e = 7;
    if (v < 0) v = -v;
    if (v > 32635) v = 32635;
    v += 0x84;
    for (int m = 0x4000; e > 0 && !(v & m); m >>= 1) e--;
    return (uint8_t)~(sign | e << 4 | (v >> (e + 3) & 15));
}

static void draw(uint8_t *y, uint8_t *u, uint8_t *v, int w, int h, unsigned count, int still)
{
    int at = still ? w / 2 : (int)(count * 8 % (unsigned)w);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int bar = abs(i - at) < 24;
            y[j * w + i] = (uint8_t)(bar ? 200 : 40 + 60 * j / h + ((i / 32 + j / 32) & 1) * 20);
            if (!(i & 1) && !(j & 1)) u[j / 2 * (w / 2) + i / 2] = bar ? 40 : 150, v[j / 2 * (w / 2) + i / 2] = bar ? 150 : 110;
        }
    for (int b = 0; b < FIELDS; b++)
        for (int j = 0; j < FIELD; j++)
            for (int i = 0; i < FIELD; i++) {
                y[j * w + b * FIELD + i] = count >> (FIELDS - 1 - b) & 1 ? 235 : 16;
                u[j / 2 * (w / 2) + (b * FIELD + i) / 2] = v[j / 2 * (w / 2) + (b * FIELD + i) / 2] = 128;
            }
}

int main(int n, char **a)
{
    int port = 0, fps = 15, w = 640, h = 360, bytes = 12000, still = 0;
    for (int i = 1; i < n; i++) {
        const char *next = i + 1 < n ? a[i + 1] : "";
        if (!strcmp(a[i], "--still")) still = 1;
        else if (!strcmp(a[i], "--old")) old = 1;
        else if (!strcmp(a[i], "--port")) port = atoi(next), i++;
        else if (!strcmp(a[i], "--loss")) loss = atoi(next), i++;
        else if (!strcmp(a[i], "--fps")) fps = atoi(next), i++;
        else if (!strcmp(a[i], "--bytes")) bytes = atoi(next), i++;
        else if (!strcmp(a[i], "--size") && sscanf(next, "%dx%d", &w, &h) == 2) i++;
        else return fprintf(stderr, "play [--port N] [--loss PERCENT] [--fps N] [--size WxH] [--bytes N] [--still] [--old]\n"), 2;
    }
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    socklen_t me_n = sizeof me;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    int big = 1 << 20;
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof me) || getsockname(s, (struct sockaddr *)&me, &me_n)) return perror("socket"), 1;

    H264E_create_param_t make = { .width = w, .height = h, .gop = 0, .vbv_size_bytes = 100000 / 8 * 10, .const_input_flag = 1 };
    int keep_n, scratch_n, e = H264E_sizeof(&make, &keep_n, &scratch_n);
    int hh = (h + 15) & ~15;                                   // it reads whole blocks of 16 lines
    uint8_t *y = calloc(1, (size_t)(w * hh * 3 / 2)), *u = y + w * hh, *v = u + w * hh / 4;
    H264E_persist_t *keep = e ? NULL : aligned_alloc(64, (size_t)((keep_n + 63) & ~63));
    H264E_scratch_t *scratch = e ? NULL : aligned_alloc(64, (size_t)((scratch_n + 63) & ~63));
    if (e || !y || !keep || !scratch || H264E_init(keep, &make)) return fprintf(stderr, "the encoder does not begin: %d\n", e), 1;

    struct rtc_io io = { NULL, out, from_system, opened, message, whole_one, sound };
    uint32_t begin = now();
    struct rtc_host *host = rtc_host_new(from_system, NULL);
    fprintf(stderr, "a key and its paper after %u ms\n", now() - begin);
    if (!host || !(r = rtc_new(host, &io))) return fprintf(stderr, "no room\n"), 1;

    char line[1200];
    size_t line_n = 0;
    uint32_t next_picture = 0, next_sound = 0, count = 0, sample = 0, told = now();
    double worst = 0, all = 0;
    enum rtc_state last = RTC_NOTHING;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (;;) {
        struct pollfd p[2] = { { .fd = s, .events = POLLIN }, { .fd = 0, .events = POLLIN } };
        poll(p, 2, 5);
        uint32_t t = now();
        if (p[0].revents & POLLIN) {
            uint8_t packet[2048];
            struct sockaddr_in f;
            socklen_t f_n = sizeof f;
            ssize_t got = recvfrom(s, packet, sizeof packet, 0, (struct sockaddr *)&f, &f_n);
            struct rtc_address from = { .port = ntohs(f.sin_port) };
            memcpy(from.ip, &f.sin_addr, 4);
            if (got > 0 && rand() % 100 >= loss && rtc_mine(r, &from, packet, (size_t)got)) rtc_packet(r, &from, packet, (size_t)got, t);
        }
        if (p[1].revents) {
            ssize_t got = read(0, line + line_n, sizeof line - line_n - 1);
            if (got <= 0) break;
            line[line_n += (size_t)got] = 0;
            char *end = strchr(line, '\n'), hex[65];
            if (end) {
                struct rtc_offer offer = { .picture = -1, .sound = -1 };
                struct rtc_answer answer;
                *end = 0, line_n = 0;
                bool good = sscanf(line, "offer %256s %256s %64[0-9a-fA-F] %d %d", offer.name, offer.password, hex, &offer.picture, &offer.sound) == 5 && strlen(hex) == 64;
                for (int i = 0; i < 32 && good; i++) {
                    unsigned b;
                    sscanf(hex + 2 * i, "%2x", &b), offer.fingerprint[i] = (uint8_t)b;
                }
                offer.wide = !old, wide = !old && offer.sound == 9, g722_begin(&to_them), g722_begin(&from_them);
                if (!good || !rtc_start(r, &offer, &answer, t)) printf("no\n");
                else printf("answer %s %s %s %d %u %u\n", answer.name, answer.password, answer.fingerprint, ntohs(me.sin_port), answer.picture, answer.sound);
                next_picture = next_sound = t;
                if (good) fprintf(stderr, "the sound: %s\n", offer.sound < 0 ? "none" : wide ? "G.722" : "G.711");
            }
        }
        rtc_tick(r, t);
        if (back_text == -1) back_text = 0, rtc_hang_up(r, "we have been asked to");
        if (back_text && rtc_say(r, back, back_n, back_text == 1, t)) back_text = 0;
        if (rtc_state(r) != last) {
            static const char *const names[] = { "nothing", "waits", "found", "secure", "open", "gone" };
            last = rtc_state(r);
            fprintf(stderr, "%s%s%s\n", names[last], last == RTC_GONE ? ": " : "", rtc_why(r));
        }
        bool on = last == RTC_SECURE || last == RTC_OPEN;
        while (on && (int32_t)(t - next_sound) >= 0) {
            uint8_t g[160];
            int16_t x[320];
            for (int i = 0; i < 320; i++) x[i] = (int16_t)(sin(M_PI * 440 * (2. * sample + i) / 8000) * (sample % 8000 < 800 ? 16000 : 4000) + sin(M_PI * 6000 * (2. * sample + i) / 8000) * 1500);
            if (wide) g722_code(&to_them, x, 160, g), sample += 160;
            else for (int i = 0; i < 160; i++, sample++) g[i] = mu_law((int)(sin(2 * M_PI * 440 * sample / 8000) * (sample % 8000 < 800 ? 16000 : 4000)));
            rtc_sound(r, g, sizeof g, sample - 160, t), next_sound += 20;
        }
        if (on && (int32_t)(t - next_picture) >= 0) {
            uint8_t *coded;
            int coded_n;
            H264E_run_param_t run = { .encode_speed = H264E_SPEED_FASTEST, .frame_type = whole ? H264E_FRAME_TYPE_KEY : H264E_FRAME_TYPE_P, .desired_frame_bytes = bytes, .qp_min = 20, .qp_max = 45 };
            H264E_io_yuv_t yuv = { { y, u, v }, { w, w / 2, w / 2 } };
            draw(y, u, v, w, h, count++ & 0xffff, still);
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            e = H264E_encode(keep, scratch, &run, &yuv, &coded, &coded_n);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double took = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
            all += took, worst = took > worst ? took : worst;
            if (e) fprintf(stderr, "the encoder: %d\n", e);
            else whole = 0, rtc_picture(r, coded, (size_t)coded_n, t * 90, t);
            next_picture += (uint32_t)(1000 / fps);
            if ((int32_t)(t - next_picture) > 200) next_picture = t;
        }
        if (on && t - told >= 2000) {
            struct rtc_count c;
            rtc_counted(r, &c), told = t;
            fprintf(stderr, "%u pictures, %.1f ms each, at most %.1f; %u KB in %u packets, %u again, %u whole ones asked for, lost %u/256, %u ms there and back; out %d, thrown %d; heard %d, loud %.0f\n",
                    count, count ? all / count : 0, worst, c.bytes / 1000, c.packets, c.again, c.whole, c.lost, c.rtt_ms, sent, thrown, heard, sqrt(loud));
        }
    }
    rtc_free(r), rtc_host_free(host);
    return 0;
}
