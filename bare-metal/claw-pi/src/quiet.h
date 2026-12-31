// Less noise in a sentence, before it goes to the ears. A fan or an air conditioner hides the voice of somebody who stands further away, and no gain helps
// against that, it lifts both. Here each band of the sound is turned down by how little stands out of the noise there.
//
// What the room sounds like tells the sentence itself: 500 ms before the voice belong to it (PHRASE_BEFORE), and the first 400 of them are only the room. If
// somebody was speaking there already, that would take a voice for noise. So a band never counts as louder than twice its quiet moments in what came so far.
//
// The rule for "how little" is that of Ephraim and Malah, "Speech enhancement using a minimum mean-square error log-spectral amplitude estimator", IEEE
// Transactions on Acoustics, Speech and Signal Processing 33 (1985) 443: it leaves no tones behind that come and go, as simpler ones do.
//
// It goes along with the sentence: each piece is worked on once, about 8 ms for a second of sound on a Pi 3, and what is ready does not change any more.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { QUIET_N = 512, QUIET_STEP = 128, QUIET_BINS = QUIET_N / 2 + 1, QUIET_ROOM = 6400 };        // samples, 16000 a second. ROOM: of the noise alone

struct quiet {
    int ready;                                                 // so many samples of "clean" are finished
    // nobody but quiet_go_on() looks at the rest
    int frame;                                                 // the next one. The first ones begin before the sound does
    bool knows;
    float window[QUIET_N], turn[QUIET_N / 2][2];
    float room[QUIET_BINS], low[QUIET_BINS], slow[QUIET_BINS], was[QUIET_BINS], over[QUIET_N];
};

static inline void quiet_begin(struct quiet *q)                // before each sentence
{
    if (!*q->window || q->turn[0][0] != 1) {                   // the tables stay
        for (int i = 0; i < QUIET_N; i++) q->window[i] = sinf(3.14159265f * (float)i / QUIET_N);                     // the root of Hann's: once for the way in and once for the way back
        for (int i = 0; i < QUIET_N / 2; i++) q->turn[i][0] = cosf(6.2831853f * (float)i / QUIET_N), q->turn[i][1] = -sinf(6.2831853f * (float)i / QUIET_N);
    }
    q->ready = q->frame = 0, q->knows = false;
    memset(q->room, 0, sizeof q->room), memset(q->slow, 0, sizeof q->slow), memset(q->over, 0, sizeof q->over);
    for (int i = 0; i < QUIET_BINS; i++) q->low[i] = 1e30f, q->was[i] = 1;
}

// 256 complex numbers, there (back false) or back, in place and without dividing. z has their two parts one after the other
static inline void quiet_turn(const struct quiet *q, float (*z)[2], bool back)
{
    enum { M = QUIET_N / 2 };
    for (int i = 1, j = 0; i < M; i++) {
        int bit = M / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) { const float a = z[i][0], b = z[i][1]; z[i][0] = z[j][0], z[i][1] = z[j][1], z[j][0] = a, z[j][1] = b; }
    }
    for (int half = 1; half < M; half *= 2)
        for (int k = 0; k < half; k++) {
            const float *t = q->turn[k * (M / half)], c = t[0], s = back ? -t[1] : t[1];
            for (int i = k; i < M; i += 2 * half) {
                float *a = z[i], *b = z[i + half];
                const float x = b[0] * c - b[1] * s, y = b[0] * s + b[1] * c;
                b[0] = a[0] - x, b[1] = a[1] - y, a[0] += x, a[1] += y;
            }
        }
}

// 512 real numbers -> 257 bins; and back
static inline void quiet_there(const struct quiet *q, const float *x, float (*f)[2])
{
    enum { M = QUIET_N / 2 };
    memcpy(f, x, QUIET_N * sizeof *x);
    quiet_turn(q, f, false);
    f[M][0] = f[0][0] - f[0][1], f[M][1] = 0, f[0][0] += f[0][1], f[0][1] = 0;
    for (int i = 1; i <= M / 2; i++) {
        const int j = M - i;
        const float er = .5f * (f[i][0] + f[j][0]), ei = .5f * (f[i][1] - f[j][1]), oR = .5f * (f[i][1] + f[j][1]), oI = .5f * (f[j][0] - f[i][0]), c = q->turn[i][0], s = q->turn[i][1];
        const float x_ = oR * c - oI * s, y_ = oR * s + oI * c;
        f[i][0] = er + x_, f[i][1] = ei + y_, f[j][0] = er - x_, f[j][1] = y_ - ei;
    }
}
static inline void quiet_back(const struct quiet *q, float (*f)[2], float *x)
{
    enum { M = QUIET_N / 2 };
    const float a = f[0][0], b = f[M][0];
    f[0][0] = .5f * (a + b), f[0][1] = .5f * (a - b);
    for (int i = 1; i <= M / 2; i++) {
        const int j = M - i;
        const float er = .5f * (f[i][0] + f[j][0]), ei = .5f * (f[i][1] - f[j][1]), dr = .5f * (f[i][0] - f[j][0]), di = .5f * (f[i][1] + f[j][1]), c = q->turn[i][0], s = -q->turn[i][1];
        const float oR = dr * c - di * s, oI = dr * s + di * c;
        f[i][0] = er - oI, f[i][1] = ei + oR, f[j][0] = er + oI, f[j][1] = oR - ei;
    }
    quiet_turn(q, f, true);
    memcpy(x, f, QUIET_N * sizeof *x);
    for (int i = 0; i < QUIET_N; i++) x[i] *= 1.f / M;
}

// "sound" is the sentence from its beginning, n samples are there; "clean" has room for as many. ends: no more will come, and then all n are ready
static inline void quiet_go_on(struct quiet *q, const int16_t *sound, int n, int16_t *clean, bool ends)
{
    const float keeps = .94f, floor = .12f;                    // how much the last piece says about this one; how much of the noise stays: without any a voice sounds chopped
    float x[QUIET_N], f[QUIET_BINS][2];
    if (!q->knows) {
        if (n < QUIET_ROOM && !ends) return;
        const int most = n < QUIET_ROOM ? n : QUIET_ROOM;
        int frames = 0;
        for (int at = 0; at + QUIET_N <= most; at += QUIET_STEP, frames++) {
            for (int i = 0; i < QUIET_N; i++) x[i] = (float)sound[at + i] * q->window[i];
            quiet_there(q, x, f);
            for (int i = 0; i < QUIET_BINS; i++) q->room[i] += f[i][0] * f[i][0] + f[i][1] * f[i][1];
        }
        for (int i = 0; i < QUIET_BINS; i++) q->room[i] = frames ? q->room[i] / (float)frames + 1 : 1;                 // 1: also when a microphone gives nothing but zeros
        q->knows = true;
    }
    for (;; q->frame++) {
        const int at = q->frame * QUIET_STEP - (QUIET_N - QUIET_STEP);                             // where this one begins
        if (ends ? at >= n : at + QUIET_N > n) break;
        for (int i = 0; i < QUIET_N; i++) x[i] = at + i >= 0 && at + i < n ? (float)sound[at + i] * q->window[i] : 0;
        quiet_there(q, x, f);
        for (int i = 0; i < QUIET_BINS; i++) {
            const float power = f[i][0] * f[i][0] + f[i][1] * f[i][1];
            q->slow[i] = q->frame ? .9f * q->slow[i] + .1f * power : power;
            if (q->frame > 12 && q->slow[i] < q->low[i]) q->low[i] = q->slow[i];
            const float noise = q->room[i] < 2 * q->low[i] + 1 ? q->room[i] : 2 * q->low[i] + 1;
            const float stands = power / noise < 1000 ? power / noise : 1000;                      // above the noise: now, and as it is likely from the last piece
            float likely = keeps * q->was[i] + (1 - keeps) * (stands > 1 ? stands - 1 : 0);
            if (likely < .00316f) likely = .00316f;
            const float part = likely / (1 + likely), v = stands * part > 1e-8f ? stands * part : 1e-8f;
            const float e1 = v < 1 ? -logf(v) - .57721566f + v - v * v / 4 + v * v * v / 18                                        // the exponential integral, as a sum
                                   : expf(-v) / v * (v * v + 2.334733f * v + .250621f) / (v * v + 3.330657f * v + 1.681534f);      // and as Abramowitz and Stegun have it, 5.1.54
            float gain = part * expf(.5f * e1);
            if (gain > 1) gain = 1;
            q->was[i] = gain * gain * stands;
            if (gain < floor) gain = floor;
            f[i][0] *= gain, f[i][1] *= gain;
        }
        quiet_back(q, f, x);
        for (int i = 0; i < QUIET_N; i++) q->over[i] += .5f * x[i] * q->window[i];                 // four of them lie over each other, and their windows make 2 together
        for (int i = 0; i < QUIET_STEP; i++) {
            if (at + i < 0 || at + i >= n) continue;
            const float s = q->over[i];
            clean[at + i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : lrintf(s)), q->ready = at + i + 1;
        }
        memmove(q->over, q->over + QUIET_STEP, (QUIET_N - QUIET_STEP) * sizeof *q->over);
        memset(q->over + QUIET_N - QUIET_STEP, 0, QUIET_STEP * sizeof *q->over);
    }
}
