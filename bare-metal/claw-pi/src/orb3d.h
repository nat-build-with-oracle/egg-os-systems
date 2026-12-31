// The large orb for the 3D part of a Raspberry Pi 3 (Broadcom's VideoCore IV): the program words, the numbers for each picture and the lists that the chip reads by itself.
// It touches no register and no cache: v3d-run.c starts the chip, chip.cpp cleans what is named here. So a computer can check all of it (test/chip.sh).
//
// Two passes. SKY paints the soft part half as wide and high. TOP, or FLAMES if there are any, puts bars, rim and flames over it, in the page for the monitor.
// Each pass is one rectangle, and the shader works out the rest. So the binner runs once for each size and program, at the start, and its lists of the tiles are used for ever.
#ifndef ORB3D_H
#define ORB3D_H

#include <stdbool.h>
#include <stdint.h>
#include "../core/flow.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { ORB3D_SIZES = 3, ORB3D_BLOCK = 0xa9000, ORB3D_PAGE = 768 * 432 * 4 };
enum orb3d_program { ORB3D_SKY, ORB3D_TOP, ORB3D_FLAMES, ORB3D_PROGRAMS };
struct orb3d_size { int w, h; };                               // of the page; the sky has half of each
extern const struct orb3d_size orb3d_sizes[ORB3D_SIZES];       // the largest first

// Where things are in the block. Fixed, so that a line in the log of a board and the checker speak of the same places
enum {
    ORB3D_POOL = 0x8000,                                       // nine of them from 0 on: size * ORB3D_PROGRAMS + program
    ORB3D_STATES_AT = 0x48000, ORB3D_STATES = 48 * 84,         // what the binner remembers of each tile
    ORB3D_WORDS_AT = 0x49000, ORB3D_NUMBERS_AT = 0x4d000, ORB3D_RECORDS_AT = 0x4e000, ORB3D_LISTS_AT = 0x4f000, ORB3D_TONGUES_AT = 0x50000, ORB3D_BARS_AT = 0x52000,
    ORB3D_GUARD_AT = 0x53000, ORB3D_SKY_AT = 0x54000, ORB3D_GUARD2_AT = 0xa8000, ORB3D_GUARD = 0x1000,
};
#define ORB3D_WHOLE 0x5afe5afeu                                // a word of a guard that nobody has touched

struct orb3d_values {                                          // all float: orb3d-code.h counts in it. The same names as in orb-chip.frag
    float view[4], texel[4], across[3], down[3], push, slow[2], ray[2], same[2], fall[3], c_crest[3], c_spark[3], c_glow[3], c_flush[3], c_add[3], c_spot, f_rays,
          five[2], two[2], one[2], c_rim[3], c_shine[3], bar4[4], soft_from, soft_by, colour, fire[4];
};
struct orb3d { uint8_t *block; uint32_t at; float angle[1024][7]; };         // block: 4096-aligned. at: the same place as the chip sees it. angle: sine and cosine of 7a, 13a, 23a, and the height
struct orb3d_list { uint32_t at, end; };                       // bus addresses for CTnCA and CTnEA
struct orb3d_picture { struct orb3d_list sky, top; uint32_t clean[4][2]; int cleans; };      // clean: offset and length in the block of what has been written

// The block may not lie across a multiple of 256 MB, for the binner keeps only a part of an address. -> 0, or "other": so far behind "at" (more than a block) it has to go then
static inline uint32_t orb3d_away(uint64_t at, uint32_t other) { return at >> 28 != (at + ORB3D_BLOCK - 1) >> 28 ? other : 0; }
void orb3d_start(struct orb3d *o, void *block, uint32_t at);   // words, records, corners, binner lists, guards, tables of sines. Once, and after each power cut
struct orb3d_list orb3d_binning(struct orb3d *o, int size, enum orb3d_program p);            // also makes the tile states 0
void orb3d_values(struct orb3d_values sky_and_top[2], const struct flow_look *l, int size, bool grey);   // pure. In flow_look: time level peak bass voice power spectrum shorter smaller
static inline enum orb3d_program orb3d_which(const struct flow_look *l) { return l->power > 0 ? ORB3D_FLAMES : ORB3D_TOP; }        // the second pass of this picture
// Writes numbers, tables, render lists. page: bus address of the target
struct orb3d_picture orb3d_picture(struct orb3d *o, const struct flow_look *l, int size, bool grey, uint32_t page);
unsigned orb3d_guards(const struct orb3d *o);                  // how many words of the guards have changed
uint32_t orb3d_t(int x, int y, int w);                         // byte offset of a pixel in T-format, for the checker and "chip try"

#ifdef __cplusplus
}
#endif
#endif
