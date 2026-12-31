// Somebody looks at this Pi from a browser: its screen and its microphone go there directly, with WebRTC (../../rtc-pi). See live.cpp.
// All of it is off, unless flow.txt has the line "webrtc = on" and the Pi has a bridge.
#pragma once
#include <stddef.h>
#include <stdint.h>

void live_start(void);                                         // once, when the settings are read. For a task
bool live_watched(void);                                       // somebody looks just now: the monitor has to say so
bool live_speaks(void);                                        // and speaks: then that takes the place of the microphones of the HAT
bool live_voice(int16_t (*to)[2], unsigned n);                 // for mic.cpp, from an interrupt: the next n frames of it, 48000 a second. false: nobody speaks there

// ---- for cores.cpp and claw.cpp: the picture gets halved where it is still in fast memory
void live_before(bool all);                                    // core 1: a picture of the monitor begins. all: every row of it comes through live_rows()
void live_rows(const uint32_t *rows, size_t pitch, int width, int y0, int y1);             // any core: these rows of it are finished
void live_orb(const uint32_t *rows, size_t pitch, int width, int y0, int y1);              // the same for the small orb, which lies over a page that does not change
bool live_after(void);                                         // core 1: all of it is drawn. true: that is one for the encoder, somebody has to call its core
bool live_ready(void);                                         // one waits for the encoder. For the core that writes down speech: here it has no other work
bool live_encode(void);                                        // does that, up to 45 ms. false: there is none
