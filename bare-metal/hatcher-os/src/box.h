// The black box: what a program leaves in the memory for the next start, and what the next start makes of it. The memory is somebody else's word: after a loss of power it holds anything, and
// after a start that was cut off half of a line. So nothing counts without its length and its sum. It knows no board: test/box.c tries it on any computer. base.cpp says where it lies.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum left { LEFT_NOTHING, LEFT_RUNNING, LEFT_ORDER, LEFT_BUTTON, LEFT_CRASH, LEFT_STUCK };
enum { BOX_LINES = 32 };

struct note {                                                  // 256 bytes
    char mark[8];
    uint32_t run;                                              // which start this is. The lines have it, too
    uint32_t left;                                             // enum left
    uint32_t seconds;                                          // so long it had been running
    char who[24], version[32], words[176];                     // which app; which order, or the last words of a crash
    uint32_t sum;
};
struct line {                                                  // 128 bytes
    uint32_t run, number;                                      // number: from 0 on, in this run
    uint16_t length;
    char text[114];
    uint32_t sum;
};
struct box { struct note note; struct line lines[BOX_LINES]; };

uint32_t box_sum(const void *of, size_t n);                    // the loader makes the same one for its mark
void note_write(struct note *n, uint32_t run, enum left what, uint32_t seconds, const char *who, const char *version, const char *words);
bool note_good(const struct note *n);
void line_write(struct line *l, uint32_t run, uint32_t number, const char *text, size_t n);    // takes out what box_clean() takes out, and what is no letter
bool line_good(const struct line *l, uint32_t run);
const struct line *line_after(const struct box *b, uint32_t run, int64_t number);      // the next one that is whole, behind this number; NULL: there is none. -1: the first

// A line for others in the home network: addresses become x.x.x.x and xx:xx. Never longer than before
void box_clean(char *text);

// ---- why have we started? One word (power, order, button, crash, watchdog, stuck, unknown), and what else is known

enum { CHIP_POWER = 1 << 12, CHIP_WATCHDOG = 1 << 5 };         // PM_RSTS, as the firmware has read it: "had a power-on reset", "had a watchdog full reset". The even bits up to 10 are the number of a partition
void why(char *to, size_t size, const struct note *before, bool chip_says, uint32_t rsts);     // before: NULL if there is no good one

#ifdef __cplusplus
}
#endif
