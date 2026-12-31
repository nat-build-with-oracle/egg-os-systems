// What hat shows to whoever draws: the newest sound, in a file in the memory (--show FILE), and beside it one letter for how things stand, FILE.is, from whoever leads:
// L listens, H somebody speaks, W writes it down, T an order is on its way, S speaks, M muted. Nobody waits for anybody: hat writes, the others look
#pragma once
#include <stdint.h>
enum { SHOWN = 8192 };                                         // samples, 48000 a second, both microphones added up; a power of two
struct show { volatile uint32_t n; int16_t sound[SHOWN]; };   // n: so many so far, so the newest is sound[(n - 1) % SHOWN]
