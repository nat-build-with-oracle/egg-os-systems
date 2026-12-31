// Starts the 3D part of a Raspberry Pi 3 (Broadcom's VideoCore IV) with lists that are ready in memory, and sees when it is done or stuck. It reaches the
// registers and the clock only through three functions, so a test can play the hardware. src/chip.cpp has the real ones, src/orb3d.c makes the lists.
//
// Two lists make a picture: the sky, then all the rest, which reads the sky. Nothing here waits, except v3d_bin at the start.
//
// Written after Broadcom's "VideoCore IV 3D Architecture Reference Guide" (https://docs.broadcom.com/doc/12358545), section 10. The order of the writes and
// which cache to clear when are facts read in Linux, drivers/gpu/drm/vc4
#ifndef V3D_RUN_H
#define V3D_RUN_H

#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct v3d_ops {
    uint32_t (*get)(void *with, unsigned reg);                 // reg: bytes from the first register
    void (*set)(void *with, unsigned reg, uint32_t v);         // with a barrier before it
    uint64_t (*us)(void *with);                                // a clock that never goes back
    void *with;
};

enum v3d_state { V3D_IDLE, V3D_SKY, V3D_TOP, V3D_DONE, V3D_STUCK };

// What was there when it got stuck. None of late and error: a list was still running when the next one should have begun
struct v3d_fault {
    enum v3d_state in;                                         // V3D_IDLE: in v3d_bin, and cs and ca are those of the binner
    bool late, error, moves;                                   // moves: the list went on until the end, so it was too slow and did not hang
    uint32_t cs, ca, pcs, errstat, dbge, fdbgb, fdbgr, fdbgs, bpca, us;        // the registers. us: since v3d_begin or v3d_bin
};

struct v3d_run {
    struct v3d_ops o;
    enum v3d_state state;
    uint32_t top_at, top_end, last_ca;
    uint8_t done;                                              // the counter of finished pictures (or binnings) before this one
    bool nudged;                                               // its caches have been cleared once more
    uint64_t since, moved;                                     // when the picture began, and when the list was last seen at another place
    uint64_t looked, idle;                                     // when somebody looked last; and how long nobody did when the sky was done: the second list could not begin earlier
    uint32_t sky_us, top_us;                                   // of the last picture, until somebody looked: look often, or they are too long
    struct v3d_fault fault;
};

// us. LIMIT: for both lists together, without "idle". NUDGE: so long at one place. MOVES: a list that was at another place so long ago still moves
enum { V3D_LIMIT = 40000, V3D_NUDGE = 20000, V3D_BIN_LIMIT = 5000, V3D_MOVES = 2000 };

// After each power up, and only if the firmware says that it is on. false: this is not V3D 2. Then nothing was written, and v3d_bin and v3d_begin do nothing
bool v3d_wake(struct v3d_run *r, const struct v3d_ops *o, uint32_t *ident0, uint32_t *ident1);

// Finds out which tiles are touched. Waits until that is done, V3D_BIN_LIMIT and one rest() at most, and calls rest() meanwhile (NULL: nothing). Only at the
// start, never beside a picture. false: stuck, as below
bool v3d_bin(struct v3d_run *r, uint32_t at, uint32_t end, void (*rest)(void));

// A picture: begin, then step until it says V3D_DONE or V3D_STUCK. The addresses are those that the chip sees, end: behind the last byte
void v3d_begin(struct v3d_run *r, uint32_t sky_at, uint32_t sky_end, uint32_t top_at, uint32_t top_end);
enum v3d_state v3d_step(struct v3d_run *r);                    // never waits. Goes from SKY to TOP by itself

// Once it is stuck, nothing here touches a register any more, except this one, until v3d_wake. Both list threads are reset. The programs that still run
// are not: they may write until the power is off
void v3d_stop(struct v3d_run *r);

#ifdef __cplusplus
}
#endif
#endif
