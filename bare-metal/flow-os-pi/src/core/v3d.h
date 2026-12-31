// What the 3D part of a Raspberry Pi 3 (Broadcom's VideoCore IV) needs to draw: lists in memory that it reads by itself. This makes two of
// them, one that fills a page with a colour and one that draws a triangle, and looks at the pixels afterwards. It knows no registers:
// src/pi/gpu.cpp starts the hardware, and tools/gpu-check.py walks through the lists on any computer.
//
// Written after Broadcom's "VideoCore IV 3D Architecture Reference Guide" (https://docs.broadcom.com/doc/12358545), and with a look at
// what works in asurati/x03 (https://github.com/asurati/x03, Copyright (c) 2021 Amol Surati, BSD-2-Clause): the order of the records, an empty
// store before the first tile, and where the first block of each tile's list is.
#ifndef V3D_H
#define V3D_H

#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { V3D_TILE = 64, V3D_MOST = 1024, V3D_POOL = 65536 };     // pixels of a tile, how many of them at most, bytes for their lists

struct v3d_page { uint32_t at; int w, h; };                    // a picture with 4 bytes for a pixel and no gaps. at: as the hardware sees it

// All that the hardware reads or writes besides the page, in one piece. It begins at a multiple of 4096, and no multiple of 256 MB is inside
struct v3d_work {
    uint8_t pool[V3D_POOL];                                    // the hardware writes the list of each tile into it
    uint8_t states[V3D_MOST * 48];                             // and here it remembers what it has written
    uint32_t shader[24];                                       // from here on it only reads
    uint32_t record[4];                                        // begins at a multiple of 16, as it has to
    uint32_t nothing[4];                                       // numbers for the shader, if it wanted any
    float corners[3][5];                                       // place (two halves), depth, 1 / W, and two numbers that change from corner to corner
    uint8_t binning[128];                                      // the two lists
    uint8_t rendering[V3D_MOST * 9 + 64];
};

int v3d_tiles(const struct v3d_page *p);                       // 0: this page is too large, or its width is no multiple of 16
// Both return the length of w->rendering, 0 if the page does not fit. at: w, as the hardware sees it. colour: 0xAARRGGBB
size_t v3d_fill(struct v3d_work *w, const struct v3d_page *p, uint32_t colour);
size_t v3d_triangle(struct v3d_work *w, uint32_t at, const struct v3d_page *p, uint32_t around, size_t *binning);

// How many pixels in the rows y0 to y1 - 1 are not as they should be. page: all of it
unsigned v3d_fill_wrong(const uint32_t *page, const struct v3d_page *p, uint32_t colour, int y0, int y1);
unsigned v3d_triangle_wrong(const uint32_t *page, const struct v3d_page *p, uint32_t around, int y0, int y1);

#ifdef __cplusplus
}
#endif
#endif
