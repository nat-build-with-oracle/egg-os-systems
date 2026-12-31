// The orb from the graphics chip, beside others who draw into /dev/fb0: that one stays as it is, at the bottom, and belongs to the terminal. The driver of the chip makes
// both, so nobody has to know of the other. Over it lie two layers, only where they are wanted:
//   the orb, drawn by the chip; when it fills the monitor it takes the place of fb0, and the way to the monitor makes it larger (layers.h)
//   the top: letters and the arrow, with an alpha, drawn by the processor and only when they change
// The mode of the monitor is not touched. Whoever ends, or is ended, leaves fb0 there: the kernel takes his layers away.
#ifndef CHIP_H
#define CHIP_H
#include <EGL/egl.h>
#include <errno.h>
#include <fcntl.h>
#include <gbm.h>
#include <poll.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "layers.h"
#include "shader.h"

struct chip_from { struct gbm_surface *surface; EGLSurface to; struct gbm_bo *shown; int w, h; };
struct chip {
    int card; uint32_t crtc, fb0; drmModeModeInfo mode;
    struct layer bottom, orb, top;
    struct gbm_device *gbm; EGLDisplay d; EGLContext c; EGLConfig config;
    struct chip_from small, large, fewer, *from;                            // fewer: fewer lines, while there are flames that the chip is too slow for; from: what has been drawn last
    bool slow; double flames;                                               // how many ms it needs for a large picture with flames
    struct orb look;
    uint32_t *ink[2], pitch, letters[2]; int side; bool fresh;                 // two tops: one is shown, the other gets drawn
    bool full, top_on, begun; int x, y;                                      // what is on the monitor now
    const char *why;                                                        // what has not worked
};
static bool chip_no(struct chip *k, const char *why) { k->why = why; return false; }

static void chip_gone(struct gbm_bo *bo, void *id) { drmModeRmFB(gbm_device_get_fd(gbm_bo_get_device(bo)), (uint32_t)(uintptr_t)id); }
static uint32_t chip_frame(struct chip *k, struct gbm_bo *bo)
{
    uint32_t id = (uint32_t)(uintptr_t)gbm_bo_get_user_data(bo);
    if (id) return id;
    const uint32_t handle[4] = { gbm_bo_get_handle(bo).u32 }, pitch[4] = { gbm_bo_get_stride(bo) }, offset[4] = { 0 };
    if (drmModeAddFB2(k->card, gbm_bo_get_width(bo), gbm_bo_get_height(bo), GBM_FORMAT_XRGB8888, handle, pitch, offset, &id, 0)) return 0;
    gbm_bo_set_user_data(bo, (void *)(uintptr_t)id, chip_gone);
    return id;
}
static bool chip_surface(struct chip *k, struct chip_from *f, int w, int h)
{
    f->w = w, f->h = h, f->surface = gbm_surface_create(k->gbm, (uint32_t)w, (uint32_t)h, GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    return f->surface && (f->to = eglCreateWindowSurface(k->d, k->config, (EGLNativeWindowType)f->surface, NULL)) != EGL_NO_SURFACE;
}

static bool chip_layer(struct chip *k, drmModeAtomicReq *r, const struct layer *l, uint32_t picture, int fx, int fy, int fw, int fh, int x, int y, int w, int h)      // out of the picture, onto the monitor
{
    const uint32_t kind = DRM_MODE_OBJECT_PLANE; uint64_t now = 0;
    if (!picture) return set(k->card, r, l->id, kind, "FB_ID", 0) && set(k->card, r, l->id, kind, "CRTC_ID", 0);
    if (property(k->card, l->id, kind, "zpos", &now) && now != l->high && !set(k->card, r, l->id, kind, "zpos", l->high)) return false;
    const struct { const char *name; uint64_t is; } all[] = { { "FB_ID", picture }, { "CRTC_ID", k->crtc }, { "SRC_X", (uint64_t)fx << 16 }, { "SRC_Y", (uint64_t)fy << 16 }, { "SRC_W", (uint64_t)fw << 16 }, { "SRC_H", (uint64_t)fh << 16 },
        { "CRTC_X", (uint64_t)x }, { "CRTC_Y", (uint64_t)y }, { "CRTC_W", (uint64_t)w }, { "CRTC_H", (uint64_t)h } };
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (!set(k->card, r, l->id, kind, all[i].name, all[i].is)) return false;
    return true;
}

static double chip_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6; }
static bool chip_warm(struct chip *k)                          // unseen: every program once, then how long it takes with flames. The slowest of five counts; the monitor waits 16.7 ms, and 14.8 were enough on the Pi 3
{
    static const unsigned char none[256];
    if (!orb_warm(&k->look, 0, k->small.w, k->small.h) || !eglMakeCurrent(k->d, k->large.to, k->large.to, k->c)) return chip_no(k, "the first picture");
    for (int i = 0; i < 6; i++) {
        const double begun = chip_ms();
        if (!orb_draw(&k->look, 0, k->large.w, k->large.h, &(struct orb_look){ .time = (float)i, .power = 1, .smaller = .2f, .reach = .16f, .spectrum = none })) return chip_no(k, "the first flames");
        glFinish(); const double ms = chip_ms() - begun;
        if (i && ms > k->flames) k->flames = ms;               // the first one also gets its memory
    }
    k->slow = k->flames > 14;
    return true;
}

// Nothing on the monitor changes yet. SHADER: the text of orb.frag. SMALL: the orb beside the terminal. LARGE: how large it is drawn when it fills the monitor; as large
// as that if nobody can make it larger. FEWER: the same while there are flames, if it is too slow for them
static bool chip_open(struct chip *k, const char *shader, int small_w, int small_h, int large_w, int large_h, int fewer_w, int fewer_h)
{
    *k = (struct chip){ .card = -1 };
    for (int i = 0; i < 4 && !k->crtc; i++) {                  // the first card that shows something: fb0
        char name[32]; snprintf(name, sizeof name, "/dev/dri/card%d", i);
        if ((k->card = open(name, O_RDWR | O_CLOEXEC)) < 0) continue;
        drmModeRes *r = drmModeGetResources(k->card);
        for (int c = 0; r && c < r->count_crtcs && !k->crtc; c++) {
            drmModeCrtc *s = drmModeGetCrtc(k->card, r->crtcs[c]);
            if (s && s->mode_valid && s->buffer_id) k->crtc = s->crtc_id, k->mode = s->mode, k->fb0 = s->buffer_id;
            drmModeFreeCrtc(s);
        }
        drmModeFreeResources(r);
        if (!k->crtc) close(k->card), k->card = -1;
    }
    if (!k->crtc) return chip_no(k, "no card with a monitor");
    if (!drmIsMaster(k->card)) return chip_no(k, "somebody else has the monitor");
    if (!layers_find(k->card, k->crtc, &k->bottom, &k->orb)) return chip_no(k, "no second layer");
    k->top.high = 2;
    drmModePlaneRes *all = drmModeGetPlaneResources(k->card);
    int place = -1; drmModeRes *r = drmModeGetResources(k->card);
    for (int i = 0; r && i < r->count_crtcs; i++) if (r->crtcs[i] == k->crtc) place = i;
    drmModeFreeResources(r);
    for (uint32_t i = 0; all && i < all->count_planes && !k->top.id; i++) {
        drmModePlane *p = drmModeGetPlane(k->card, all->planes[i]); uint64_t type = 99;
        if (p && place >= 0 && p->possible_crtcs >> place & 1 && p->plane_id > k->orb.id && !p->crtc_id && property(k->card, p->plane_id, DRM_MODE_OBJECT_PLANE, "type", &type) && type == DRM_PLANE_TYPE_OVERLAY) k->top.id = p->plane_id;
        drmModeFreePlane(p);
    }
    drmModeFreePlaneResources(all);
    if (!k->top.id) return chip_no(k, "no third layer");
    const int ask[2][2] = { { large_w, large_h }, { fewer_w, fewer_h } }; bool larger = true;
    for (int i = 0; i < 2; i++) {                              // only asked, with a part of fb0: can this monitor make a picture larger?
        drmModeAtomicReq *t = drmModeAtomicAlloc();
        larger = larger && t && chip_layer(k, t, &k->bottom, k->fb0, 0, 0, ask[i][0], ask[i][1], 0, 0, k->mode.hdisplay, k->mode.vdisplay) && !drmModeAtomicCommit(k->card, t, DRM_MODE_ATOMIC_TEST_ONLY, NULL);
        if (t) drmModeAtomicFree(t);
    }
    if (!larger) large_w = fewer_w = k->mode.hdisplay, large_h = fewer_h = k->mode.vdisplay;
    for (int i = 0; i < 2; i++) if (!(k->ink[i] = letters(k->card, k->mode.hdisplay, k->mode.vdisplay, &k->pitch, &k->letters[i]))) return chip_no(k, "no memory for the letters");

    if (!(k->gbm = gbm_create_device(k->card))) return chip_no(k, "GBM");
    k->d = eglGetDisplay((EGLNativeDisplayType)k->gbm);
    if (!eglInitialize(k->d, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) return chip_no(k, "EGL");
    const EGLint want[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    EGLConfig fit[64]; EGLint count = 0; eglChooseConfig(k->d, want, fit, 64, &count);
    for (int i = 0; i < count && !k->config; i++) { EGLint id; if (eglGetConfigAttrib(k->d, fit[i], EGL_NATIVE_VISUAL_ID, &id) && (uint32_t)id == GBM_FORMAT_XRGB8888) k->config = fit[i]; }
    if (!k->config) return chip_no(k, "no format of the chip fits the monitor");
    k->c = eglCreateContext(k->d, k->config, EGL_NO_CONTEXT, (const EGLint[]){ EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE });
    if (k->c == EGL_NO_CONTEXT || !chip_surface(k, &k->small, small_w, small_h) || !chip_surface(k, &k->large, large_w, large_h) || !chip_surface(k, &k->fewer, fewer_w, fewer_h) || !eglMakeCurrent(k->d, k->small.to, k->small.to, k->c)) return chip_no(k, "no context");
    if (!orb_new(&k->look, shader)) return chip_no(k, "the shader");
    return chip_warm(k);
}
static const char *chip_name(void) { return (const char *)glGetString(GL_RENDERER); }

static bool chip_draw(struct chip *k, bool full, const struct orb_look *l)      // the chip begins
{
    const struct chip_from *f = k->from = !full ? &k->small : k->slow && l->power > 0 ? &k->fewer : &k->large;
    return (eglMakeCurrent(k->d, f->to, f->to, k->c) && orb_draw(&k->look, 0, f->w, f->h, l)) || chip_no(k, "drawing");
}

// The top that is not shown now, as large as the monitor, k->pitch bytes a row. All of it has to be drawn anew. The next chip_show shows it
static uint32_t *chip_top(struct chip *k) { k->fresh = true; return k->ink[!k->side]; }

static void chip_flipped(int fd, unsigned n, unsigned s, unsigned us, void *waits) { (void)fd, (void)n, (void)s, (void)us; *(bool *)waits = false; }

// What chip_draw has drawn comes onto the monitor: over all of it, or with its corner at X Y. TOP: with the letters over it, as far as the orb reaches. It is back when the monitor has it
static bool chip_show(struct chip *k, bool full, int x, int y, bool top)
{
    struct chip_from *f = k->from, *const all[3] = { &k->small, &k->large, &k->fewer };
    if (!eglSwapBuffers(k->d, f->to)) return chip_no(k, "swap");
    struct gbm_bo *next = gbm_surface_lock_front_buffer(f->surface);
    const uint32_t id = next ? chip_frame(k, next) : 0, w = k->mode.hdisplay, h = k->mode.vdisplay;
    if (!id) return chip_no(k, "no room for a picture");
    if (full) x = y = 0;
    const bool same = k->begun && f->shown && full == k->full && x == k->x && y == k->y && top == k->top_on && !k->fresh;
    if (k->fresh) k->side = !k->side;
    drmModeAtomicReq *r = drmModeAtomicAlloc();
    bool good = r != NULL, waits = true;
    if (same) good = good && set(k->card, r, full ? k->bottom.id : k->orb.id, DRM_MODE_OBJECT_PLANE, "FB_ID", id);
    else good = good && chip_layer(k, r, &k->bottom, full ? id : k->fb0, 0, 0, full ? f->w : (int)w, full ? f->h : (int)h, 0, 0, (int)w, (int)h) && chip_layer(k, r, &k->orb, full ? 0 : id, 0, 0, f->w, f->h, x, y, f->w, f->h)
        && chip_layer(k, r, &k->top, top ? k->letters[k->side] : 0, x, y, full ? (int)w : f->w, full ? (int)h : f->h, x, y, full ? (int)w : f->w, full ? (int)h : f->h);
    if (!good || drmModeAtomicCommit(k->card, r, DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT, &waits)) { drmModeAtomicFree(r); gbm_surface_release_buffer(f->surface, next); return chip_no(k, "the monitor does not take the layers"); }
    drmModeAtomicFree(r);
    drmEventContext e = { .version = 2, .page_flip_handler = chip_flipped };
    while (waits) {
        const int n = poll(&(struct pollfd){ k->card, POLLIN, 0 }, 1, 1000);
        if (n > 0) drmHandleEvent(k->card, &e);
        else if (!n || errno != EINTR) return chip_no(k, "nothing new on the monitor for a second");
    }
    if (f->shown) gbm_surface_release_buffer(f->surface, f->shown);
    for (int i = 0; i < 3; i++) if (all[i] != f && all[i]->shown) gbm_surface_release_buffer(all[i]->surface, all[i]->shown), all[i]->shown = NULL;
    f->shown = next, k->full = full, k->x = x, k->y = y, k->top_on = top, k->fresh = false, k->begun = true;
    return true;
}

static void chip_close(struct chip *k)                         // fb0 alone again
{
    drmModeAtomicReq *r = k->begun ? drmModeAtomicAlloc() : NULL;
    if (r && chip_layer(k, r, &k->bottom, k->fb0, 0, 0, k->mode.hdisplay, k->mode.vdisplay, 0, 0, k->mode.hdisplay, k->mode.vdisplay) && chip_layer(k, r, &k->orb, 0, 0, 0, 0, 0, 0, 0, 0, 0) && chip_layer(k, r, &k->top, 0, 0, 0, 0, 0, 0, 0, 0, 0)) drmModeAtomicCommit(k->card, r, 0, NULL);
    if (r) drmModeAtomicFree(r);
    if (k->card >= 0) close(k->card);
    k->card = -1, k->begun = false;
}
#endif
