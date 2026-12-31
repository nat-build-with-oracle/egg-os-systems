// The systems that are kept on the card. Two slots: a new one goes into the slot that is not in use, and counts only when all of it was read back. It knows no board, so
// test/kept.c can cut the power at each single sector
#pragma once
#include "door.h"
#include "plan.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { SLOTS = 2, SLOT_FIRST = 4 * 2048, SLOT_ROOM = 128 * 2048, SLOT_ALL = SLOT_FIRST + SLOT_ROOM, AT_ONCE = 128 };     // sectors. The head of a slot, 4 MB later its pieces

struct slot {
    uint32_t number;                                           // the higher, the newer. 0: nothing that counts
    uint32_t n;
    char paper[PLAN_LONGEST];                                  // the plan as the server has sent it, with its signature
    struct plan plan;
};
struct keeper {
    struct keep_card card;
    bool marked;
    struct keep_mark mark;
    uint32_t newest;                                           // number of any slot, also of a forgotten one
    struct slot slot[SLOTS];
};
void kept_look(struct keeper *k);
int kept_next(const struct keeper *k, int after);              // the newest slot, or the next one after that one. -1: none. "after" is -1 the first time
bool kept_fits(const struct plan *p);
// A piece of a slot into the memory, which needs room up to the end of the last sector. percent goes to "tell" now and then
typedef void kept_tell(int percent);
const char *kept_read(const struct keeper *k, int slot, char *const to[PIECES], kept_tell *tell);  // NULL: every piece has its SHA-256
const char *kept_write(struct keeper *k, const char *paper, size_t n, const struct plan *p, const char *const from[PIECES], const uint8_t fresh_id[8], kept_tell *tell);

#ifdef __cplusplus
}
#endif
