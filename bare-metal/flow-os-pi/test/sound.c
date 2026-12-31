// sound.c against the original analysis, flowengine-wgpu/src/dsp.rs: sound-original.h has what that made of the same signals.
//   sound             the test
//   sound write FILE  the signals, for sound-original.rs, which makes sound-original.h of them
#include "../src/core/sound.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef ORIGINAL
#define ORIGINAL "sound-original.h"
#endif
#include ORIGINAL

#define TAU 6.283185307179586
enum { MORE = 48000 * 4 };
static const struct { const char *name; float rate; int frames, step; float dt; } signals[] = {
    { "silence", 48000, 30, 800, 1.0f / 60 },
    { "sweep from 40 to 20000 Hz", 48000, 180, 800, 1.0f / 60 },
    { "words with gaps", 48000, 200, 800, 1.0f / 60 },
    { "words, 44100 Hz, 25 pictures a second", 44100, 90, 1764, 0.04f },
    { "clipped tone of 440 Hz", 48000, 60, 800, 1.0f / 60 },
    { "single loud peaks", 48000, 150, 800, 1.0f / 60 },
    { "noise", 48000, 90, 800, 1.0f / 60 },
    { "noise at the lower end of the scale", 48000, 60, 800, 1.0f / 60 },
    { "a hum of 50 Hz, off the middle", 48000, 60, 800, 1.0f / 60 },
    { "everything at its loudest", 48000, 40, 800, 1.0f / 60 },
    { "a tone of 1500 Hz that ends, uneven pictures", 48000, 120, 800, 0 },
    { "16000 Hz, words", 16000, 90, 267, 1.0f / 60 },
};
enum { SIGNALS = sizeof signals / sizeof *signals };

static uint32_t random_state;
static double noise(void)                                      // -1..1, the same on every computer
{
    random_state = random_state * 1664525 + 1013904223;
    return (double)(int32_t)random_state / 2147483648.0;
}

static double word(double t, double pitch)                     // overtones of a voice, louder at the formants, four words a second
{
    double sum = 0, loud = sin(TAU * 1.9 * t), part = fmod(t, 1.7);
    if (loud < 0 || part > 1.2) return 0;                      // a gap, and a longer one
    pitch *= 1 + 0.15 * sin(TAU * 0.7 * t);
    for (int k = 1; k < 24; k++) {
        double f = pitch * k, form = 0;
        static const double at[] = { 500, 1500, 2600, 3600 }, width[] = { 260, 380, 500, 700 }, much[] = { 1, 0.8, 0.55, 0.3 };
        for (int j = 0; j < 4; j++) form += much[j] * exp(-pow((f - at[j]) / width[j], 2));
        sum += (0.1 + form) / 12 * sin(TAU * f * t);
    }
    return loud * sum;
}

static void make(int which, float *x)                          // MORE samples, as a sound card gives them: 16 bits
{
    double phase = 0, rate = signals[which].rate;
    random_state = 1;
    for (int i = 0; i < MORE; i++) {
        double t = i / rate, v = 0;
        switch (which) {
        case 1: phase += 40 * pow(500, t / 3) / rate; v = 0.4 * sin(TAU * phase); break;
        case 2: v = word(t, 140) + 0.002 * noise(); break;
        case 3: v = word(t, 230) + 0.001 * noise(); break;
        case 4: v = 5 * sin(TAU * 440 * t); break;
        case 5: v = i % 12000 < 3 ? 1 : i % 12000 < 40 ? 0.3 * noise() : 0; break;
        case 6: v = 0.2 * noise(); break;
        case 7: v = 0.004 * noise(); break;
        case 8: v = 0.3 + 0.3 * sin(TAU * 50 * t); break;
        case 9: v = noise() > 0 ? 2 : -2; break;
        case 10: v = t < 0.8 ? 0.2 * sin(TAU * 1500 * t) : 0; break;
        case 11: v = word(t, 180); break;
        }
        v = floor(v * 32768 + 0.5);
        x[i] = (float)((v > 32767 ? 32767 : v < -32768 ? -32768 : v) / 32768);
    }
}

static float dt_of(int which, int frame)
{
    static const float uneven[] = { 0.0166f, 0.0333f, 0.0f, 0.1f, 0.0071f };
    return signals[which].dt > 0 ? signals[which].dt : uneven[frame % 5];
}

static void window(const float *x, int which, int frame, float newest[SOUND_WINDOW])           // the last samples; before them: silence
{
    int end = (frame + 1) * signals[which].step;
    for (int i = 0; i < SOUND_WINDOW; i++) newest[i] = end - SOUND_WINDOW + i < 0 ? 0 : x[end - SOUND_WINDOW + i];
}

static int failed;

static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "ok" : "FAILED", what);
    failed |= !ok;
}

static int hex(const char *s)
{
    char two[3] = { s[0], s[1], 0 };
    return (int)strtol(two, NULL, 16);
}

static float far(float a, float b) { return fabsf(a - b); }

static void test_original(int which)
{
    float *x = malloc(MORE * sizeof *x), newest[SOUND_WINDOW], worst = 0, worst_hz = 0;
    struct sound *s = malloc(sizeof *s);
    struct sound_frame f;
    int frames = 0, bytes = 0, more = 0, speaking = 0;
    make(which, x);
    sound_start(s, signals[which].rate);
    const int count = sizeof originals / sizeof *originals;
    int o = 0;
    while (o < count && originals[o].signal != which) o++;
    for (int frame = 0; frame < signals[which].frames; frame++) {
        window(x, which, frame, newest);
        sound_hear(s, newest, dt_of(which, frame), &f);
        if (o == count || originals[o].signal != which || originals[o].frame != frame) continue;
        worst = fmaxf(worst, fmaxf(far(f.level, originals[o].level), far(f.peak, originals[o].peak)));
        worst = fmaxf(worst, fmaxf(far(f.bass, originals[o].bass), far(f.voice, originals[o].voice)));
        worst_hz = fmaxf(worst_hz, far(f.peak_hz, originals[o].peak_hz));
        speaking += f.speaking != originals[o].speaking;
        for (int i = 0; i < SOUND_BARS; i++) {
            int b = abs(f.spectrum[i] - hex(originals[o].spectrum + 2 * i));
            bytes += b > 0;
            more += b > 1;
        }
        frames++;
        o++;
    }
    char what[200];
    snprintf(what, sizeof what, "%s: %d pictures, off by %.1e at most, %.1e Hz; %d of %d bytes by 1, %d by more", signals[which].name,
             frames, worst, worst_hz, bytes, frames * SOUND_BARS, more);
    check(frames > 0 && worst < 1e-5f && worst_hz < 0.01f && !speaking && !more && bytes <= frames * SOUND_BARS / 500, what);
    free(x);
    free(s);
}

static void test_rest(void)
{
    static struct sound s, before;
    struct sound_frame f;
    float newest[SOUND_WINDOW];
    int bad = 0;
    // broken numbers must not stay for ever: a microphone cannot send them, but a mistake elsewhere could
    sound_start(&s, 48000);
    for (int frame = 0; frame < 200; frame++) {
        for (int i = 0; i < SOUND_WINDOW; i++) newest[i] = 0.3f * sinf((float)i * 0.06f);
        if (frame < 3) newest[5] = frame == 0 ? NAN : frame == 1 ? INFINITY : 1e30f;
        sound_hear(&s, newest, 1.0f / 60, &f);
        const float all[] = { f.level / 1.5f, f.peak, f.bass, f.voice };
        for (int i = 0; i < 4 && frame > 2; i++) bad += !(all[i] >= 0 && all[i] <= 1);
    }
    check(!bad && f.speaking && f.voice > 0.9f && f.level > 0.8f, "after broken samples it hears again");
    sound_start(&s, 48000);
    for (int i = 0; i < SOUND_WINDOW; i++) newest[i] = 0.5f;
    sound_hear(&s, newest, NAN, &f);
    before = s;
    sound_hear(&s, newest, -1, &f);
    check(f.level == before.level && f.peak == 1, "no time, or a time that goes back, moves nothing but the peak");
    sound_hear(&s, newest, 1000, &f);
    float once = f.level;
    s = before;
    sound_hear(&s, newest, 0.1f, &f);
    check(once == f.level, "a long pause counts as 0.1 s");
}

static void test_ease(void)                                    // FlowSmoother.step: x + (y - x) * (1 - exp(-dt / 0.06)), dt from 0 to 0.1
{
    static const float dts[] = { 0.0166f, 0.0333f, 0, 0.004f, 0.5f, -1, NAN };
    static struct sound s;
    struct sound_frame heard, shown;
    double eased[4 + SOUND_BARS] = { 0 }, worst = 0;
    int bytes = 0;
    random_state = 7;
    sound_start(&s, 48000);
    for (int frame = 0; frame < 700; frame++) {
        if (frame % 9 == 0) {                                  // now and then something else is heard
            heard = (struct sound_frame){ .peak_hz = (float)frame, .speaking = frame & 1 };
            float *four = &heard.level;
            for (int i = 0; i < 4; i++) four[i] = (float)fabs(noise());
            for (int i = 0; i < SOUND_BARS; i++) heard.spectrum[i] = (unsigned char)(127.5 + 127.5 * noise());
        }
        const float dt = dts[frame % 7];
        const double part = 1 - exp(-(dt > 0 ? dt < 0.1f ? dt : 0.1 : 0) / 0.06);
        sound_ease(&s, &heard, dt, &shown);
        const float in[4] = { heard.level, heard.peak, heard.bass, heard.voice };
        const float out[4] = { shown.level, shown.peak, shown.bass, shown.voice };
        for (int i = 0; i < 4 + SOUND_BARS; i++) {
            eased[i] += ((i < 4 ? in[i] : heard.spectrum[i - 4]) - eased[i]) * part;
            if (i < 4) worst = fmax(worst, fabs(out[i] - eased[i]));
            else bytes += fabs(shown.spectrum[i - 4] - eased[i]) > 0.501;
        }
        bytes += shown.peak_hz != heard.peak_hz || shown.speaking != heard.speaking;
    }
    check(worst < 1e-5 && !bytes, "the voice box eases what it shows, as the app does");
    for (int frame = 0; frame < 60; frame++) sound_ease(&s, &heard, 1.0f / 60, &shown);
    check(!memcmp(shown.spectrum, heard.spectrum, sizeof heard.spectrum), "and after a second it is there");
}

static void test_still(void)                                   // the voice box: words, 11 s of silence, a key held for 1 s, silence
{
    const float dt = 1.0f / 60;
    float *x = malloc(MORE * sizeof *x), newest[SOUND_WINDOW] = { 0 }, rest, breath, since = 0, was[2] = { 0 }, seen[2] = { 1, 0 };
    struct sound *s = malloc(sizeof *s);
    struct sound_frame f;
    int early = 0, wrong = 0, jumps = 0, moving = 0;
    make(2, x);
    sound_start(s, 48000);
    for (int frame = 0; frame < 1100; frame++) {
        const bool held = frame >= 900 && frame < 960;
        if (frame < 200) window(x, 2, frame, newest);
        else memset(newest, 0, sizeof newest);
        sound_hear(s, newest, dt, &f);
        sound_rest(s, held, dt, &rest, &breath);
        since = held || f.speaking ? 0 : since + dt;
        const float want = fminf(fmaxf((since - 0.6f) / 0.5f, 0), 1), wave = 0.5f - 0.5f * cosf((float)TAU / 4 * (since - 0.6f));
        if (since > 0) wrong += far(rest, want) > 0.04f || far(breath, want * wave) > 0.05f;
        else moving += rest > 0;
        early += frame < 200 && frame > 40 && rest > 0;        // not between two words
        jumps += rest - was[0] > 0.034f || was[0] - rest > 0.112f || far(breath, was[1]) > 0.112f;
        if (rest == 1) seen[0] = fminf(seen[0], breath), seen[1] = fmaxf(seen[1], breath);
        was[0] = rest, was[1] = breath;
    }
    check(!early && !wrong && seen[0] < 0.001f && seen[1] > 0.999f, "0.6 s after a voice the voice box comes to rest, and breathes in 4 s");
    check(!jumps && moving > 0 && moving < 10, "it moves again within 0.15 s when a key is held, and nothing jumps");
    sound_rest(s, 0, NAN, &rest, &breath);
    sound_rest(s, 0, -1, &rest, &breath);
    check(rest == was[0] && far(breath, was[1]) < 1e-6f, "no time, or a time that goes back: it stays as it is");
    free(x);
    free(s);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "write")) {              // for each signal: rate, number of pictures; for each: dt, the samples
        FILE *to = fopen(argv[2], "wb");
        float *x = malloc(MORE * sizeof *x), newest[SOUND_WINDOW];
        for (int which = 0; which < SIGNALS; which++) {
            float head[2] = { signals[which].rate, (float)signals[which].frames };
            fwrite(head, 4, 2, to);
            make(which, x);
            for (int frame = 0; frame < signals[which].frames; frame++) {
                float dt = dt_of(which, frame);
                window(x, which, frame, newest);
                fwrite(&dt, 4, 1, to);
                fwrite(newest, 4, SOUND_WINDOW, to);
            }
        }
        free(x);
        return fclose(to);
    }
    for (int which = 0; which < SIGNALS; which++) test_original(which);
    test_rest();
    test_ease();
    test_still();
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
