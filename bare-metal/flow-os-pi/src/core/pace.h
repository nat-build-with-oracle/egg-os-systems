// When the next picture has to be there: the clock of the monitor, and how much a picture may cost. Knows no hardware, so test/pace.c can play the monitor
#ifndef PACE_H
#define PACE_H

#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// The turns of the monitor, in us of our clock. A page changes only when one begins
struct turns {
    double begin, length;                                      // of turn 0, and how long each takes
    double each_line, before;                                  // us for a line, and from line 0 of its counter until a turn begins. each_line 0: there is no counter
};
uint64_t turns_time(const struct turns *t, uint64_t n);        // when the n-th begins
uint64_t turns_number(const struct turns *t, uint64_t us);     // which one that is
bool turns_see(struct turns *t, uint64_t us, unsigned line);   // at this time the monitor was in this line. false: that says nothing

// How long a picture stays, and how fine it is. Slower and coarser at once, finer and faster only when there is time to spare
struct pace {
    int turns, least, cell, late, wait, pause;                 // late: how many, one of them forgotten each two seconds. wait, pause: seconds
    float share, failed;                                       // of its time that a picture took before the last try of finer ones, and before one that failed
    unsigned seconds;                                          // since the start
};
void pace_start(struct pace *p, int fps, float turn);          // fps: at most so many pictures a second. turn: ms
void pace_late(struct pace *p, float ms, float turn);          // ms: for a picture, lately
void pace_second(struct pace *p, float ms, float turn);        // once a second. ms: for a picture that three cores have drawn. 0: there was none

// While text is written, core 3 does nothing else, and two cores draw. So many turns a picture stays then: a fifth of the time is left for cores 1 and 2 to
// help with the text. two: ms for a picture by two cores, 0 if nobody knows it yet. three: by three. lost: ms of each picture in which core 1 cannot help
int pace_writing(const struct pace *p, float two, float three, float lost, float turn);

#ifdef __cplusplus
}
#endif
#endif
