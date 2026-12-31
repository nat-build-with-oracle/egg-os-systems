// What is on the monitor, as a picture: every layer that is on, put over each other by the processor. The kernel shows the pictures of others only to root.   look FILE.ppm
// Prints for each layer where it lies. Only where a picture lies in rows, as with the virtual graphics card
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include "../src/layers.h"

int main(int n, char **a)
{
    const int card = open("/dev/dri/card0", O_RDWR); static uint32_t is[2160][3840]; int W = 0, H = 0;
    if (n < 2 || card < 0 || drmSetClientCap(card, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) || drmSetClientCap(card, DRM_CLIENT_CAP_ATOMIC, 1)) return 2;
    drmDropMaster(card);
    drmModePlaneRes *all = drmModeGetPlaneResources(card);
    for (uint32_t i = 0; all && i < all->count_planes; i++) {
        drmModePlane *p = drmModeGetPlane(card, all->planes[i]); uint64_t x = 0, y = 0, w = 0, h = 0, sx = 0, sy = 0, at = 0;
        if (!p || !p->fb_id) continue;
        const uint32_t k = DRM_MODE_OBJECT_PLANE; const struct { const char *name; uint64_t *to; } want[] = { { "CRTC_X", &x }, { "CRTC_Y", &y }, { "CRTC_W", &w }, { "CRTC_H", &h }, { "SRC_X", &sx }, { "SRC_Y", &sy } };
        for (int j = 0; j < 6; j++) property(card, p->plane_id, k, want[j].name, want[j].to);
        drmModeFB2 *f = drmModeGetFB2(card, p->fb_id);
        if (!f || !f->handles[0] || drmModeMapDumbBuffer(card, f->handles[0], &at)) return perror("look: a layer"), 1;
        const size_t size = (size_t)f->pitches[0] * f->height; const char *m = mmap(NULL, size, PROT_READ, MAP_SHARED, card, (off_t)at);
        if (m == MAP_FAILED) return perror("look: mmap"), 1;
        const bool clear = f->pixel_format == DRM_FORMAT_ARGB8888;
        printf("layer %u: %ux%u%s, shown %dx%d at %d %d\n", i, f->width, f->height, clear ? " with an alpha" : "", (int)w, (int)h, (int)x, (int)y);
        if (!i) W = (int)w, H = (int)h;
        for (int v = 0; v < (int)h && v + (int)y < H; v++) for (int u = 0; u < (int)w && u + (int)x < W; u++) {
            const uint32_t q = ((const uint32_t *)(const void *)(m + (size_t)(v + (int)(sy >> 16)) * f->pitches[0]))[u + (int)(sx >> 16)]; uint32_t *o = &is[v + (int)y][u + (int)x], r = 0;
            for (int b = 0; b < 24; b += 8) { const uint32_t c = (q >> b & 255) + (clear ? (*o >> b & 255) * (255 - (q >> 24)) / 255 : 0); r |= (c > 255 ? 255 : c) << b; }
            *o = r;
        }
    }
    FILE *f = fopen(a[1], "w"); if (!f) return 1;
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int v = 0; v < H; v++) for (int u = 0; u < W; u++) fputc((int)(is[v][u] >> 16 & 255), f), fputc((int)(is[v][u] >> 8 & 255), f), fputc((int)(is[v][u] & 255), f);
    return fclose(f) != 0;
}
