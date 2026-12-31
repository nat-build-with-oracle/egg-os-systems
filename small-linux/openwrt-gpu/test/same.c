// Does orb.frag draw what flow-exact.h says? Without a monitor, with whatever renderer this computer has.  same FILE.frag OUT.ppm
// Silent, with a voice, with the flames and with a peak. The exact formula knows no smaller orb: a fifth smaller is the same as one for a picture that is a fifth smaller
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdbool.h>
#include <stdlib.h>
static float bars_reach;                                       // the formula has 0.20 there; ./build same puts this in its place, in a copy
#include "flow-exact-reach.h"
#include "../src/shader.h"
enum { W = 640, H = 360 };
static unsigned char got[H][W][4];

static uint32_t grey(uint32_t p) { return (((p >> 16 & 255) * 77 + (p >> 8 & 255) * 150 + (p & 255) * 29) >> 9) * 0x10101; }        // as hat/orb.c of claw-linux
static int apart(uint32_t e, const unsigned char *g) { int most = 0; for (int b = 0; b < 3; b++) { const int by = abs((int)(e >> (16 - 8 * b) & 255) - g[b]); if (by > most) most = by; } return most; }
// The end of a bar is a hard edge, and the swirl has sharp folds: there a hundredth of a pixel decides about the colour. So: is it right a fifth of a pixel further, at most?
static bool beside(const struct flow_look *k, int w, int h, int x, int y, const unsigned char *g, bool is_grey)
{
    for (int q = 0; q < 25; q++) {
        const uint32_t e = flow_exact_colour(k, w * 10, h * 10, x * 10 + 3 + q % 5, y * 10 + 3 + q / 5);
        if (apart(is_grey ? grey(e) : e, g) <= 12) return true;
    }
    return false;
}
int main(int n, char **a)
{
    static char text[32768]; const char *t = text;
    FILE *f = n > 2 ? fopen(a[1], "r") : NULL;
    if (!f || !fread(text, 1, sizeof text - 1, f)) return 2;
    fclose(f);
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLConfig c; EGLint k = 0;
    if (!eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) return printf("BAD  no EGL %x\n", eglGetError()), 1;
    eglChooseConfig(d, (EGLint[]){ EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE }, &c, 1, &k);
    if (!k) return printf("BAD  no format\n"), 1;
    EGLSurface s = eglCreatePbufferSurface(d, c, (EGLint[]){ EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE });
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, (EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE });
    if (!eglMakeCurrent(d, s, s, x)) return printf("BAD  no context %x\n", eglGetError()), 1;
    printf("     drawn by %s\n", (const char *)glGetString(GL_RENDERER));
    struct orb o = { 0 };
    if (!orb_new(&o, t) || !orb_warm(&o, 0, W, H) || glGetError()) return printf("BAD  the shader\n"), 1;
    static unsigned char none[256], talks[256];
    for (int i = 0; i < 256; i++) talks[i] = (unsigned char)(255 * fabsf(sinf((float)(i * i) / 900)) * (1 - (float)i / 300));
    static const struct { const char *what; struct flow_look look; bool talks; float shorter, smaller; bool grey; } see[] = {
        { "silent", { .time = 0 }, false, 0, 0, false }, { "silent", { .time = 3.7f }, false, 0, 0, false }, { "silent", { .time = 61 }, false, 0, 0, false }, { "silent", { .time = 1234.5f }, false, 0, 0, false },
        { "somebody speaks", { .time = 3.7f, .level = .5f, .bass = .3f, .voice = .8f }, true, 0, 0, false }, { "loud, shorter bars", { .time = 61, .level = .9f, .bass = 1, .voice = 1, .peak = 1 }, true, .2f / .9f, 0, false },
        { "flames begin", { .time = 61, .power = .3f }, false, .2f / .9f, 0, false }, { "flames", { .time = 3.7f, .power = 1 }, false, .2f / .9f, .2f, false }, { "flames, and somebody speaks", { .time = 1234.5f, .power = .8f, .level = .5f, .voice = .6f }, true, .2f / .9f, .2f, false },
        { "grey", { .time = 61 }, false, .2f / .9f, 0, true },
    };
    int bad = 0;
    for (size_t i = 0; i < sizeof see / sizeof *see; i++) {
        struct flow_look look = see[i].look; const float at = look.time;
        look.spectrum = see[i].talks ? talks : none, bars_reach = 0.20f * (1 - 0.9f * see[i].shorter);
        const struct orb_look l = { at, look.level, look.peak, look.bass, look.voice, look.power, see[i].smaller, bars_reach, look.spectrum, see[i].grey };
        if (!orb_draw(&o, 0, W, H, &l)) return printf("BAD  the first pass\n"), 1;
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, got);
        double sum = 0; int most = 0, far = 0, moved = 0, wrong_ones = 0; const int w = (int)(W * (1 - see[i].smaller) + .5f), h = (int)(H * (1 - see[i].smaller) + .5f);
        for (int y = 0; y < H; y++) for (int z = 0; z < W; z++) {
            const int ex = z - (W - w) / 2, ey = y - (H - h) / 2; uint32_t e = flow_exact_colour(&look, w, h, ex, ey);
            if (see[i].grey) e = grey(e);
            if (apart(e, got[H - 1 - y][z]) > 12) { if (beside(&look, w, h, ex, ey, got[H - 1 - y][z], see[i].grey)) moved++; else wrong_ones++; }
            for (int b = 0; b < 3; b++) { const int by = abs((int)(e >> (16 - 8 * b) & 255) - got[H - 1 - y][z][b]); sum += by, far += by > 3; if (by > most) most = by; }
        }
        const double mean = sum / (W * H * 3);
        const bool silent = !see[i].talks && look.power <= 0;                                 // no bars and no flames: then none may be moved
        const int wrong = mean > 0.5 || wrong_ones || moved > (silent ? 0 : 60) || glGetError();
        bad += wrong;
        printf("%s %s, after %.1f s: %.3f of 255 apart on average, %d at most, %d colours by more than 3; %d pixels are right only up to 0.2 of a pixel beside, %d nowhere\n", wrong ? "BAD " : "ok  ", see[i].what, at, mean, most, far, moved, wrong_ones);
    }
    if ((f = fopen(a[2], "w"))) { fprintf(f, "P6 %d %d 255\n", W, H); for (int y = H; y--;) for (int z = 0; z < W; z++) fwrite(got[y][z], 1, 3, f); fclose(f); }
    return bad != 0;
}
