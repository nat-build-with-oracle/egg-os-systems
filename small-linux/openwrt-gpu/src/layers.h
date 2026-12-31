// Layers: the part of a Pi 3 that sends the picture to the monitor (HVS) can lay several over each other and make each larger while it sends them, without the graphics chip.
// At the bottom the orb, drawn small by the chip; over it one with letters, with an alpha for each pixel, which only changes when the words do.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

struct layer { uint32_t id, high; };                           // high: its place, 0 is the bottom

static uint32_t property(int card, uint32_t of, uint32_t kind, const char *name, uint64_t *value)      // 0: there is none
{
    uint32_t id = 0;
    drmModeObjectProperties *all = drmModeObjectGetProperties(card, of, kind);
    for (uint32_t i = 0; all && i < all->count_props && !id; i++) {
        drmModePropertyRes *p = drmModeGetProperty(card, all->props[i]);
        if (p && !strcmp(p->name, name)) { id = p->prop_id; if (value) *value = all->prop_values[i]; }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(all);
    return id;
}
static bool set(int card, drmModeAtomicReq *r, uint32_t of, uint32_t kind, const char *name, uint64_t value)
{
    const uint32_t id = property(card, of, kind, name, NULL);
    return id && drmModeAtomicAddProperty(r, of, id, value) >= 0;
}

__attribute__((unused)) static bool layers_find(int card, uint32_t crtc, struct layer *bottom, struct layer *top)      // the first one for the whole picture, and any that may lie over it
{
    if (drmSetClientCap(card, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) || drmSetClientCap(card, DRM_CLIENT_CAP_ATOMIC, 1)) return false;
    int place = -1;
    drmModeRes *r = drmModeGetResources(card);
    for (int i = 0; r && i < r->count_crtcs; i++) if (r->crtcs[i] == crtc) place = i;
    drmModeFreeResources(r);
    drmModePlaneRes *all = drmModeGetPlaneResources(card);
    for (uint32_t i = 0; place >= 0 && all && i < all->count_planes; i++) {
        drmModePlane *p = drmModeGetPlane(card, all->planes[i]);
        uint64_t type = 99;
        if (p && p->possible_crtcs >> place & 1 && property(card, p->plane_id, DRM_MODE_OBJECT_PLANE, "type", &type)) {
            if (type == DRM_PLANE_TYPE_PRIMARY && !bottom->id && (!p->crtc_id || p->crtc_id == crtc)) bottom->id = p->plane_id;
            if (type == DRM_PLANE_TYPE_OVERLAY && !top->id && !p->crtc_id) top->id = p->plane_id, top->high = 1;
        }
        drmModeFreePlane(p);
    }
    drmModeFreePlaneResources(all);
    return bottom->id && top->id;
}

// A picture of w by h goes over the whole monitor
__attribute__((unused)) static bool layer_put(int card, drmModeAtomicReq *r, const struct layer *l, uint32_t crtc, uint32_t picture, uint32_t w, uint32_t h, const drmModeModeInfo *m)
{
    const uint32_t k = DRM_MODE_OBJECT_PLANE;
    uint64_t now = 0;
    if (property(card, l->id, k, "zpos", &now) && now != l->high && !set(card, r, l->id, k, "zpos", l->high)) return false;
    return set(card, r, l->id, k, "FB_ID", picture) && set(card, r, l->id, k, "CRTC_ID", crtc) && set(card, r, l->id, k, "SRC_X", 0) && set(card, r, l->id, k, "SRC_Y", 0)
        && set(card, r, l->id, k, "SRC_W", (uint64_t)w << 16) && set(card, r, l->id, k, "SRC_H", (uint64_t)h << 16) && set(card, r, l->id, k, "CRTC_X", 0) && set(card, r, l->id, k, "CRTC_Y", 0)
        && set(card, r, l->id, k, "CRTC_W", m->hdisplay) && set(card, r, l->id, k, "CRTC_H", m->vdisplay);
}

// Memory that the monitor can read and the processor writes: 32 bits, blue first, then green, red, alpha; the colours already multiplied with it
__attribute__((unused)) static uint32_t *letters(int card, uint32_t w, uint32_t h, uint32_t *pitch, uint32_t *picture)
{
    uint32_t handle = 0; uint64_t size = 0, at = 0;
    if (drmModeCreateDumbBuffer(card, w, h, 32, 0, &handle, pitch, &size)) return NULL;
    const uint32_t handles[4] = { handle }, pitches[4] = { *pitch }, offsets[4] = { 0 };
    if (drmModeAddFB2(card, w, h, DRM_FORMAT_ARGB8888, handles, pitches, offsets, picture, 0) || drmModeMapDumbBuffer(card, handle, &at)) return NULL;
    void *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, card, (off_t)at);
    return m == MAP_FAILED ? NULL : memset(m, 0, size);
}
