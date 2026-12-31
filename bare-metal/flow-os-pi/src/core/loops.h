// Some loops exist twice: as they always were, and in an order of instructions for a Cortex-A53 (loops-a53.h, for the processor of a Pi 3). One exists a third
// time: "deep" does the work of the halves with ordinary products, eight of them in each sum of 16 bits. All of them give the same
// bits. Nobody can say from a table which one is faster on the machine at hand: a Cortex-A72 sorts instructions itself, and QEMU is slow with vectors. So the
// machine tries them at its start, on a small piece of real work.
#ifndef LOOPS_H
#define LOOPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { OLD_LOOP, A53_LOOP, DEEP_LOOP, LOOPS };                  // as always; the same for a Cortex-A53; eight products deep, only for the halves
struct race { const char *name; uint32_t us[LOOPS]; int ways; bool same[LOOPS]; int way; };        // the best times; so many loops; same results; the winner
typedef uint64_t race_clock(void);                             // in us
enum { RACES = 6, CLEARLY = 85 };                              // so many tries for each. A new one has to come out with this many percent of the time

static inline void race(struct race *r, int ways, void (*run)(void *context, int way), void *context, race_clock *clock)
{
    r->ways = ways;
    for (int way = 0; way < LOOPS; way++) r->us[way] = way < ways ? UINT32_MAX : 0;
    for (int i = 0; i < ways * RACES; i++) {                   // in turns: then a clock that gets faster meanwhile, or an interrupt, favours nobody
        const uint64_t start = clock();
        run(context, i % ways);
        const uint32_t us = (uint32_t)(clock() - start);
        if (us < r->us[i % ways]) r->us[i % ways] = us;
    }
}
// Which way it is from now on: the fastest one of those that are clearly faster than the old one, and right
static inline int race_won(struct race *r, bool same, bool same_deep)
{
    r->same[OLD_LOOP] = true, r->same[A53_LOOP] = same, r->same[DEEP_LOOP] = same_deep;
    r->way = OLD_LOOP;
    for (int way = 1; way < r->ways; way++)
        if (r->same[way] && (uint64_t)r->us[way] * 100 < (uint64_t)r->us[0] * CLEARLY && r->us[way] < r->us[r->way]) r->way = way;
    return r->way;
}

// flow.c: the last step of a picture, from colours with 12 bits to pixels. room: that many bytes, at a multiple of 64. Before anything is drawn
size_t flow_race_size(void);
void flow_race(struct race *r, void *room, race_clock *clock);
void flow_way(int way);                                        // this one from now on; at any time, as no bit changes

// ears-math.c: the products of the speech model, with floats, with whole numbers and with halves of the multiplications
enum { MATH_RACES = 3 };
size_t math_race_size(void);
void math_race(struct race r[MATH_RACES], void *room, race_clock *clock);
void math_way(int which, int way);

#ifdef __cplusplus
}
#endif
#endif
