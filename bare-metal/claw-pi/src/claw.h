// thClaws OS: speak, and what an agent on another computer answers stands on the monitor. Three pages: a terminal with a small orb, the large orb,
// and for a developer the newest order step by step.
// All of it is off, and this is Flow OS as always, unless flow.txt has a line "send_to = claw http://ADDRESS:6416".
#pragma once
#include <stddef.h>
#include <stdint.h>

extern volatile bool claw;
void claw_start(void);                                         // reads the settings. Only for the task that listens

// ---- for listen.cpp
bool claw_hears(void);                                         // false: muted, and nothing of the microphone is looked at
struct phrase;
void claw_take(const struct phrase *p, const int16_t *sound);  // somebody has said this
void claw_grows(const struct phrase *p, const int16_t *sound); // somebody is saying it: so much is there already

// ---- for mic.cpp and cores.cpp
void claw_button(bool down);                                   // how the button of the HAT is, again and again
bool claw_speaks(void);                                        // Flow OS is sure that it is a voice
float claw_smaller(void);                                      // and so much smaller the small orb is meanwhile
float claw_works(float dt);                                    // for core 1, once before each picture: an order is on its way, 0 to 1. So much of the flames
struct recipient;
const struct recipient *claw_bridge(void);                     // where it is. NULL: there is none
// For live.cpp, any core: the page that lies under the small orb, a finished picture of the whole monitor, its number, and where the orb is. NULL: just now all of the
// monitor is the large orb
const uint32_t *claw_canvas(unsigned *number, int *x, int *y, int *w, int *h);
struct flow;
// For core 1, before each picture: which orb gets drawn, the large one or that of the terminal, and where. It also copies what is new of the terminal
struct flow *claw_orb(struct flow *large, int page, uint32_t **to);
void claw_draw(uint32_t *rows, size_t pitch, int width, int y0, int y1);       // any core: what lies over the large orb
void claw_words(uint32_t *rows, size_t pitch, int width, int y0, int y1);      // the same without the grey of a muted one: for chip.cpp, where the chip makes that
unsigned claw_words_number(void);                              // core 1: another number, other words
bool claw_muted(void);

// ---- for usb.cpp and shell.cpp: voice.cpp
void claw_key(const char *s);                                  // in an interrupt: a key of a keyboard, as a terminal would send it. 0x0f: the other layout
void claw_pointed(int down, int steps);                        // in an interrupt: these buttons of a mouse have just gone down; so far the wheel
bool claw_rests(float dt);                                     // for core 1, before each picture: every other one is enough (src/rest.h)
void claw_tell_rest(void);                                     // for a task, again and again: the log says when that changes
void claw_points(int shown);                                   // for core 1, when this page of the screen is ready: the pointer on it
void claw_arrow(uint32_t *rows, size_t pitch, int width, int y0, int y1, int x, int y);
bool claw_quiet(void);                                         // no more of this answer, as with the button. False: there is none
void claw_voice_key(void);                                     // it says its answers, or it does not
class Shell;
void claw_voice_command(Shell *s, char **words);
void claw_page_command(Shell *s, char **words);
