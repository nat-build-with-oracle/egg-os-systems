// What the picture needs to know of what the microphone hears. A port of flowengine's dsp.rs (its licence: LICENCES.md).
#ifndef SOUND_H
#define SOUND_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SOUND_WINDOW = 1024, SOUND_BINS = SOUND_WINDOW / 2 + 1, SOUND_BARS = 256 };

struct sound_frame {
    float level, peak, bass, voice;                            // 0..1
    float peak_hz;                                             // the strongest tone, 0: none stands out
    int speaking;
    unsigned char spectrum[SOUND_BARS];                        // the lowest 256 of the 513 bins: -92 dB is 0, -24 dB is 255
};

struct sound {                                                 // about 17 KB; nobody but sound.c looks inside
    float rate, level, level_speed, peak, peak_hz, voice, voice_ratio, hold;
    float smooth[SOUND_BINS], pass[SOUND_BINS], window[SOUND_WINDOW];
    float turn[SOUND_WINDOW / 2][2], work[SOUND_WINDOW / 2 + 1][2];
    float eased[4 + SOUND_BARS], quiet, rest, breathing;
};

void sound_start(struct sound *s, float rate);
// newest: the last 1024 samples, mono, -1..1. dt: seconds since the last call, at most 0.1 (the original's limit)
void sound_hear(struct sound *s, const float newest[SOUND_WINDOW], float dt, struct sound_frame *out);
// The app eases what its voice box shows, the spikes too, so that they move and do not jump (FlowStack.swift: FlowSmoother). Call it once
// for each picture. flowengine's porthole shows what was heard as it is.
void sound_ease(struct sound *s, const struct sound_frame *heard, float dt, struct sound_frame *shown);
// The voice box moves while somebody speaks. If nobody does it comes to rest, as in the app: its ripple goes away, it stands still, and
// only its glow breathes, once in 4 s. Call it once for each picture; held: a key is held, which counts as a voice. It gives the two
// numbers for flow_look, and the time of the picture has to pass more slowly by the first: time += dt * (1 - rest).
void sound_rest(struct sound *s, int held, float dt, float *rest, float *breath);

#ifdef __cplusplus
}
#endif
#endif
