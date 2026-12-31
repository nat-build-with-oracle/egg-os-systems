// From sound to what the network hears: every 10 ms the loudness in bands that are narrow for low tones and wide for high ones ("mel").
#include "ears-in.h"
#include <math.h>
#include <string.h>

enum { N = 512, H = N / 2 };                                   // samples of a window; it is transformed as H complex numbers

void mel_start(struct mel *m, const struct network *net)
{
    for (int i = 0; i < N; i++) {
        const double turn = 6.283185307179586476925287 * i / N;
        m->turn[i][0] = (float)cos(turn);
        m->turn[i][1] = (float)-sin(turn);
    }
    for (int b = 0; b < net->mels; b++) {
        const float *band = net->bands + b * (H + 1);
        int from = 0, to = H + 1;
        while (from < to && band[from] == 0) from++;
        while (to > from && band[to - 1] == 0) to--;
        m->from[b] = (int16_t)from;
        m->to[b] = (int16_t)to;
    }
}

// Fourier transform of H = 4^4 complex numbers, four at a time, without putting them into another order first (Stockham): from a to a
static void transform(const struct mel *m, float (*a)[2], float (*b)[2])
{
    for (int n = H, s = 1; n > 1; n /= 4, s *= 4) {
        const int q = n / 4;
        for (int p = 0; p < q; p++) {
            const float *w1 = m->turn[2 * p * s], *w2 = m->turn[4 * p * s % N], *w3 = m->turn[6 * p * s % N];
            for (int i = 0; i < s; i++) {
                const float *z0 = a[i + s * p], *z1 = a[i + s * (p + q)], *z2 = a[i + s * (p + 2 * q)], *z3 = a[i + s * (p + 3 * q)];
                const float r0 = z0[0] + z2[0], i0 = z0[1] + z2[1], r1 = z0[0] - z2[0], i1 = z0[1] - z2[1];
                const float r2 = z1[0] + z3[0], i2 = z1[1] + z3[1], r3 = z1[1] - z3[1], i3 = z3[0] - z1[0];                    // times -i
                float *o = b[i + 4 * s * p];
                o[0] = r0 + r2, o[1] = i0 + i2;
                const float c1r = r1 + r3, c1i = i1 + i3, c2r = r0 - r2, c2i = i0 - i2, c3r = r1 - r3, c3i = i1 - i3;
                o[2 * s] = c1r * w1[0] - c1i * w1[1], o[2 * s + 1] = c1r * w1[1] + c1i * w1[0];
                o[4 * s] = c2r * w2[0] - c2i * w2[1], o[4 * s + 1] = c2r * w2[1] + c2i * w2[0];
                o[6 * s] = c3r * w3[0] - c3i * w3[1], o[6 * s + 1] = c3r * w3[1] + c3i * w3[0];
            }
        }
        float (*other)[2] = a;
        a = b, b = other;
    }
}

// What each band gets added before the logarithm: what is quieter than that looks like silence. The networks have learned with one number
// for it, and read voices of -24 to -44 dB equally well; at -64 dB they begin to lose words, at -84 dB they make twice as many mistakes.
// So a phrase below ENOUGH is made as loud as that. Its sound can stay as it is: with g times the sound a band has log(g * g * x + guard)
// = log(g * g) + log(x + guard / (g * g)), and mel_level takes the first part away again. Louder phrases are left alone: to make them
// as quiet as that gained nothing
float mel_guard(const struct network *net, const int16_t *sound, int samples)
{
    static const double ENOUGH = 0.005011872336272722 * 32768; // -46 dB: 10^(-46 / 20) of the largest number that a sample can have
    uint64_t squares = 0;
    int64_t sum = 0;
    for (int i = 0; i < samples; i++) squares += (uint64_t)((int32_t)sound[i] * sound[i]), sum += sound[i];
    const double mean = (double)sum / samples, power = ((double)squares / samples - mean * mean) / (ENOUGH * ENOUGH);
    if (power < 1e-9) return net->guard * 1e-9f;               // nothing at all: the logarithm of 0 is no number
    return power < 1 ? net->guard * (float)power : net->guard;
}

// The logarithms of all bands around sample t * hop. room: 4 * N floats
void mel_frame(const struct mel *m, const struct network *net, float guard, const int16_t *sound, int samples, int t, float *to,
               float *room)
{
    float (*z)[2] = (float (*)[2])(void *)room, power[H + 1];
    const int start = t * net->hop - H;
    for (int i = 0; i < N; i++) {
        const int at = start + i;
        float x = at >= 0 && at < samples ? (float)sound[at] / 32768 : 0;
        if (at > 0 && at < samples) x -= net->emphasis * ((float)sound[at - 1] / 32768);               // high tones count more
        room[i] = x * net->window[i];
    }
    transform(m, z, z + H);
    // z is the spectrum of the even samples plus i times that of the odd ones: take them apart, and put them together as they belong
    power[0] = (z[0][0] + z[0][1]) * (z[0][0] + z[0][1]);
    power[H] = (z[0][0] - z[0][1]) * (z[0][0] - z[0][1]);
    for (int k = 1; k <= H / 2; k++) {
        const float *a = z[k], *b = z[H - k], *w = m->turn[k];
        const float er = 0.5f * (a[0] + b[0]), ei = 0.5f * (a[1] - b[1]), or = 0.5f * (a[1] + b[1]), oi = 0.5f * (b[0] - a[0]);
        const float tr = or * w[0] - oi * w[1], ti = or * w[1] + oi * w[0];
        power[k] = (er + tr) * (er + tr) + (ei + ti) * (ei + ti);
        power[H - k] = (er - tr) * (er - tr) + (ti - ei) * (ti - ei);
    }
    for (int b = 0; b < net->mels; b++) {
        const float *band = net->bands + b * (H + 1);
        float sum = 0;
        for (int k = m->from[b]; k < m->to[b]; k++) sum += band[k] * power[k];
        to[b] = logf(sum + guard);
    }
}

// Each band: minus its mean over the phrase, divided by its deviation. So it does not matter how loud somebody speaks
void mel_level(float *mel, int frames, int mels, float spread, int from, int to)
{
    float mean[128] = { 0 }, scale[128] = { 0 };
    for (int t = 1; t < frames; t++)                           // against the first one: exact if nothing changes, as in silence
        for (int b = from; b < to; b++) mean[b] += mel[t * mels + b] - mel[b];
    for (int b = from; b < to; b++) mean[b] = mel[b] + mean[b] / (float)frames;
    for (int t = 0; t < frames; t++)
        for (int b = from; b < to; b++) {
            const float x = mel[t * mels + b] -= mean[b];
            scale[b] += x * x;
        }
    for (int b = from; b < to; b++) scale[b] = 1 / (__builtin_sqrtf(scale[b] / (float)(frames - 1)) + spread);
    for (int t = 0; t < frames; t++)
        for (int b = from; b < to; b++) mel[t * mels + b] *= scale[b];
}
