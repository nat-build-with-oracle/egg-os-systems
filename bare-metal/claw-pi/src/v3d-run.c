#include "v3d-run.h"

// Table 48 of the guide. Thread 0 finds the tiles, thread 1 draws
enum {
    IDENT0 = 0x000, IDENT1 = 0x004, L2CACTL = 0x020, SLCACTL = 0x024, INTCTL = 0x030, INTDIS = 0x038, CTCS = 0x100, CTEA = 0x108, CTCA = 0x110,
    PCS = 0x130, BFC = 0x134, RFC = 0x138, BPCA = 0x300, BPOA = 0x308, BPOS = 0x30c, VPMBASE = 0x504,
    DBGE = 0xf00, FDBGB = 0xf08, FDBGR = 0xf0c, FDBGS = 0xf10, ERRSTAT = 0xf20,
    CTRSTA = 1 << 15, CTRUN = 1 << 5, CTERR = 1 << 3,          // CTCS
    L2CCLR = 1 << 2, L2CENA = 1 << 0,                          // L2CACTL
    TEXTURES = 0x0f0f0000, NUMBERS = 0x0f00, WORDS = 0x000f,   // SLCACTL: a bit for each slice. There are two units for textures
    BIN = 0, RENDER = 1,
};
static const uint32_t IT_IS = 0x02443356;                      // "V3D", version 2

static uint32_t get(const struct v3d_run *r, unsigned reg) { return r->o.get(r->o.with, reg); }
static void set(const struct v3d_run *r, unsigned reg, uint32_t v) { r->o.set(r->o.with, reg, v); }
static uint64_t now(const struct v3d_run *r) { return r->o.us(r->o.with); }

bool v3d_wake(struct v3d_run *r, const struct v3d_ops *o, uint32_t *ident0, uint32_t *ident1)
{
    *r = (struct v3d_run){ .o = *o, .state = V3D_STUCK };
    *ident0 = get(r, IDENT0), *ident1 = get(r, IDENT1);
    if (*ident0 != IT_IS) return false;
    set(r, VPMBASE, 0);                                        // all of the memory for corners is for corners
    set(r, BPOA, 0), set(r, BPOS, 0);                          // no more memory for the binner than its list says: it stops, and does not write elsewhere
    set(r, INTDIS, 15), set(r, INTCTL, 15);                    // nobody listens to interrupts
    if (!(get(r, L2CACTL) & L2CENA)) set(r, L2CACTL, L2CENA);  // the guide says that it is off after a reset. The pictures would be right, but slow
    r->state = V3D_IDLE;
    return true;
}

static enum v3d_state stuck(struct v3d_run *r, int thread, bool late, uint64_t t)
{
    const uint32_t cs = get(r, CTCS + 4 * thread), ca = get(r, CTCA + 4 * thread);
    r->fault = (struct v3d_fault){
        .in = r->state, .late = late, .error = cs & CTERR, .moves = ca != r->last_ca || t - r->moved < V3D_MOVES, .cs = cs, .ca = ca,
        .pcs = get(r, PCS), .errstat = get(r, ERRSTAT), .dbge = get(r, DBGE), .fdbgb = get(r, FDBGB), .fdbgr = get(r, FDBGR), .fdbgs = get(r, FDBGS),
        .bpca = get(r, BPCA), .us = (uint32_t)(t - r->since),
    };
    return r->state = V3D_STUCK;
}

// The place of a list can only be written while its thread stands still
static void start(struct v3d_run *r, int thread, uint32_t caches, uint32_t at, uint32_t end)
{
    set(r, L2CACTL, L2CCLR);
    set(r, SLCACTL, caches);
    r->done = (uint8_t)get(r, thread ? RFC : BFC);
    r->last_ca = at, r->nudged = false, r->moved = now(r);
    set(r, CTCA + 4 * thread, at);
    set(r, CTEA + 4 * thread, end);                            // that starts it
}

// The counter has 8 bits and goes from 255 to 0, so: another number than before. It counts when all is in memory, and the thread may run a little longer
static bool finished(const struct v3d_run *r, int thread, uint32_t cs)
{
    return (uint8_t)get(r, thread ? RFC : BFC) != r->done && !(cs & CTRUN);
}

bool v3d_bin(struct v3d_run *r, uint32_t at, uint32_t end, void (*rest)(void))
{
    if (r->state == V3D_STUCK) return false;
    r->state = V3D_IDLE, r->since = r->moved = now(r), r->last_ca = at;
    if (get(r, CTCS) & CTRUN) return stuck(r, BIN, false, r->since), false;
    start(r, BIN, TEXTURES | NUMBERS | WORDS, at, end);
    for (;;) {
        const uint64_t t = now(r);                             // before the look: what is done then is done, however long rest() took
        const uint32_t cs = get(r, CTCS), ca = get(r, CTCA);
        if (cs & CTERR) return stuck(r, BIN, false, t), false;
        if (finished(r, BIN, cs)) return true;
        if (ca != r->last_ca) r->last_ca = ca, r->moved = t;
        if (t - r->since >= V3D_BIN_LIMIT) return stuck(r, BIN, true, t), false;
        if (rest) rest();
    }
}

void v3d_begin(struct v3d_run *r, uint32_t sky_at, uint32_t sky_end, uint32_t top_at, uint32_t top_end)
{
    if (r->state == V3D_STUCK) return;
    r->state = V3D_SKY, r->top_at = top_at, r->top_end = top_end, r->sky_us = r->top_us = 0;
    r->since = r->moved = r->looked = now(r), r->idle = 0, r->last_ca = sky_at;
    if (get(r, CTCS + 4 * RENDER) & CTRUN) stuck(r, RENDER, false, r->since);
    else start(r, RENDER, TEXTURES | NUMBERS | WORDS, sky_at, sky_end);
}

enum v3d_state v3d_step(struct v3d_run *r)
{
    if (r->state != V3D_SKY && r->state != V3D_TOP) return r->state;
    const uint64_t t = now(r), took = t - r->since, unseen = t - r->looked;
    r->looked = t;
    const uint32_t cs = get(r, CTCS + 4 * RENDER), ca = get(r, CTCA + 4 * RENDER);
    if (cs & CTERR) return stuck(r, RENDER, false, t);
    const bool done = finished(r, RENDER, cs);
    if (done && r->state == V3D_TOP) {                         // a whole picture is a good one, even if core 1 looks late
        r->top_us = (uint32_t)took - r->sky_us;
        return r->state = V3D_DONE;
    }
    if (ca != r->last_ca) r->last_ca = ca, r->moved = t;
    if (done) {                                                // a sky is a good one too, even if somebody looks late, and that does not take time away from the second list
        // The units for textures may still know the sky of the picture before. The rest has not changed
        r->idle = unseen, r->sky_us = (uint32_t)took, r->state = V3D_TOP;
        start(r, RENDER, TEXTURES, r->top_at, r->top_end);
    } else if (took - r->idle >= V3D_LIMIT) {
        return stuck(r, RENDER, true, t);
    } else if (!r->nudged && t - r->moved >= V3D_NUDGE) {      // Linux does this for an error of the chip that it calls GFXH-16. It helps, or 40 ms are over
        set(r, SLCACTL, NUMBERS | WORDS);
        r->nudged = true;
    }
    return r->state;
}

void v3d_stop(struct v3d_run *r)
{
    set(r, CTCS + 4 * BIN, CTRSTA);
    set(r, CTCS + 4 * RENDER, CTRSTA);
    if (r->state != V3D_STUCK) r->state = V3D_IDLE;
}
