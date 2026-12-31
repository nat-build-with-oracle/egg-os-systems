// The parts of the program on the board, and what hat.cpp of ../../flow-os-pi/src/pi (taken as it is) wants from the program around it
#pragma once
#include "core.h"
#include <circle/sched/scheduler.h>
#include <circle/spinlock.h>
#include <circle/types.h>

uint32_t now(void);                                            // ms since the start
uint64_t clock_us(void);
inline uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }     // 0 if an interrupt writes "when" just now
void say(const char *format, ...) __attribute__((format(printf, 1, 2)));      // to the serial port. Lengths and times, never what somebody said
inline void let_others(unsigned ms = 0)                        // whoever waits, waits here
{
    if (ms) CScheduler::Get()->MsSleep(ms);
    else CScheduler::Get()->Yield();
}
struct alone {                                                 // interrupts keep out until the end of the block
    alone(CSpinLock &l) : lock(l) { lock.Acquire(); }
    ~alone(void) { lock.Release(); }
    CSpinLock &lock;
};

// ---- hat.cpp: see there
bool hat_find(char *name, size_t size);
typedef void hat_put(const int16_t (*from)[2], unsigned n);
bool hat_listen(hat_put *put);
void hat_stop(void);
bool hat_button(void);
void hat_lights(const uint32_t colour[3]);

// ---- take.cpp: the button and the sound. Nothing is kept of what the microphones give while the button is up

enum { RATE = 16000, LONGEST = 30 };                           // samples a second on the way to black; s, the most that Flow OS's speech server takes
struct phrase_out { int16_t *sound; int samples, lost; unsigned number; uint32_t ended; };     // lost: samples that the HAT did not give. ended: ms
struct take { bool there, listens, held, full; float level; int ms; char name[100]; };         // full: three phrases wait already
void take_start(void);
struct take take(void);
void take_end(void);                                           // before a restart: the microphones are off, and no sound stays in the memory for the next program
struct phrase_out *phrase_next(void);                          // the oldest that waits, or NULL
void phrase_done(struct phrase_out *p);                        // and it is wiped out of the memory

// ---- send.cpp: the phrases go to black, and the text comes back

enum way { NOTHING_YET, SENDS, WAITS, ARRIVED, FAILED };       // of the last phrase
struct sent {
    bool plugged, cable; char address[20];                     // of the network: "" none
    enum way way; unsigned number, arrived, failed, again; int samples, part, ms;      // part: of 1000, on its way. again: tries after the first
    char trouble[100], text[1500]; uint32_t at;                // the text of the last one: for as long as it stands on the monitor
};
void send_start(void);
const struct sent *sent(void);
void sent_forget(void);                                        // the text
extern volatile bool ordered;                                  // somebody on the broker wants a restart

// ---- screen.cpp

enum colour : u32 { NIGHT = 0x101820, TITLE = 0xffc93c, GREY = 0x7c8b98, WHITE = 0xf2f5f7, GREEN = 0x5fd38d, RED = 0xff6b5e, BLUE = 0x6cc4ff };
enum { LINES = 8 };                                            // the last one is the large field for the text
bool screen_start(void);
void screen(int line, enum colour c, const char *format, ...) __attribute__((format(printf, 3, 4)));
void screen_level(float part, enum colour c);                  // the bar: 0 to 1
