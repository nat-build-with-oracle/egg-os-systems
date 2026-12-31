// The parts of the loader on the board
#pragma once
#include "door.h"
#include "plan.h"
#include "text.h"
#include <circle/types.h>

uint32_t now(void);                                            // ms since the start
void rest(unsigned ms);                                        // the others get their turn: USB, the network. Whoever waits, waits here
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));      // to the serial port

// ---- show.cpp: the monitor

enum step { CARD, ADAPTER, CABLE, ADDRESS, SERVER, DOWNLOAD, CHECK, START, STEPS };
enum state { WAITS, WORKS, DONE, FAILED };
bool show_start(void);
void show(enum step s, enum state is, const char *format, ...) __attribute__((format(printf, 3, 4)));
void show_part(int percent);                                   // of the download; -1: no bar
void show_note(enum state is, const char *format, ...) __attribute__((format(printf, 2, 3)));       // below: what is wrong, and what happens next
void show_driver(const char *line);                             // above the steps, in grey: the last words of the drivers
void show_name(enum step s, const char *name);                  // CABLE is WI-FI for a stick
void show_again(void);                                         // all steps wait, but for CARD
void show_big(const char *a, const char *b, const char *below);  // only with CARD_UPGRADE: two lines over all of the monitor, and a small one. a NULL: no more
extern int show_width, show_height;

// ---- start.cpp: the way over

struct before { char system[NAME_LONGEST + 1]; unsigned times; };               // what was started the last time, before the board came back here
struct before start_before(void);
#define START_BUTTON 17                                        // GPIO: the button of a ReSpeaker HAT, down is low
extern bool start_usb;                                         // the USB controller was used
void start_fed(void);                                          // the watchdog of the chip: whoever does not call this for 15 s gets the loader again
char *start_room(size_t *n);                                   // the memory for a system, 2 MB aligned. The same one each time
const char *start_fits(const struct plan *p, const char *kernel, size_t room);  // NULL, or why it cannot be started
[[noreturn]] void start_go(const struct plan *p, char *kernel, uintptr_t tree, const struct note *n);
