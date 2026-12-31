// The parts of the kernel. All of them run on core 0, as tasks of Circle
#pragma once
#include "program.h"
#include "terminal.h"
#include "wish.h"
#include <pi.h>                                                // of ../../net-boot-pi: now(), rest(), say(), and what its Wi-Fi wants

uint64_t clock_us(void);

// ---- screen.cpp of ../../flow-os-pi, taken as it is: the pages of the monitor, and when its turns begin

struct screen { int w, h, pages; size_t pitch; unsigned turn; };               // turn: us that the monitor shows one picture; 0: nobody knows
extern struct screen screen;
bool screen_open(int w, int h);
uint32_t *screen_page(int page);                               // slow memory, only for writing
bool screen_flip(int page);
uint64_t turn_time(uint64_t n);                                // when the n-th turn of the monitor begins (clock_us). A page changes only then
uint64_t turn_number(uint64_t us);
void turn_look(void);                                          // some times for each picture

// ---- monitor.cpp: text, and a line at the bottom that says how things stand. While a program shows pictures, the monitor belongs to it

bool monitor_start(void);
void monitor_put(int ink, const char *s, size_t n);
void monitor_state(int ink, const char *format, ...) __attribute__((format(printf, 2, 3)));
void monitor_picture(int page);                                // of the program
void monitor_again(bool text);                                 // the program has ended. text: all that it and the kernel wrote, and not its last picture
void monitor_draw(void);                                       // what is new. Has to be called all the time
int monitor_page(void);                                        // the page that is on it now

// ---- network.cpp: the way to the server

struct settings;
extern struct settings settings;                               // boot.txt of the card, which net-boot-pi reads, too
const char *network_start(void);                               // NULL, or what is wrong
const char *network_missing(void);                             // what it waits for. NULL: there is an address. Has to be called again and again
const char *network_address(void);
struct request {
    const char *host;
    unsigned port;
    const char *path;
    char *to;
    size_t most;                                               // so much may come. "to" has room for a whole packet more: FRAME_BUFFER_SIZE
    size_t exact;                                              // so much has to come. 0: whatever it is
    struct sha256 *sum;                                        // NULL: nobody wants it
    // The answer
    size_t n;
    int status;                                                // of HTTP. 0: there was no answer
    char why[160];                                             // for a person, if it did not work
};
bool network_get(struct request *r);                           // others get their turn meanwhile. Several tasks may do it at once
extern uint64_t network_date;                                  // ns from 1970 to the start of our clock. 0: no server has said it yet
