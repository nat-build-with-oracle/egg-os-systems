// Does the orb of chip.h get along with somebody who draws into /dev/fb0? In a computer with the kernel's virtual graphics card (test/virtual.sh), which can tell a sum over what the
// monitor gets. Each arrangement is shown twice: once by the layers, once as plain pixels in fb0, put together here. The two sums have to be the same.
//   hand SHADER          hand SHADER die: is killed while the orb fills the monitor
#include <linux/fb.h>
#include <linux/kd.h>
#include <math.h>
#include <signal.h>
#include <sys/ioctl.h>
#include "../src/chip.h"

static int bad;
static void tell(bool good, const char *what) { printf("%s %s\n", good ? "ok  " : "BAD ", what), bad += !good; }

#define CRC "/sys/kernel/debug/dri/0/crtc-0/crc/"
static unsigned long sum(void)                                 // of a whole picture that stands still
{
    int c = open(CRC "control", O_WRONLY); if (c < 0 || write(c, "auto", 4) != 4) return 0;
    close(c);
    char line[200]; unsigned long is = 0; const int f = open(CRC "data", O_RDONLY);
    for (int i = 0; f >= 0 && i < 4; i++) { const ssize_t n = read(f, line, sizeof line - 1); if (n > 0) line[n] = 0, is = strtoul(strrchr(line, ' ') ? strrchr(line, ' ') : "0", NULL, 16); }
    if (f >= 0) close(f);
    return is;
}

int main(int n, char **a)
{
    static char text[32768]; FILE *t = fopen(a[1], "r"); if (n < 2 || !t || !fread(text, 1, sizeof text - 1, t)) return 2;
    fclose(t), setvbuf(stdout, NULL, _IOLBF, 0);
    const int fb = open("/dev/fb0", O_RDWR), tty = open("/dev/tty1", O_RDWR);
    struct fb_var_screeninfo v; struct fb_fix_screeninfo x;
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &x) || ioctl(tty, KDSETMODE, KD_GRAPHICS)) return perror("fb0"), 2;
    const int W = (int)v.xres, H = (int)v.yres, sw = 248, sh = 248;
    uint32_t *page = mmap(NULL, x.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    const int row = (int)x.line_length / 4;
    uint32_t *mine = malloc((size_t)W * H * 4), *orb = malloc((size_t)W * H * 4);
    if (page == MAP_FAILED || !mine || !orb) return perror("memory"), 2;
#define PAGE(to, r, more) for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) (to)[j * (r) + i] = ((uint32_t)(i * 7 + j * 13 + (more)) * 2654435761u >> 8) & 0xffffff
    PAGE(page, row, 0); PAGE(mine, W, 0); usleep(200000);
    const unsigned long alone = sum();

    struct chip k; static unsigned char spectrum[256];
    for (int i = 0; i < 256; i++) spectrum[i] = (unsigned char)(200 * fabsf(sinf((float)i / 9)));
    if (!chip_open(&k, text, sw, sh, W, H, W, H)) return printf("BAD  chip_open: %s\n", k.why), 1;
    printf("     drawn by %s, %.1f ms for flames\n", chip_name(), k.flames), k.slow = true;                // so that both large ones have their turn
    static const struct { const char *what; bool full, top, grey; int x, y; float power; } see[] = {
        { "the orb beside the terminal", false, false, false, 20, 30, 0 }, { "at another place, with flames", false, false, false, 700, 400, 1 }, { "the arrow over it", false, true, false, 700, 400, 0 },
        { "over the whole monitor, with letters", true, true, false, 0, 0, .5f }, { "without letters", true, false, false, 0, 0, 0 }, { "flames begin while it is large", true, false, false, 0, 0, .1f }, { "and end", true, false, false, 0, 0, 0 }, { "grey, beside the terminal again", false, false, true, 20, 30, 0 },
    };
    for (size_t s = 0; s < sizeof see / sizeof *see; s++) {
        const struct orb_look l = { .time = 3.7f, .level = .5f, .bass = .3f, .voice = .8f, .power = see[s].power, .smaller = .2f * see[s].power, .reach = .16f, .spectrum = spectrum, .grey = see[s].grey };
        const int w = see[s].full ? W : sw, h = see[s].full ? H : sh;
        PAGE(page, row, (int)s); PAGE(mine, W, (int)s);        // the terminal goes on meanwhile
        if (see[s].top) { uint32_t *ink = chip_top(&k); for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) ink[j * (int)(k.pitch / 4) + i] = (i / 16 + j / 16) % 3 ? 0 : 0xffffd042; }
        bool good = true;
        for (int again = 0; again < 5; again++) {              // more often than there are buffers
            chip_draw(&k, see[s].full, &l); if (again == 4) glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, orb);
            good = good && chip_show(&k, see[s].full, see[s].x, see[s].y, see[s].top);
        }
        if (!good) { tell(false, see[s].what), printf("     %s (%s)\n", k.why, strerror(errno)); continue; }
        const unsigned long layers = sum(); char all[200];
        if (n > 2 && see[s].full) kill(getpid(), SIGKILL);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
            const uint32_t p = orb[(h - 1 - j) * w + i]; const int X = see[s].x + i, Y = see[s].y + j;
            mine[Y * W + X] = see[s].top && !((X / 16 + Y / 16) % 3) ? 0xffd042 : (p & 255) << 16 | (p & 0xff00) | (p >> 16 & 255);
        }
        drmModeAtomicReq *r = drmModeAtomicAlloc();            // the layers away, and the same out of fb0
        for (int j = 0; j < H; j++) memcpy(page + j * row, mine + j * W, (size_t)W * 4);
        good = chip_layer(&k, r, &k.bottom, k.fb0, 0, 0, W, H, 0, 0, W, H) && chip_layer(&k, r, &k.orb, 0, 0, 0, 0, 0, 0, 0, 0, 0) && chip_layer(&k, r, &k.top, 0, 0, 0, 0, 0, 0, 0, 0, 0) && !drmModeAtomicCommit(k.card, r, 0, NULL);
        drmModeAtomicFree(r), k.begun = false, usleep(200000);
        const unsigned long plain = sum();
        snprintf(all, sizeof all, "%s: %08lx, as pixels %08lx", see[s].what, layers, plain), tell(good && layers && layers == plain, all);
    }
    PAGE(page, row, 0); chip_close(&k), usleep(300000);
    const unsigned long after = sum(); char all[200];
    snprintf(all, sizeof all, "the page of the terminal is back as it was: %08lx, before %08lx", after, alone), tell(alone && after == alone, all);
    printf("%d BAD\n", bad);
    return bad != 0;
}
