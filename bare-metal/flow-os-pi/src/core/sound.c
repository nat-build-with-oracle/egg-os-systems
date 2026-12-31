// What the microphone hears, once per picture: loudness, a peak that holds, bass, the strongest tone, whether it is a voice, and the
// spectrum. A port of flowengine's dsp.rs (its licence: LICENCES.md), which see for the reasons of its numbers.
// Only the Fourier transform is our own.
#include "sound.h"
#include <math.h>
#include <string.h>

#define N SOUND_WINDOW
#define HALF (N / 2)
#define TAU 6.283185307179586476925287
enum { BITS = 9 };                                             // HALF = 1 << BITS

static const float quietest = -92, loudest = -24;              // dB: 0 and 255 in the spectrum
static const float rumble = 90;                                // Hz: what lies below is not a voice, but the table and the mains

static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }

static float smoothstep(float e0, float e1, float x)
{
    float t = least(most((x - e0) / (e1 - e0), 0), 1);
    return t * t * (3 - 2 * t);
}

void sound_start(struct sound *s, float rate)
{
    memset(s, 0, sizeof *s);
    s->rate = rate;
    for (int i = 0; i < N; i++) {
        const float turn = (float)TAU, x = (float)i / (N - 1.0f);
        s->window[i] = 0.42f - 0.5f * cosf(turn * x) + 0.08f * cosf(2 * turn * x);     // Blackman
    }
    for (int k = 0; k < HALF; k++) {                           // exp(-2 pi i k / N)
        s->turn[k][0] = (float)cos(TAU * k / N);
        s->turn[k][1] = (float)-sin(TAU * k / N);
    }
    float cutoff = most(rumble * N / rate, 1);
    for (int i = 0; i < SOUND_BINS; i++) s->pass[i] = smoothstep(0.4f * cutoff, cutoff, (float)i);
}

// The spectrum of N real samples: they are taken as HALF complex ones, transformed, and the two halves are taken apart again.
// The result is in s->work, bins 0 to HALF.
static void transform(struct sound *s, const float *in)
{
    float (*z)[2] = s->work;
    for (unsigned i = 0; i < HALF; i++) {
        unsigned j = 0;
        for (int b = 0; b < BITS; b++) j |= (i >> b & 1) << (BITS - 1 - b);
        z[j][0] = in[2 * i] * s->window[2 * i];
        z[j][1] = in[2 * i + 1] * s->window[2 * i + 1];
    }
    for (int half = 1; half < HALF; half *= 2)
        for (int k = 0; k < half; k++) {
            const float *w = s->turn[k * (HALF / half)];
            for (int a = k; a < HALF; a += 2 * half) {
                int b = a + half;
                float re = z[b][0] * w[0] - z[b][1] * w[1], im = z[b][0] * w[1] + z[b][1] * w[0];
                z[b][0] = z[a][0] - re;
                z[b][1] = z[a][1] - im;
                z[a][0] += re;
                z[a][1] += im;
            }
        }
    z[HALF][0] = z[0][0] - z[0][1];
    z[0][0] += z[0][1];
    z[0][1] = z[HALF][1] = 0;
    for (int k = 1; k <= HALF / 2; k++) {
        int m = HALF - k;
        float er = 0.5f * (z[k][0] + z[m][0]), ei = 0.5f * (z[k][1] - z[m][1]);        // the even samples
        float or = 0.5f * (z[k][1] + z[m][1]), oi = 0.5f * (z[m][0] - z[k][0]);        // the odd ones, half a turn behind
        const float *w = s->turn[k];
        float tr = or * w[0] - oi * w[1], ti = or * w[1] + oi * w[0];
        z[k][0] = er + tr;
        z[k][1] = ei + ti;
        z[m][0] = er - tr;
        z[m][1] = ti - ei;
    }
}

static float limited(float dt) { return dt > 0 ? least(dt, 0.1f) : 0; }

void sound_hear(struct sound *s, const float newest[SOUND_WINDOW], float dt, struct sound_frame *out)
{
    dt = limited(dt);

    // loudness, on a spring that does not swing past its aim (KlakMath's CdsTween)
    static const float silence[N];
    float sum = 0;
    for (int i = 0; i < N; i++) sum += newest[i] * newest[i];
    if (!(sum < 1e9f)) sum = 0, newest = silence;              // broken numbers would stay in "smooth" for ever
    float aim = least(sqrtf(sum / N) * 4, 1);
    const float omega = 12, damp = 1 + 2 * dt * omega, hoo = dt * (omega * omega), hhoo = dt * hoo, inverse = 1 / (damp + hhoo);
    float level = (damp * s->level + dt * s->level_speed + hhoo * aim) * inverse;
    s->level_speed = (s->level_speed + hoo * (aim - s->level)) * inverse;
    s->level = level;
    level = most(level, 0);

    // up at once, down slowly
    if (aim > s->peak) s->peak = aim;
    else s->peak += (aim - s->peak) * (1 - expf(-1.4f * dt));

    transform(s, newest);
    float strongest = 0, total = 0;
    int at = 0;
    for (int i = 0; i < SOUND_BINS; i++) {
        double re = s->work[i][0], im = s->work[i][1];
        float m = (float)sqrt(re * re + im * im) / N * s->pass[i];
        s->smooth[i] = 0.62f * s->smooth[i] + (1 - 0.62f) * m;
        total += s->smooth[i];
        if (s->smooth[i] > strongest) {
            strongest = s->smooth[i];
            at = i;
        }
    }

    // the strongest tone: only one that stands out counts, and it moves slowly
    if (level > 0.03f && strongest > 6 * (total / SOUND_BINS) && strongest > 1e-5f) {
        float hz = (float)at * s->rate / N;
        s->peak_hz = s->peak_hz <= 0 ? hz : 0.82f * s->peak_hz + 0.18f * hz;
    } else if (level <= 0.02f) {
        s->peak_hz *= 0.90f;
        if (s->peak_hz < 1) s->peak_hz = 0;
    }

    // a voice: most of the energy from 120 to 3800 Hz, and a tone that a person can sing. It holds over the gap between two words.
    float width = s->rate / N, voiced = 0, all = 0;
    int low = (int)least(120 / width, HALF), high = (int)least(3800 / width, HALF);
    for (int i = low; i <= high; i++) voiced += s->smooth[i] * s->smooth[i];
    for (int i = 0; i < SOUND_BINS; i++) all += s->smooth[i] * s->smooth[i];
    s->voice_ratio = voiced / (all + 1e-12f);
    if (level > 0.05f && s->voice_ratio > 0.55f && s->peak_hz >= 90 && s->peak_hz <= 1000) s->hold = 0.6f;
    else s->hold = most(s->hold - dt, 0);
    s->voice += ((s->hold > 0 ? 1.0f : 0.0f) - s->voice) * (1 - expf(-5 * dt));

    unsigned low_sum = 0;
    for (int i = 0; i < SOUND_BARS; i++) {
        float db = 20 * log10f(most(s->smooth[i], 1e-10f));
        out->spectrum[i] = (unsigned char)(least(most((db - quietest) / (loudest - quietest), 0), 1) * 255);
    }
    for (int i = 1; i <= 16; i++) low_sum += out->spectrum[i];

    out->level = level;
    out->peak = most(s->peak, 0);
    out->bass = least((float)low_sum / 16 / 200, 1);
    out->voice = s->voice;
    out->peak_hz = s->peak_hz;
    out->speaking = s->hold > 0;
}

void sound_ease(struct sound *s, const struct sound_frame *heard, float dt, struct sound_frame *shown)
{
    const float part = 1 - expf(-limited(dt) / 0.06f), four[4] = { heard->level, heard->peak, heard->bass, heard->voice };
    float *e = s->eased;
    for (int i = 0; i < 4 + SOUND_BARS; i++) e[i] += ((i < 4 ? four[i] : (float)heard->spectrum[i - 4]) - e[i]) * part;
    *shown = *heard;
    shown->level = e[0];
    shown->peak = e[1];
    shown->bass = e[2];
    shown->voice = e[3];
    for (int i = 0; i < SOUND_BARS; i++) shown->spectrum[i] = (unsigned char)(e[4 + i] + 0.5f);
}

void sound_rest(struct sound *s, int held, float dt, float *rest, float *breath)
{
    dt = limited(dt);
    s->quiet = held || s->hold > 0 ? 0 : least(s->quiet + dt, 1);
    s->rest = s->quiet > 0.6f ? least(s->rest + dt / 0.5f, 1) : most(s->rest - dt / 0.15f, 0);     // the app waits 0.6 s, too
    s->breathing = s->rest > 0 ? fmodf(s->breathing + dt, 4) : 0;
    *rest = s->rest;
    *breath = s->rest * (0.5f - 0.5f * cosf(s->breathing * (float)(TAU / 4)));                      // it begins with breathing in
}
