// From the microphone's sound to phrases: 16000 samples a second, one channel, each from a little before a voice begins until a little
// after it has ended. Clicks, hum, a fan, typing are no phrases. Music seldom is one (somebody sings), people further away often are.
#ifndef PHRASE_H
#define PHRASE_H

#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum {
    PHRASE_RATE = 16000,
    PHRASE_STEP = PHRASE_RATE / 100,                           // everything gets decided in steps of 10 ms
    PHRASE_STEPS = 2000,                                       // 20 s: a phrase is never longer, however much room there is
    PHRASE_BEFORE = 500, PHRASE_AFTER = 300,                   // ms of sound that stay before and behind the voice
    PHRASE_TAPS = 128, PHRASE_TURNS = 320, PHRASE_BLOCK = 512, PHRASE_WINDOW = 512, PHRASE_BANDS = 24,
    PHRASE_PAST = 126, PHRASE_WIDE = 48                        // as in phrase-net.h
};
enum phrase_event { PHRASE_NOTHING, PHRASE_BEGINS, PHRASE_GROWS, PHRASE_READY };

struct phrase {
    // READY: so many are in room, until the next call. GROWS: so many if nobody says more
    int samples;
    uint64_t first;                                            // where the first of them was, counted from the start, 16000 a second
    // GROWS: for so many ms nobody has spoken. From PHRASE_AFTER on who is in a hurry may begin with the samples so far: if READY comes
    // with the same number of them, it was all, else somebody went on speaking
    int silent;
    int ended;                                                 // READY: so many ms ago the last word was over
    // after so many ms the phrase is over, 600 if nobody says otherwise. May be changed at any time. If something is heard just then it
    // takes up to 0.2 s more, until it is clear what that was
    int pause;

    // nobody but phrase.c looks at the rest
    int16_t *room;
    int most, steps, filled, last, next, open, more;           // steps of 10 ms in room; filled: samples of the next one
    unsigned char voice[PHRASE_STEPS], loud[PHRASE_STEPS];     // of each step in room: how sure it is a voice; how loud
    int up, down, taps, turn, have;                            // the filter: 16000 = rate * up / down
    int16_t old[PHRASE_TAPS + PHRASE_BLOCK], weight[PHRASE_TURNS][PHRASE_TAPS];
    float heard[PHRASE_WINDOW], window[PHRASE_WINDOW], turns[PHRASE_WINDOW / 2][2], work[PHRASE_WINDOW / 2 + 1][2];
    float slow[PHRASE_BANDS], quiet[2][PHRASE_BANDS];          // of each band: its level, and the lowest one lately
    float past[PHRASE_PAST][PHRASE_WIDE];                      // what the net has seen
    unsigned now;
};

// rate: of the microphone, 48000, 44100, 32000, 24000, 22050 or 16000. room: for the longest phrase, at least four seconds
void phrase_start(struct phrase *p, unsigned rate, int16_t *room, int samples);
// The next frames of the microphone, left and right. It comes back when a phrase begins and when one is READY, with the number of frames
// that it has used: call it again with the rest. Each phrase that BEGINS gets READY.
enum phrase_event phrase_hear(struct phrase *p, const int16_t (*from)[2], int frames, int *used);
// No more sound comes, or some is missing: READY if a phrase was open, else NOTHING. After that, hearing can go on. If the last phrase was
// cut because it had become too long, and nothing was heard since, what is left of that voice is READY without having begun.
enum phrase_event phrase_end(struct phrase *p);

#ifdef __cplusplus
}
#endif
#endif
