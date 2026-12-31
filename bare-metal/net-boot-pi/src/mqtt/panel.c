/* What is to be seen and pressed of the system "mqtt": the chick with the word from /tmp/panel, and the button of the ReSpeaker 2-Mics HAT (GPIO 17 to ground).
 * Each press goes to the broker of this Pi as "button". Held for three seconds, or if somebody makes the file /tmp/restart: the Pi starts again */
#include </template/src/egg.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/reboot.h>
#include <time.h>
#include <unistd.h>

enum { BUTTON = 17, SURE = 20, HOLD = 3000, TICK = 5, MARK = 0x61000 };   /* the pin; ms: a contact bounces; ms; ms; the loader's note about who was started */

static struct fb_var_screeninfo v;
static struct fb_fix_screeninfo f;
static uint8_t *screen;
static uint32_t *picture;
static FILE *broker;

static void rest(long ms) { nanosleep(&(struct timespec){ms / 1000, ms % 1000 * 1000000}, NULL); }
static long now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static uint32_t channel(uint32_t value, struct fb_bitfield to) { return value >> (8 - to.length) << to.offset; }

static void draw(int stage, const char *word)
{
    static char last[64];
    char all[64];
    snprintf(all, sizeof all, "%d %s", stage, word);
    if (!strcmp(all, last)) return;
    strcpy(last, all);
    printf("panel: %s\n", all);
    fflush(stdout);
    if (!screen) return;
    egg_draw(picture, (int)v.xres, (int)v.yres, stage, word);
    for (uint32_t y = 0; y < v.yres; y++) {
        uint32_t *line = (uint32_t *)(void *)(screen + (size_t)(y + v.yoffset) * f.line_length) + v.xoffset;
        for (uint32_t x = 0; x < v.xres; x++) {
            uint32_t p = picture[(size_t)y * v.xres + x];
            line[x] = channel(p >> 16 & 255, v.red) | channel(p >> 8 & 255, v.green) | channel(p & 255, v.blue);
        }
    }
}

static void get_screen(void)                                   /* without a monitor the button works, too */
{
    int fd = -1;
    for (int i = 0; i < 100 && (fd = open("/dev/fb0", O_RDWR | O_CLOEXEC)) < 0; i++) rest(50);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 32) return;
    void *at = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    picture = malloc((size_t)v.xres * v.yres * 4);
    if (at != MAP_FAILED && picture) screen = at;
}

static int get_button(void)
{
    int chip = -1;
    for (int i = 0; i < 100 && (chip = open("/dev/gpiochip0", O_RDWR | O_CLOEXEC)) < 0; i++) rest(50);
    struct gpio_v2_line_request r = { .offsets = { BUTTON }, .num_lines = 1, .consumer = "button" };
    r.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
    if (chip < 0 || ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &r) < 0) {
        printf("panel: no button: %s\n", strerror(errno));
        return -1;
    }
    return r.fd;
}

static bool pressed(int fd)
{
    struct gpio_v2_line_values l = { .mask = 1 };
    return fd >= 0 && !ioctl(fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &l) && !(l.bits & 1);
}

static void tell(const char *what, unsigned count)             /* a line to mosquitto_pub, which stays. Is it gone, then a new one */
{
    for (int i = 0; i < 2; i++) {
        if (!broker) broker = popen("exec mosquitto_pub -h 127.0.0.1 -t button -l 2> /dev/null", "w");
        if (broker && fprintf(broker, "%s %u\n", what, count) > 0 && !fflush(broker)) return;
        if (broker) pclose(broker);
        broker = NULL;
    }
}

static void restart(void)
{
    draw(1, "RESTART");
    int fd = open("/dev/mem", O_RDWR | O_SYNC);                /* the loader shall not take this start for a failure. The tree keeps Linux away from that page */
    void *at = fd < 0 ? MAP_FAILED : mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, MARK);
    if (at != MAP_FAILED) for (int i = 0; i < 16; i++) ((volatile uint32_t *)at)[i] = 0;
    else printf("panel: the loader's note stays: %s\n", strerror(errno));
    fflush(stdout);
    rest(700);                                                 /* time to read it, and for the message to get out */
    reboot(RB_AUTOBOOT);
    for (;;) pause();
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    unlink("/tmp/restart");
    get_screen();
    const int button = get_button();
    char word[32] = "STARTING", count_word[32] = "";
    unsigned count = 0;
    bool down = false;
    long since = 0, other = 0, look = 0;
    for (;; rest(TICK)) {
        const long t = now();
        if (pressed(button) == down) other = 0;
        else if (!other) other = t;
        else if (t - other >= SURE) {
            down = !down, since = t, other = 0;
            if (down) count++;
            tell(down ? "down" : "up", count);
            snprintf(count_word, sizeof count_word, "PRESSED_%u", count);
        }
        if (down && t - since >= HOLD) { tell("restart", count); restart(); }
        if (t >= look) {
            look = t + 200;
            FILE *w = fopen("/tmp/panel", "r");
            if (w) { if (fscanf(w, "%31s", word) != 1) strcpy(word, "STARTING"); fclose(w); }
            if (!access("/tmp/restart", F_OK)) restart();
        }
        if (down && t - since >= 1000) {
            char left[32];
            snprintf(left, sizeof left, "RESTART_IN_%ld", (HOLD - (t - since) + 999) / 1000);
            draw(2, left);
        } else if (down || (count && t - since < 1500)) draw(down ? 2 : 0, count_word);
        else draw(word[0] >= '0' && word[0] <= '9' ? 2 : 0, word);         /* an address: it is in the network */
    }
}
