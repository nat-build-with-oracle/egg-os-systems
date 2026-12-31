// The 3D part of a Raspberry Pi 3 draws the large orb of claw, and the display hardware enlarges it and lays the words over it. Then cores 1 to 3 have little to do and
// stay cool. chip.cpp is the part for the Pi: firmware, memory, caches, layers, letters, shell. What the chip gets to read: orb3d.h. How it is started: v3d-run.h.
//
// It is off until somebody says "chip on". Without it, in the emulator, on another board, or if anything is odd, the cores draw the same picture as always: all of this
// exists there, too, and chip_ready() stays false. Core 0 starts the chip and mends it; while it draws, only core 1 touches it.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct flow_look;
class Shell;

void chip_start(void);                                         // main.cpp, core 0: starts the task "chip"
bool chip_ready(void);                                         // core 1, any time, no lock
void chip_turn(void);                                          // core 1, in EVERY round of lead(), whatever is shown: gives the chip back if core 0 wants it, hides layers that are due
void chip_letters_stop(void);                                  // core 1: this is no chip picture. Unfinished letters are given up, so chip_letters_done() is true again
void chip_letters_ahead(uint64_t until);                       // core 1, after a picture of the cores that the chip could have made: writes letters until then. They have to be ready before its first picture
bool chip_begin(const struct flow_look *l, bool grey);         // core 1. false: not now, the cores draw
bool chip_wait(uint64_t late);                                 // core 1, 40 ms at most after chip_begin (without the time that nobody looked); writes letters meanwhile, helps with speech, else sleeps. late: when it counts
                                                               // as late. false: stuck
bool chip_show(void);                                          // core 1, instead of screen_flip: page and, if new, letters, in ONE message
void chip_hide(void);                                          // core 1: the layers go away
bool chip_letters_done(void);                                  // false: the view of the words is still being read, so no claw_orb() now
uint32_t chip_us(void);                                        // core 1: so long a picture takes lately, all of it
void chip_leave(void);                                         // before another kernel, when the other cores are parked: chip still, layers gone, power off. Usually some ms; a
                                                               // firmware that is silent costs 3 s for each of two messages
void chip_panic(const uint32_t *rows, int y0, int y1);         // plain memory only, no firmware: these rows, opaque, into both pictures of letters
bool chip_busy(void);                                          // for "gpu" and "layer": the driver has the 3D part, or is about to
void chip_command(Shell *s, char **w);                         // chip | chip on | chip off | chip try [hang]

bool cores_think(void);                                        // cores.cpp, for chip_wait: a piece of speech, if it ends before a picture needs this core. false: it does not, or there is none
