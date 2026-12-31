// How high the bars around the orb rise. Flow OS draws them on a fixed scale of 68 dB: a fan moves them all the time, somebody who speaks quietly or
// far from the HAT hardly, and with more gain a loud voice reaches the end and stays there. Here each bar learns what the room sounds like when nobody
// speaks, and shows only what stands out from that. What stands out most in the last seconds is the upper end, so a quiet voice and a loud one rise
// equally high. And as soon as Flow OS is sure that it is a voice, its lines are "times" as long, bent at the top: a quiet sound stands high, and a loud one
// still moves. Only the picture: what is written down does not come through here.
#pragma once
#include <math.h>

struct bars { float room[256], voice, time, sure; };           // in steps of the spectrum: 3.75 of them are 1 dB. 0 at the start: nothing known

// spectrum: 256 bars from 0 to 255, changed in place. dt: s since the last time. low, high: the bars that a voice moves.
// speaks: it is a voice. -> 0 to 1: how far the lines have become longer
static inline float bars_raise(struct bars *b, unsigned char *spectrum, float dt, int low, int high, bool speaks, float times)
{
    enum { UP = 11, NOISE = 24, LEAST = 34, HEAD = 215, END = 252 };       // a second: 3 dB; a noise flickers by 6 dB; a voice stands out by 9 dB more; where it ends
    const float down = 1 - expf(-dt / 0.4f), up = b->time < 1.5f ? 400 * dt : UP * dt;                      // the first moments: learn at once
    float over[256], top = 0;
    b->time += dt;
    b->sure += (speaks - b->sure) * (1 - expf(-dt / (speaks ? 0.05f : 0.3f)));
    for (int i = 0; i < 256; i++) {
        const float s = spectrum[i];
        // Down soon, up slowly. Between two sounds each bar falls back, so somebody who speaks for a long time does not become the room
        b->room[i] += s < b->room[i] ? (s - b->room[i]) * down : fminf(s - b->room[i], up);
        over[i] = fmaxf(s - b->room[i] - NOISE, 0);
        if (i >= low && i <= high && over[i] > top) top = over[i];
    }
    b->voice += (top - b->voice) * (1 - expf(-dt / (top > b->voice ? 0.08f : 6.f)));
    if (b->voice < LEAST) b->voice = LEAST;
    for (int i = 0; i < 256; i++) {
        float to = over[i] * HEAD / b->voice;
        if (to > HEAD) to = HEAD + (END - HEAD) * (1 - expf(-(to - HEAD) / (END - HEAD)));                  // never cut off flat
        const float line = to * to / (255 * 255), longer = 1 - expf(-times * line);                         // flow.c draws a line as long as the square
        spectrum[i] = (unsigned char)(255 * sqrtf(line + b->sure * (fmaxf(longer, line) - line)) + 0.5f);
    }
    return b->sure;
}
