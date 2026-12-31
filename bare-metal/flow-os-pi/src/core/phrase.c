// From the microphone's sound to phrases, in three parts: a filter that brings any microphone to 16000 Hz, something that knows a voice
// when it hears one, and the decision where a phrase begins and ends.
#include "phrase.h"
#include "phrase-net.h"
#include <math.h>
#include <stdbool.h>
#include <string.h>

#define PI 3.14159265358979323846
#define MS(x) ((x) / 10)                                       // in steps
enum { STEP = PHRASE_STEP, N = PHRASE_WINDOW, HALF = N / 2, BITS = 8, BANDS = PHRASE_BANDS, TAPS = PHRASE_TAPS };
_Static_assert(NET_IN == 2 * BANDS + 1, "this net wants other numbers than look() makes");
_Static_assert((int)NET_WIDE == PHRASE_WIDE && (int)NET_PAST == PHRASE_PAST, "phrase.h does not belong to phrase-net.h");

static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }

// ---- the filter: only what lies below 8000 Hz fits into 16000 samples a second. The rest would come back as other tones.

static double bessel(double x)                                 // I0, for the window of Kaiser
{
    double sum = 1, part = 1;
    for (int k = 1; k < 40; k++) part *= x / (2 * k) * x / (2 * k), sum += part;
    return sum;
}

// It is 2.67 ms long at any rate, so that its edge is always equally steep: 7000 Hz pass, 8900 do not. Longer or steeper, and 32 bits would
// not be enough for the loudest sound: the weights, whatever their sign, may add up to 2 at most (test/phrase.c looks after that). Below
// 32000 Hz they would add up to more, so there it is 8 samples shorter.
static void filter_start(struct phrase *p, unsigned rate)
{
    const bool few = rate < 32000;
    const double edge = few ? 7800 : 7900, steep = few ? 8.5 : 9;
    unsigned a = PHRASE_RATE, b = rate;
    while (b) {
        unsigned rest = a % b;
        a = b, b = rest;
    }
    p->up = (int)(PHRASE_RATE / a);
    p->down = (int)(rate / a);
    p->taps = rate == PHRASE_RATE ? 1 : ((int)(rate / 375) - 8 * few) & ~7;
    if (p->up > PHRASE_TURNS || p->taps > TAPS || rate < PHRASE_RATE) p->most = 0;     // no such microphone: it hears nothing
    if (!p->most || rate == PHRASE_RATE) return;
    p->have = p->taps / 2 - 1;                                 // silence before the first sample: that is where the filter's middle begins
    for (int turn = 0; turn < p->up; turn++) {
        double w[TAPS], sum = 0;
        int whole = 0, middle = p->taps / 2 - 1 + (2 * turn >= p->up);
        for (int k = 0; k < p->taps; k++) {
            double t = k - (p->taps / 2 - 1) - (double)turn / p->up, x = PI * 2 * edge / rate * t, side = t / (p->taps / 2);
            w[k] = (x ? sin(x) / x : 1) * bessel(steep * sqrt(side < 1 && side > -1 ? 1 - side * side : 0));
            sum += w[k];
        }
        for (int k = 0; k < p->taps; k++) whole += p->weight[turn][k] = (int16_t)floor(w[k] / sum * 32768 + 0.5);
        p->weight[turn][middle] = (int16_t)(p->weight[turn][middle] + 32768 - whole);  // a constant stays exactly what it is
    }
}

static int16_t filtered(const int16_t *x, const int16_t *weight, int taps)
{
    int32_t sum = 1 << 14;
    for (int b = 0; b < taps; b += 8)
        for (int k = b; k < b + 8; k++) sum += x[k] * weight[k];
    sum >>= 15;
    return (int16_t)(sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum);
}

static int wants(const struct phrase *p)                       // so many frames, and the current step of 10 ms is full
{
    return (p->turn + (STEP - 1 - p->filled) * p->down) / p->up + p->taps - p->have;
}

static bool fill(struct phrase *p)                             // true: it is full
{
    int16_t *to = p->room + p->steps * STEP;
    int at = 0;
    if (p->up == p->down) {
        memcpy(to + p->filled, p->old, (size_t)p->have * sizeof *to);
        p->filled += at = p->have;
    } else {
        for (; p->filled < STEP && at + p->taps <= p->have; p->filled++) {
            to[p->filled] = filtered(p->old + at, p->weight[p->turn], p->taps);
            p->turn += p->down;
            at += p->turn / p->up;
            p->turn %= p->up;
        }
    }
    p->have -= at;                                             // the rest is needed again for the next samples
    memmove(p->old, p->old + at, (size_t)p->have * sizeof *p->old);
    return p->filled == STEP;
}

// ---- is it a voice?

static void transform(struct phrase *p)                        // see sound.c: the same way, half as long
{
    float (*z)[2] = p->work;
    for (unsigned i = 0; i < HALF; i++) {
        unsigned j = 0;
        for (int b = 0; b < BITS; b++) j |= (i >> b & 1) << (BITS - 1 - b);
        z[j][0] = p->heard[2 * i] * p->window[2 * i];
        z[j][1] = p->heard[2 * i + 1] * p->window[2 * i + 1];
    }
    for (int half = 1; half < HALF; half *= 2)
        for (int k = 0; k < half; k++) {
            const float *w = p->turns[k * (HALF / half)];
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
        float er = 0.5f * (z[k][0] + z[m][0]), ei = 0.5f * (z[k][1] - z[m][1]);
        float or = 0.5f * (z[k][1] + z[m][1]), oi = 0.5f * (z[m][0] - z[k][0]);
        const float *w = p->turns[k];
        float tr = or * w[0] - oi * w[1], ti = or * w[1] + oi * w[0];
        z[k][0] = er + tr;
        z[k][1] = ei + ti;
        z[m][0] = er - tr;
        z[m][1] = ti - ei;
    }
}

// How much the last 32 ms are like themselves 2.5 to 14 ms earlier: a voice has a tone of 70 to 400 Hz, typing and wind have none
static float tone(const struct phrase *p)
{
    enum { FAR = 56 };
    float x[N / 4], best = 0;
    for (int i = 0; i < N / 4; i++) x[i] = p->heard[4 * i] + p->heard[4 * i + 1] + p->heard[4 * i + 2] + p->heard[4 * i + 3];
    for (int lag = 10; lag <= FAR; lag++) {
        float xy = 0, xx = 1, yy = 1;
        for (int i = FAR; i < N / 4; i++) xy += x[i] * x[i - lag], xx += x[i] * x[i], yy += x[i - lag] * x[i - lag];
        best = most(best, xy / sqrtf(xx * yy));
    }
    return best;
}

// What the net gets to see of the next 10 ms: how far each band is above its quiet moments, the shape of the spectrum, and whether there
// is a tone
static void look(struct phrase *p, const int16_t *x, unsigned char *loud, float in[NET_IN])
{
    enum { WHILE = 150 };                                      // steps, for the lowest level: it looks back for one to two times as long
    static const unsigned char edge[BANDS + 1] = {             // of the bands, times 31.25 Hz
        2, 4, 7, 10, 13, 17, 21, 25, 30, 35, 41, 47, 55, 62, 71, 81, 92, 104, 117, 131, 147, 165, 185, 206, 240,
    };
    float level[BANDS], mean = 0, all = 1;
    memmove(p->heard, p->heard + STEP, (N - STEP) * sizeof *p->heard);
    for (int i = 0; i < STEP; i++) p->heard[N - STEP + i] = x[i], all += (float)x[i] * x[i];
    *loud = (unsigned char)(6 * log2f(all));                   // half a dB each. The loudest there is: 224
    transform(p);
    for (int b = 0; b < BANDS; b++) {
        float sum = 0;
        for (int k = edge[b]; k < edge[b + 1]; k++) sum += p->work[k][0] * p->work[k][0] + p->work[k][1] * p->work[k][1];
        sum = sum / (float)(edge[b + 1] - edge[b]) + 1000;     // about what one bit of noise makes: digital silence is no miracle
        p->slow[b] = p->now ? p->slow[b] + 0.3f * (sum - p->slow[b]) : sum;
        const float slow = log2f(p->slow[b]);
        if (p->now % WHILE == 0) p->quiet[1][b] = p->now ? p->quiet[0][b] : slow, p->quiet[0][b] = slow;
        p->quiet[0][b] = least(p->quiet[0][b], slow);
        level[b] = log2f(sum);
        mean += level[b] / BANDS;
    }
    for (int b = 0; b < BANDS; b++) {
        in[b] = least(most((level[b] - least(p->quiet[0][b], p->quiet[1][b])) / 8, 0), 2);
        in[BANDS + b] = least(most((level[b] - mean) / 8, -1.5f), 1.5f);
    }
    in[2 * BANDS] = tone(p) * 2 - 1;
}

// Each number that goes in, times its weights, is added to all that come out: in this order a compiler can take four or eight at once
static void times(const signed char (*weight)[NET_WIDE], const float *in, int n, float out[NET_WIDE])
{
    memset(out, 0, NET_WIDE * sizeof *out);
    for (int k = 0; k < n; k++)
        for (int i = 0; i < NET_WIDE; i++) out[i] += (float)weight[k][i] * in[k];
}

// A step sees itself and older ones at growing distances. What is older than PHRASE_PAST steps is forgotten: nothing in here can get stuck
static float net(struct phrase *p, const float in[NET_IN])
{
    float x[NET_WIDE], y[NET_WIDE], (*past)[PHRASE_WIDE] = p->past;
    times(net_first, in, NET_IN, y);
    for (int i = 0; i < NET_WIDE; i++) x[i] = most(y[i] * net_first_scale[i] + net_first_plus[i], 0);
    for (int l = 0; l < NET_LAYERS; l++) {
        const unsigned apart = net_apart[l], at = p->now % (2 * apart);
        float *oldest = past[at];
        const float *old = past[(at + apart) % (2 * apart)];
        float z[NET_WIDE];
        for (int i = 0; i < NET_WIDE; i++) z[i] = net_deep[l][0][i] * oldest[i] + net_deep[l][1][i] * old[i] + net_deep[l][2][i] * x[i];
        memcpy(oldest, x, sizeof x);
        past += 2 * apart;
        times(net_wide[l], z, NET_WIDE, y);
        for (int i = 0; i < NET_WIDE; i++) x[i] += most(y[i] * net_wide_scale[l][i] + net_wide_plus[l][i], 0);
    }
    p->now++;
    float sum = net_last_plus;
    for (int i = 0; i < NET_WIDE; i++) sum += net_last[i] * x[i];
    return sum;
}

// The next 10 ms. How sure is it that somebody spoke NET_AHEAD steps before it? 128: as likely as not
static unsigned char hear(struct phrase *p, const int16_t *x, unsigned char *loud)
{
    float in[NET_IN];
    look(p, x, loud, in);
    return (unsigned char)(256 / (1 + expf(-net(p, in))) - 0.5f);
}

// ---- where a phrase begins and ends. What a step was is known only NET_AHEAD steps later.
#ifndef PHRASE_JUDGE
#define PHRASE_JUDGE hear                                      // test/fuzz-phrase.c puts something simpler there
#endif

enum {
    // A phrase begins when it was so sure (of 256) for 80 ms of the last half second: one short word is enough, a click is not
    SURE = 220, NEED = MS(80), LOOK = MS(500),
    // That misses 5 of 31 words that somebody said alone ("seven", "building"). Where a sound stands out from a quiet room, 30 dB above the
    // quietest moment of the last seconds, less is enough: 1 of the 31, and in ten places without a speaker it begins no more often
    CLEAR = 180, WORD = MS(60), OUT = 60,
    // The voice has begun before that, though, where it was only likely: from there on without a longer gap, as far back as
    // the sound is kept: the last two to three seconds
    LIKELY = 96, GAP = MS(500), BACK = MS(2000),
    STILL = 64,                                                // it goes on as long as there may be a voice
    // Of "loud", 69 dB below the loudest there is: nothing so faint begins a phrase. No engine finds words in it. But a phrase that has
    // begun may fade that far
    FAINT = 86,
    // People further away, or music, sound like a voice now and then, and there would never be a pause. But over the pause and MORE they
    // are quieter than the phrase was before, by LOWER dB at least, and the net is only VAGUE % as sure, 5 % more for each further dB.
    // Where it was DEEP dB quieter for a moment, or no louder than the room (NEAR dB above its quietest moment) for as long as AFTER, there is
    // silence between the words, and the pause alone decides. Without a look at the room, a last word that is said softly would be taken
    // for somebody else
    LOWER = 4, VAGUE = 20, DEEP = 18, NEAR = 3, MORE = MS(400),
    BEFORE = MS(PHRASE_BEFORE), AFTER = MS(PHRASE_AFTER),
    KEEP = NET_AHEAD + BACK + BEFORE, QUIET = KEEP + MS(1000)
};

static void forget(struct phrase *p, int steps)                // the oldest ones
{
    p->steps -= steps;
    p->last -= steps;
    p->first += (uint64_t)(steps * STEP);
    memmove(p->room, p->room + steps * STEP, (size_t)(p->steps * STEP + p->filled) * sizeof *p->room);
    memmove(p->voice, p->voice + steps, (size_t)p->steps);
    memmove(p->loud, p->loud + steps, (size_t)p->steps);
}

static int quietest(const struct phrase *p)                    // where to cut somebody who does not stop
{
    enum { WIDE = MS(80) };
    int best = p->steps, least_sum = 1 << 30;
    for (int at = p->steps / 2; at < p->steps - WIDE; at++) {
        int sum = 0;
        for (int i = at - WIDE; i <= at + WIDE; i++) sum += p->loud[i];
        if (sum <= least_sum) least_sum = sum, best = at;
    }
    return best;
}

static void measure(struct phrase *p)                          // the phrase as it is so far
{
    const int end = p->last + 1 + AFTER;
    p->samples = (end < p->steps ? end : p->steps) * STEP;
    p->silent = p->steps - NET_AHEAD - 1 > p->last ? (p->steps - 1 - p->last) * 10 : 0;
}

// The pause is long enough, but the last steps of it are not judged yet. Something louder than the pause was so far: somebody may go on,
// and in NET_AHEAD steps it is clear. Without this question a pause of 600 ms would already be one of 440.
static bool rises(const struct phrase *p, int judged)
{
    int before = 0, now = 0;
    // the voice fades for 100 ms
    for (int i = p->last + 1 + MS(100); i <= judged; i++) before = p->loud[i] > before ? p->loud[i] : before;
    for (int i = judged + 1; i < p->steps; i++) now = p->loud[i] > now ? p->loud[i] : now;
    return now > before + 6;                                   // 3 dB
}

// The step where whoever spoke to us has ended, though others still speak; 0: not yet
static int left(const struct phrase *p, int at)
{
    const int pause = (p->pause > 0 ? p->pause / 10 : 0) + MORE, from = at + 1 - pause, before = from - BEFORE;
    int sure = 0, surer = 0, loud = 0, louder = 0, five = 0, least = 5 * 255, room = 5 * 255, still = 0;
    // It has just begun; or it is over soon anyway, and somebody in a hurry has begun with what is there
    if (before < pause || p->silent >= PHRASE_AFTER) return 0;
    for (int i = 0; i < from; i++) {                           // the quietest 50 ms so far
        five += p->loud[i] - (i < 5 ? 0 : p->loud[i - 5]);
        if (i >= 4 && five < room) room = five;
    }
    five = 0;
    for (int i = BEFORE; i < from; i++) surer += p->voice[i], louder += p->loud[i];
    for (int i = from; i <= at; i++) {
        sure += p->voice[i], loud += p->loud[i];
        five += p->loud[i] - (i < from + 5 ? 0 : p->loud[i - 5]);
        if (i >= from + 4 && five < least) least = five;
        still += 5 * p->loud[i] <= room + 5 * 2 * NEAR;
    }
    const float was = (float)louder / (float)before, quieter = (was - (float)loud / (float)pause) / 2;       // "loud" counts half dB
    if (quieter < LOWER || was - (float)least / 5 > 2 * DEEP || still >= AFTER) return 0;
    return 100.0f * (float)sure * (float)before < (VAGUE + 5 * (quieter - LOWER)) * (float)surer * (float)pause ? from : 0;
}

static enum phrase_event ready(struct phrase *p, int ended)
{
    p->ended = ended;
    p->next = p->samples / STEP;
    p->open = false;
    return PHRASE_READY;
}

static enum phrase_event step(struct phrase *p)                // 10 ms more are in room
{
    const int now = p->steps++, at = now - NET_AHEAD;
    p->filled = 0;
    p->voice[now] = 0;
    const unsigned char sure = PHRASE_JUDGE(p, p->room + now * STEP, &p->loud[now]);
    if (at < 0) return PHRASE_NOTHING;
    p->voice[at] = p->loud[at] < FAINT && sure >= SURE ? SURE - 1 : sure;
    if (p->open) {
        if (p->voice[at] >= STILL) p->last = at;
        measure(p);
        if (p->silent && p->silent >= p->pause && ((at - p->last) * 10 >= p->pause || !rises(p, at))) return ready(p, p->silent);
        const int over = left(p, at);
        if (!over && p->steps < p->most) return PHRASE_GROWS;
        p->more = !over;
        const int end = over ? over : quietest(p);
        p->samples = (over ? over + AFTER + MS(150) : end) * STEP;
        return ready(p, (p->steps - end) * 10);
    }
    int voices = 0, clear = 0, quiet = 255, begin = at;
    for (int i = 0; i <= at; i++) quiet = p->loud[i] < quiet ? p->loud[i] : quiet;
    for (int i = at; i >= 0 && i > at - LOOK; i--) {
        voices += p->voice[i] >= SURE;
        clear += p->voice[i] >= CLEAR && p->loud[i] >= FAINT && p->loud[i] >= quiet + OUT;
    }
    if (voices >= NEED || clear >= WORD) {
        for (int i = at; i >= 0 && i > begin - GAP; i--) begin = p->voice[i] >= LIKELY ? i : begin;
        p->open = true;
        p->last = at;
        forget(p, begin > BEFORE ? begin - BEFORE : 0);
        measure(p);
        return PHRASE_BEGINS;
    }
    if (p->steps >= QUIET) forget(p, p->steps - KEEP);         // after a long pause, or a late phrase_end(), it can be many more at once
    return PHRASE_NOTHING;
}

// The last phrase was taken. true: it was cut, and the voice goes on
static bool tidy(struct phrase *p)
{
    if (!p->next) return false;
    const bool more = p->more;
    forget(p, p->next);
    p->next = p->more = 0;
    for (int i = 0; more && i < p->steps; i++)
        if (p->voice[i] >= STILL) p->open = true, p->last = i;
    if (p->open) measure(p);
    return p->open;
}

void phrase_start(struct phrase *p, unsigned rate, int16_t *room, int samples)
{
    memset(p, 0, sizeof *p);
    p->room = room;
    p->pause = 600;
    p->most = samples / STEP < PHRASE_STEPS ? samples / STEP : PHRASE_STEPS;
    if (p->most <= QUIET) p->most = 0;                         // too small: it hears nothing
    filter_start(p, rate);
    for (int i = 0; i < N; i++) p->window[i] = (float)(0.5 - 0.5 * cos(2 * PI * (i + 0.5) / N));
    for (int k = 0; k < HALF; k++) p->turns[k][0] = (float)cos(2 * PI * k / N), p->turns[k][1] = (float)-sin(2 * PI * k / N);
}

enum phrase_event phrase_hear(struct phrase *p, const int16_t (*from)[2], int frames, int *used)
{
    *used = 0;
    if (!p->most) {
        *used = frames;
        return PHRASE_NOTHING;
    }
    if (tidy(p)) return PHRASE_BEGINS;
    for (;;) {
        int n = wants(p);
        if (n > frames - *used) n = frames - *used;
        for (int i = 0; i < n; i++) p->old[p->have + i] = (int16_t)((from[*used + i][0] + from[*used + i][1]) >> 1);
        p->have += n;
        *used += n;
        if (!fill(p)) return p->open ? PHRASE_GROWS : PHRASE_NOTHING;
        const enum phrase_event e = step(p);
        if (e == PHRASE_BEGINS || e == PHRASE_READY) return e;
    }
}

enum phrase_event phrase_end(struct phrase *p)
{
    tidy(p);
    return p->open ? ready(p, p->silent) : PHRASE_NOTHING;
}
