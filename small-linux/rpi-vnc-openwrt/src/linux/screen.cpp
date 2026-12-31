// The monitor: the frame buffer that Linux gets from the firmware. We draw into ordinary memory, where reading is fast and nobody sees
// half of a picture, and copy from there what has changed.
#include "linux.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

struct canvas screen;
int screen_turned;
static struct fb_var_screeninfo mode;
static uint8_t *shown;                                         // the memory that the monitor shows
static size_t pitch;                                           // bytes from one of its rows to the next

static void quiet_console(void)                                // no text over the picture, and what somebody types is not for the console
{
    const int tty = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (tty < 0) return;
    ioctl(tty, KDSKBMODE, K_OFF);
    ioctl(tty, KDSETMODE, KD_GRAPHICS);                        // stays so when the file is closed
    close(tty);
}

static int frame_buffer(void)                                  // that of a Touch Display 2 comes when Linux has found all of its parts
{
    const char *other = getenv("CATLAB_SCREEN"), *name = other ? other : "/dev/fb0";
    for (int tries = 0;; tries++) {
        const int fb = open(name, O_RDWR | O_CLOEXEC);
        if (fb >= 0 || tries == 200 || access("/sys/class/graphics", F_OK)) return fb;
        char at[16];
        unsigned major, minor;
        if (!other && read_file("/sys/class/graphics/fb0/dev", at, sizeof at) && sscanf(at, "%u:%u", &major, &minor) == 2)
            mknod(name, S_IFCHR | 0600, makedev(major, minor));
        usleep(50000);
    }
}

static bool ask(int fb, int w, int h)                          // for a picture of this size
{
    struct fb_var_screeninfo wanted = mode;
    wanted.xres = wanted.xres_virtual = w;
    wanted.yres = wanted.yres_virtual = h;
    wanted.xoffset = wanted.yoffset = 0;
    wanted.bits_per_pixel = 32;
    wanted.activate = FB_ACTIVATE_NOW;
    return !ioctl(fb, FBIOPUT_VSCREENINFO, &wanted) && !ioctl(fb, FBIOGET_VSCREENINFO, &mode) && (int)mode.xres == w && (int)mode.yres == h;
}

bool screen_open(int w, int h, int rotate)
{
    const int fb = frame_buffer();
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &mode)) {
        say("monitor: there is none: %s", strerror(errno));
        if (fb >= 0) close(fb);
        return false;
    }
    quiet_console();
    if (!w || !h) {                                            // the size of what the monitor gets now
        w = mode.xres, h = mode.yres;
        turn_fit(&w, &h);                                      // the firmware makes it larger again
    }
    if ((w != (int)mode.xres || h != (int)mode.yres || mode.bits_per_pixel != 32 || mode.xres_virtual != mode.xres) && !ask(fb, w, h))
        say("monitor: %dx%d does not work", w, h);
    struct fb_fix_screeninfo memory;
    mode.xoffset = mode.yoffset = 0;                           // the console may have scrolled the picture away
    ioctl(fb, FBIOPAN_DISPLAY, &mode);
    if (ioctl(fb, FBIOGET_FSCREENINFO, &memory) || ioctl(fb, FBIOGET_VSCREENINFO, &mode)) return close(fb), false;
    if (mode.bits_per_pixel != 32 && mode.bits_per_pixel != 16) {
        say("monitor: %u bits a pixel; this program knows 16 and 32", mode.bits_per_pixel);
        return close(fb), false;
    }
    pitch = memory.line_length;
    shown = (uint8_t *)mmap(NULL, pitch * mode.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    close(fb);
    if (shown == MAP_FAILED) return false;
    w = mode.xres, h = mode.yres;
    screen_turned = rotate < 0 ? (h > w) * 90 : rotate;
    const bool side = screen_turned % 180;
    if (!screen.px) screen = { (uint32_t *)calloc((size_t)w * h, 4), side ? h : w, side ? w : h };
    return screen.px;
}

void screen_show(struct rect r)
{
    if (r.w < 1 || r.h < 1) return;
    const bool red_first = mode.red.offset == 0;               // in the lowest byte
    r = turn_rect(r, screen_turned, screen.w, screen.h);
    uint32_t turned[r.w];
    for (int y = r.y; y < r.y + r.h; y++) {
        int step;
        const uint32_t *__restrict from = turn_row(&screen, screen_turned, r.x, y, &step);
        uint8_t *row = shown + y * pitch;
        if (step != 1) {
            for (int x = 0; x < r.w; x++) turned[x] = from[x * step];
            from = turned;
        }
        if (mode.bits_per_pixel == 16) {
            uint16_t *__restrict to = (uint16_t *)row + r.x;
            for (int x = 0; x < r.w; x++) to[x] = (from[x] >> 8 & 0xf800) | (from[x] >> 5 & 0x7e0) | (from[x] >> 3 & 0x1f);
        } else if (red_first) {
            uint32_t *__restrict to = (uint32_t *)row + r.x;
            for (int x = 0; x < r.w; x++) to[x] = 0xff000000 | (from[x] & 0xff) << 16 | (from[x] & 0xff00) | (from[x] >> 16 & 0xff);
        } else {
            uint32_t *__restrict to = (uint32_t *)row + r.x;
            for (int x = 0; x < r.w; x++) to[x] = 0xff000000 | from[x];
        }
    }
}
