// glow: the graphics chip draws, straight onto the monitor. No X, no Wayland, no other library than EGL, GBM, GLES 2 and DRM.
//
//   glow cube [SECONDS]            a cube that turns: does the chip work at all?
//   glow FILE.frag [SECONDS [LINES]]    a shader. It gets "time" (s) and "size" (pixels). One that asks for a "spectrum", as orb.frag, is shown silent, with a
//                                  voice, in flames, with both, and grey, ten seconds each, over and over: how long does the chip need for each?
//                                  With LINES it is drawn that high, and the chip makes it as large as the monitor: fewer pixels, less work
//   glow FILE.frag SECONDS LINES WORDS  the same, but the way to the monitor makes it larger (layers.h), and over it lies WORDS: a file with a picture as large as the monitor
//
// It says who draws ("VC4 V3D 2.1" on a Pi 3: the chip; "llvmpipe" or "softpipe": the processor), then once in five seconds how many pictures there were,
// how long the longest one took, how long the chip itself needs for one, how much of one processor core it takes, and how hot the Pi is. Ends after SECONDS, or with SIGTERM; the console comes back.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <errno.h>
#include <fcntl.h>
#include <gbm.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include "layers.h"
#include "../../claw-linux/src/power.h"
#include "shader.h"

static volatile sig_atomic_t over;
static void ends(int s) { (void)s; over = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static int fail(const char *what) { fprintf(stderr, "glow: %s (%s, EGL %x)\n", what, strerror(errno), eglGetError()); return 1; }

// ---- the monitor

static int card = -1;
static uint32_t connector, crtc;
static drmModeModeInfo mode;
static drmModeCrtc *before;

static bool monitor(void)                                      // the first card with something plugged in
{
    for (int i = 0; i < 4; i++) {
        char name[32];
        snprintf(name, sizeof name, "/dev/dri/card%d", i);
        if ((card = open(name, O_RDWR | O_CLOEXEC)) < 0) continue;
        drmModeRes *r = drmModeGetResources(card);
        for (int c = 0; r && c < r->count_connectors; c++) {
            drmModeConnector *k = drmModeGetConnector(card, r->connectors[c]);
            if (k && k->connection == DRM_MODE_CONNECTED && k->count_modes) {
                int best = 0;                                  // 1280x720 with 60 a second, as in claw-pi; else what the monitor likes best
                for (int m = 0; m < k->count_modes; m++) if (k->modes[m].type & DRM_MODE_TYPE_PREFERRED) { best = m; break; }
                for (int m = 0; m < k->count_modes; m++) if (k->modes[m].hdisplay == 1280 && k->modes[m].vdisplay == 720 && k->modes[m].vrefresh == 60) { best = m; break; }
                mode = k->modes[best], connector = k->connector_id;
                for (int e = 0; e < k->count_encoders && !crtc; e++) {
                    drmModeEncoder *n = drmModeGetEncoder(card, k->encoders[e]);
                    for (int x = 0; n && x < r->count_crtcs && !crtc; x++) if (n->possible_crtcs & 1u << x) crtc = r->crtcs[x];
                    drmModeFreeEncoder(n);
                }
                printf("glow: %s, %dx%d, %d a second\n", name, mode.hdisplay, mode.vdisplay, mode.vrefresh);
                return crtc != 0;
            }
            drmModeFreeConnector(k);
        }
        close(card), card = -1;
    }
    return false;
}

static void gone(struct gbm_bo *bo, void *id) { (void)bo; drmModeRmFB(card, (uint32_t)(uintptr_t)id); }
static uint32_t frame_of(struct gbm_bo *bo)
{
    uint32_t id = (uint32_t)(uintptr_t)gbm_bo_get_user_data(bo);
    if (id) return id;
    const uint32_t handle[4] = { gbm_bo_get_handle(bo).u32 }, pitch[4] = { gbm_bo_get_stride(bo) }, offset[4] = { 0 };
    if (drmModeAddFB2(card, gbm_bo_get_width(bo), gbm_bo_get_height(bo), GBM_FORMAT_XRGB8888, handle, pitch, offset, &id, 0)) return 0;
    gbm_bo_set_user_data(bo, (void *)(uintptr_t)id, gone);
    return id;
}
static void flipped(int fd, unsigned n, unsigned s, unsigned us, void *waits) { (void)fd, (void)n, (void)s, (void)us; *(bool *)waits = false; }

// ---- what is drawn

static const char *const CUBE_V = "attribute vec3 at; attribute vec3 ink; uniform mat4 turn; varying vec3 colour; void main() { colour = ink; gl_Position = turn * vec4(at, 1.0); }";
static const char *const CUBE_F = "precision mediump float; varying vec3 colour; void main() { gl_FragColor = vec4(colour, 1.0); }";
static float corner[36][6];
static void cube(void)
{
    static const float ink[6][3] = { { .96f, .76f, .25f }, { .31f, .55f, .93f }, { .55f, .85f, .55f }, { .93f, .42f, .42f }, { .70f, .52f, .92f }, { .92f, .92f, .92f } };
    static const int two[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int side = 0; side < 6; side++) for (int i = 0; i < 6; i++) {
        const int axis = side / 2, out = side & 1 ? 1 : -1;
        float *c = corner[side * 6 + i];
        c[axis] = (float)out, c[(axis + 1) % 3] = (float)(two[i][0] * out), c[(axis + 2) % 3] = (float)two[i][1];        // the same way round on each side
        memcpy(c + 3, ink[side], sizeof ink[side]);
    }
}
static void turned(float m[16], float t, float wide)           // two turns, 5 away, with perspective
{
    const float a = t * .9f, b = t * .6f, ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b), f = 2.2f, near = 1, far = 20;
    const float r[3][3] = { { ca, 0, sa }, { sa * sb, cb, -ca * sb }, { -sa * cb, sb, ca * cb } };
    for (int col = 0; col < 3; col++) {
        m[col * 4] = r[0][col] * f / wide, m[col * 4 + 1] = r[1][col] * f;
        m[col * 4 + 2] = r[2][col] * (far + near) / (near - far), m[col * 4 + 3] = -r[2][col];
    }
    m[12] = m[13] = 0, m[14] = -5 * (far + near) / (near - far) + 2 * far * near / (near - far), m[15] = 5;
}

static int degrees(void)
{
    int t = 0; FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (f) { if (fscanf(f, "%d", &t) != 1) t = 0; fclose(f); }
    return t / 1000;
}
static double worked(void) { struct rusage u; getrusage(RUSAGE_SELF, &u); return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6; }

int main(int n, char **a)
{
    if (n < 2) return fprintf(stderr, "glow cube|FILE.frag [SECONDS [LINES [WORDS]]]\n"), 2;
    const bool is_cube = !strcmp(a[1], "cube");
    const double most = n > 2 ? atof(a[2]) : 0;
    static char text[32768];
    if (!is_cube) {
        FILE *f = fopen(a[1], "r");
        if (!f || !fread(text, 1, sizeof text - 1, f)) return fail(a[1]);
        fclose(f);
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGTERM, ends), signal(SIGINT, ends);
    if (!monitor()) return fail("no monitor at any /dev/dri/card");
    before = drmModeGetCrtc(card, crtc);

    const int lines = !is_cube && n > 3 ? atoi(a[3]) : 0;
    if (lines < 0 || lines > mode.vdisplay) return fprintf(stderr, "glow: LINES: 1 to %d\n", mode.vdisplay), 2;
    const int high = lines ? lines : mode.vdisplay, wide = lines ? (lines * mode.hdisplay / mode.vdisplay + 1) & ~1 : mode.hdisplay;
    const bool layered = lines && n > 4, small = !layered && high < mode.vdisplay;                   // small: the chip makes it larger
    struct layer bottom = { 0 }, top = { 0 };
    uint32_t words = 0;
    if (layered) {
        if (!layers_find(card, crtc, &bottom, &top)) return fail("no two layers");
        uint32_t row = 0, *at = letters(card, mode.hdisplay, mode.vdisplay, &row, &words);
        FILE *f = fopen(a[4], "r");
        if (!at || !f) return fail("the layer with the words");
        const double from = now();
        for (int y = 0; y < mode.vdisplay; y++) if (fread((char *)at + (size_t)y * row, 4, mode.hdisplay, f) != mode.hdisplay) return fail("WORDS is too short");
        fclose(f);
        printf("glow: two layers, %u and %u; the words written in %.1f ms\n", bottom.id, top.id, (now() - from) * 1000);
    }

    struct gbm_device *gbm = gbm_create_device(card);
    struct gbm_surface *surface = gbm ? gbm_surface_create(gbm, layered ? wide : mode.hdisplay, layered ? high : mode.vdisplay, GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING) : NULL;
    if (!surface) return fail("GBM");
    const EGLDisplay d = eglGetDisplay((EGLNativeDisplayType)gbm);
    if (!eglInitialize(d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) return fail("EGL");
    const EGLint want[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, is_cube ? 16 : 0, EGL_NONE };
    EGLConfig all[64], config = NULL;
    EGLint count = 0;
    eglChooseConfig(d, want, all, 64, &count);
    for (int i = 0; i < count && !config; i++) { EGLint id; if (eglGetConfigAttrib(d, all[i], EGL_NATIVE_VISUAL_ID, &id) && (uint32_t)id == GBM_FORMAT_XRGB8888) config = all[i]; }
    if (!config) return fail("no format of the chip fits the monitor");
    const EGLContext c = eglCreateContext(d, config, EGL_NO_CONTEXT, (const EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE });
    const EGLSurface s = eglCreateWindowSurface(d, config, (EGLNativeWindowType)surface, NULL);
    if (c == EGL_NO_CONTEXT || s == EGL_NO_SURFACE || !eglMakeCurrent(d, s, s, c)) return fail("no context");
    printf("glow: drawn by %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));

    const bool acts = !is_cube && strstr(text, "uniform sampler2D spectrum");
    const double before_ = now();
    struct orb orb = { 0 };
    if (acts && (!orb_new(&orb, text) || !orb_warm(&orb, 0, 480, 270))) return 1;
    if (acts) printf("glow: the programs for the chip after %.1f s\n", now() - before_);
    const GLuint p = is_cube ? program(CUBE_V, CUBE_F) : acts ? orb.top[0] : program_of(text);
    if (!p) return 1;
    // what is drawn small, and then made larger
    GLuint larger = 0, sheet = 0, onto = 0;
    if (small) {
        larger = program("attribute vec3 at; varying vec2 place; void main() { place = at.xy * 0.5 + 0.5; gl_Position = vec4(at, 1.0); }",
                         "precision mediump float; uniform sampler2D sheet; varying highp vec2 place; void main() { gl_FragColor = texture2D(sheet, place); }");
        if (!larger) return 1;
        glGenTextures(1, &sheet), glBindTexture(GL_TEXTURE_2D, sheet), glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, wide, high, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &onto), glBindFramebuffer(GL_FRAMEBUFFER, onto), glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sheet, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return fail("the chip does not draw into a texture");
    }
    if (!is_cube) printf("glow: %s, %dx%d pixels\n", a[1], wide, high);
    glUseProgram(p);
    static const float whole[4][3] = { { -1, -1, 0 }, { 1, -1, 0 }, { -1, 1, 0 }, { 1, 1, 0 } };
    cube(), grid();
    if (is_cube) glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof corner[0], corner), glEnableVertexAttribArray(0), glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof corner[0], corner[0] + 3), glEnableVertexAttribArray(1), glEnable(GL_DEPTH_TEST);
    const GLint turn = glGetUniformLocation(p, "turn"), time_ = glGetUniformLocation(p, "time"), size = glGetUniformLocation(p, "size");
    // As loud as in test/same.c. A real voice moves; for the time that the chip needs that makes no difference
    static const struct { const char *name; int kind; float level, bass, voice, peak, power, smaller; } act[] = {
        { "silent", 0, 0, 0, 0, 0, 0, 0 }, { "a voice", 0, .5f, .3f, .8f, .5f, 0, 0 }, { "flames", 1, 0, 0, 0, 0, 1, .2f }, { "flames and a voice", 1, .5f, .3f, .8f, .5f, 1, .2f }, { "grey", 2, 0, 0, 0, 0, 0, 0 },
    };
    const int acts_ = (int)(sizeof act / sizeof *act);
    static unsigned char spectra[2][256];                      // [1]: a voice
    for (int i = 0; i < 256; i++) spectra[1][i] = (unsigned char)(255 * fabsf(sinf((float)(i * i) / 900)) * (1 - (float)i / 300));
    int is = 0;
    glViewport(0, 0, layered ? wide : mode.hdisplay, layered ? high : mode.vdisplay), glClearColor(.02f, .02f, .05f, 1);
    glUniform2f(size, (float)wide, (float)high);

    struct gbm_bo *shown = NULL;
    const double begun = now();
    double told = begun, last = begun, longest = 0, chip = 0, work = worked();
    int pictures = 0;
    while (!over && (most <= 0 || now() - begun < most)) {
        const double t = now() - begun;
        if (small) glBindFramebuffer(GL_FRAMEBUFFER, onto), glViewport(0, 0, wide, high), glUseProgram(p);
        glClear(GL_COLOR_BUFFER_BIT | (is_cube ? GL_DEPTH_BUFFER_BIT : 0));        // all of it is new: then the chip need not read the old picture
        if (is_cube) { float m[16]; turned(m, (float)t, (float)mode.hdisplay / mode.vdisplay); glUniformMatrix4fv(turn, 1, GL_FALSE, m); glDrawArrays(GL_TRIANGLES, 0, 36); }
        else {
            if (acts) {
                const struct orb_look l = { (float)fmod(t, 3600), act[is].level, act[is].peak, act[is].bass, act[is].voice, act[is].power, act[is].smaller, .2f * (1 - .9f * .2f / .9f), spectra[act[is].voice > 0], act[is].kind == 2 };
                if (!orb_draw(&orb, small ? onto : 0, wide, high, &l)) return fail("the first pass");
            } else glUniform1f(time_, (float)fmod(t, 3600)), draw_grid();
        }
        if (small) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0), glViewport(0, 0, mode.hdisplay, mode.vdisplay), glClear(GL_COLOR_BUFFER_BIT), glUseProgram(larger);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, whole), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        glFinish(), chip += now() - begun - t;                 // it has nothing else to do meanwhile: this is what the chip needs, also when the monitor is slower
        if (!eglSwapBuffers(d, s)) return fail("swap");
        struct gbm_bo *next = gbm_surface_lock_front_buffer(surface);
        const uint32_t id = next ? frame_of(next) : 0;
        if (!id) return fail("no room for a picture: is there too little CMA?");
        if (!shown && layered) {
            drmModeAtomicReq *r = drmModeAtomicAlloc();
            uint32_t blob = 0;
            const uint32_t c_ = DRM_MODE_OBJECT_CRTC;
            const bool good = r && !drmModeCreatePropertyBlob(card, &mode, sizeof mode, &blob) && set(card, r, connector, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", crtc) && set(card, r, crtc, c_, "MODE_ID", blob)
                && set(card, r, crtc, c_, "ACTIVE", 1) && layer_put(card, r, &bottom, crtc, id, (uint32_t)wide, (uint32_t)high, &mode) && layer_put(card, r, &top, crtc, words, mode.hdisplay, mode.vdisplay, &mode);
            if (!good || drmModeAtomicCommit(card, r, DRM_MODE_ATOMIC_ALLOW_MODESET, NULL)) return fail("the monitor does not take the two layers");
            drmModeAtomicFree(r);
        } else if (!shown) { if (drmModeSetCrtc(card, crtc, id, 0, 0, &connector, 1, &mode)) return fail("the monitor does not take it: does somebody else have it?"); }
        else {
            bool waits = true;
            if (layered) {
                static uint32_t picture;
                if (!picture) picture = property(card, bottom.id, DRM_MODE_OBJECT_PLANE, "FB_ID", NULL);
                drmModeAtomicReq *r = drmModeAtomicAlloc();
                if (!r || drmModeAtomicAddProperty(r, bottom.id, picture, id) < 0 || drmModeAtomicCommit(card, r, DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT, &waits)) return fail("flip of a layer");
                drmModeAtomicFree(r);
            } else if (drmModePageFlip(card, crtc, id, DRM_MODE_PAGE_FLIP_EVENT, &waits)) return fail("flip");
            drmEventContext e = { .version = 2, .page_flip_handler = flipped };
            while (waits) { if (poll(&(struct pollfd){ card, POLLIN, 0 }, 1, 1000) > 0) drmHandleEvent(card, &e); else if (!over) return fail("the chip has not finished a picture for a second"); else break; }
            gbm_surface_release_buffer(surface, shown);
        }
        shown = next, pictures++;
        const double at = now();
        if (at - last > longest) longest = at - last;
        last = at;
        if (at - told >= 5) {
            const double did = worked();
            printf("glow: %s%s%.1f a second, the longest after %.1f ms, the chip needs %.1f ms, %.0f %% of a core, %d degrees%s\n", acts ? act[is].name : "", acts ? ": " : "", pictures / (at - told), longest * 1000, chip / pictures * 1000, (did - work) / (at - told) * 100, degrees(), power());
            told = at, pictures = 0, longest = 0, chip = 0, work = did;
            is = acts ? (int)((at - begun) / 10) % acts_ : 0;  // only here: so no line speaks of two of them
        }
    }
    if (layered) drmModeSetPlane(card, top.id, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    if (before) drmModeSetCrtc(card, before->crtc_id, before->buffer_id, before->x, before->y, &connector, 1, &before->mode);
    return 0;
}
