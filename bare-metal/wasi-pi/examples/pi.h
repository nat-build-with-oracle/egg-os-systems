// What a Raspberry Pi with wasi-pi can do for a program beyond WASI. These functions are in a module of their own, "pi": a program that uses none of them runs on every other
// system with WASI, too. All but pi_frame and pi_button return 0, or an error by its number in WASI (<wasi/api.h>)
#pragma once
#include <stdint.h>
#define PI(name) __attribute__((import_module("pi"), import_name(#name)))

// The monitor, in pixels
PI(screen) uint32_t pi_screen(uint32_t *width, uint32_t *height);

// Shows a picture: 0x00RRGGBB, line by line. A small one gets larger, by a whole number, and stands in the middle. It comes on the monitor with the next turn; if the one before
// still waits for its turn, this waits, too. From the first picture to its end the monitor belongs to the program; its text goes to the serial port all the same
PI(show) uint32_t pi_show(const uint32_t *pixels, uint32_t width, uint32_t height);

// When the next picture will be on the monitor, if it is ready by then: in ns, on the clock CLOCK_MONOTONIC. What moves looks right if it is drawn for this moment
PI(frame) uint64_t pi_frame(void);

// The button of the ReSpeaker HAT (GPIO 17 to ground). Bit 0: it is down. The rest: how often it was pressed
PI(button) uint32_t pi_button(void);

// GET. "/path" goes to the server that this program came from, "http://HOST:PORT/path" to one that its plan names (--ask). An answer has up to 64 KB
struct pi_answer { uint32_t status, size; };                   // of HTTP; bytes
PI(get) uint32_t pi_get(const char *address, uint32_t length, void *to, uint32_t room, struct pi_answer *answer);
