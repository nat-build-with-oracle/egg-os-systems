// Plays the hardware for test/try.py: the questions that the viewer asks Linux about a monitor, keyboards, mice and the network port.
// The monitor is a file, what somebody types comes through named pipes, and small files say the rest. All of it in the current directory.
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

int __real_ioctl(int fd, unsigned long question, void *answer);

static struct fb_var_screeninfo mode;
static char fixed[8];                                          // "fixed": it has no other mode

static void on(unsigned char *bits, int n) { bits[n / 8] |= 1 << n % 8; }

static int monitor(unsigned long question, void *answer)
{
    if (!mode.xres) {                                          // "640x400x32 16": size, bits, where red is
        FILE *f = fopen("monitor", "r");
        unsigned red = 16;
        if (!f || fscanf(f, "%ux%ux%u %u %7s", &mode.xres, &mode.yres, &mode.bits_per_pixel, &red, fixed) < 3) return errno = ENODEV, -1;
        fclose(f);
        mode.xres_virtual = mode.xres, mode.yres_virtual = mode.yres;
        mode.red.offset = red;
    }
    if (question == FBIOGET_VSCREENINFO) memcpy(answer, &mode, sizeof mode);
    else if (question == FBIOPUT_VSCREENINFO && *fixed) return errno = EINVAL, -1;
    else if (question == FBIOPUT_VSCREENINFO) memcpy(&mode, answer, sizeof mode);
    else if (question == FBIOGET_FSCREENINFO) {
        struct fb_fix_screeninfo *fix = answer;
        memset(fix, 0, sizeof *fix);
        fix->line_length = mode.xres * mode.bits_per_pixel / 8 + 64;                   // rows need not follow each other at once
    }
    return 0;
}

static int device(const char *name, unsigned long question, unsigned char *answer)     // event0: keyboard, 1: tablet, 2: mouse, 3: touch screen
{
    const int size = _IOC_SIZE(question), n = _IOC_NR(question), what = strstr(name, "/event")[6] - '0';
    if (question == EVIOCGRAB) return 0;
    memset(answer, 0, size);
    if (n == _IOC_NR(EVIOCGNAME(0))) return snprintf((char *)answer, size, "%s", (const char *[]){ "Keys", "Tablet", "Mouse", "Glass" }[what]);
    if (n == _IOC_NR(EVIOCGPROP(0)) && what == 3) on(answer, INPUT_PROP_DIRECT);
    if (n == _IOC_NR(EVIOCGBIT(EV_KEY, 0))) {
        if (!what) for (int k = 1; k < 127; k++) on(answer, k);
        else if (what == 3) on(answer, BTN_TOUCH);
        else on(answer, BTN_LEFT), on(answer, BTN_RIGHT), on(answer, BTN_MIDDLE);
    } else if (n == _IOC_NR(EVIOCGBIT(EV_ABS, 0)) && what % 2) {
        on(answer, ABS_X), on(answer, ABS_Y);
    } else if (n == _IOC_NR(EVIOCGBIT(EV_REL, 0)) && what == 2) {
        on(answer, REL_X), on(answer, REL_Y), on(answer, REL_WHEEL);
    } else if (n == _IOC_NR(EVIOCGABS(ABS_X)) && what == 3) {  // one place for each pixel of a monitor with 400x640
        ((struct input_absinfo *)answer)->maximum = 399;
    } else if (n == _IOC_NR(EVIOCGABS(ABS_Y)) && what == 3) {
        ((struct input_absinfo *)answer)->maximum = 639;
    } else if (n == _IOC_NR(EVIOCGABS(ABS_X)) || n == _IOC_NR(EVIOCGABS(ABS_Y))) {
        ((struct input_absinfo *)answer)->minimum = 100;
        ((struct input_absinfo *)answer)->maximum = 32867;
    } else if (n == _IOC_NR(EVIOCGKEY(0)) && !what) {          // "down": the numbers of the keys that are down right now
        FILE *f = fopen("down", "r");
        for (int k; f && fscanf(f, "%d", &k) == 1;) on(answer, k);
        if (f) fclose(f);
    }
    return 0;
}

static int port(unsigned long question, struct ifreq *r)       // "port": gone, off, out, or the address
{
    char how[32] = "gone";
    FILE *f = fopen("port", "r");
    if (f && fscanf(f, "%31s", how) != 1) strcpy(how, "gone");
    if (f) fclose(f);
    if (!strcmp(how, "gone")) return errno = ENODEV, -1;
    const int off = !strcmp(how, "off"), out = !strcmp(how, "out");
    if (question == SIOCGIFFLAGS) r->ifr_flags = off ? 0 : out ? IFF_UP : IFF_UP | IFF_RUNNING;
    if (question != SIOCGIFADDR) return 0;
    if (off || out) return errno = EADDRNOTAVAIL, -1;
    inet_pton(AF_INET, how, &((struct sockaddr_in *)&r->ifr_addr)->sin_addr);
    return 0;
}

int __wrap_ioctl(int fd, unsigned long question, ...)
{
    va_list a;
    va_start(a, question);
    void *answer = va_arg(a, void *);
    va_end(a);
    char link[64], name[200] = "";
    question &= 0xffffffff;
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    if (readlink(link, name, sizeof name - 1) < 0) return -1;
    if (question == KDSETMODE || question == KDSKBMODE) return 0;                      // never the console of this computer
    if (question == SIOCGIFFLAGS || question == SIOCGIFADDR) return port(question, answer);
    if (strstr(name, "/screen")) return monitor(question, answer);
    if (strstr(name, "/event")) return device(name, question, answer);
    return __real_ioctl(fd, question, answer);
}
