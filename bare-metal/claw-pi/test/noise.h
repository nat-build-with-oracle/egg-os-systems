// A room for the tests: noise that falls with the pitch, and a fan with its tones. Always the same one
#pragma once
#include <math.h>
#include <vector>
struct noise {
    unsigned seed = 1; float slow = 0, slower = 0; double turn = 0, sway = 0;
    float white() { seed = seed * 1664525 + 1013904223; return (float)(int)seed / 2147483648.f; }
    float next()                                               // about 1 on average (rms), 48000 a second
    {
        const float w = white();
        slow += 0.08f * (w - slow), slower += 0.008f * (w - slower);
        sway += 6.2832 * 0.4 / 48000, turn += 6.2832 * (118 + 1.5 * sin(sway)) / 48000;
        const double tones = sin(turn) + 0.6 * sin(2 * turn) + 0.35 * sin(3 * turn) + 0.2 * sin(5 * turn);
        return (float)(0.45 * w + 3.2 * slow + 5 * slower + 0.45 * tones) * 1.05f;
    }
};
static inline std::vector<float> fan(size_t n)
{
    noise r; std::vector<float> a(n); double e = 0;
    for (float &s : a) s = r.next(), e += (double)s * s;
    for (float &s : a) s /= (float)sqrt(e / (double)n);
    return a;
}
