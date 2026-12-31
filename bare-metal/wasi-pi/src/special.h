// What this board can do for a program beyond WASI: functions of our own, in a module of their own. An ordinary program does not need them. README.md explains them
#pragma once
#include <stddef.h>
#include <stdint.h>

#define PI_MODULE "pi"
#define PI_FUNCTIONS(F) F(screen, "i(ii)") F(show, "i(iii)") F(frame, "I()") F(button, "i()") F(get, "i(iiiii)")
void special_call(int number, uint8_t *memory, size_t size, uint64_t *slots);  // in this order. The result goes to slots[0]
