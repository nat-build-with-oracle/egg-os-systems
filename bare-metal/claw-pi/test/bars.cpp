// src/bars.h on this computer: a recorded sentence at several levels, over the noise of a room with a fan. test/bars.sh
#include "../../flow-os-pi/src/core/sound.h"
#include "../src/bars.h"
#include "noise.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>

int main(void)
{
    enum { RATE = 48000, BEFORE = 8 * RATE, AFTER = 4 * RATE };
    std::vector<short> in;                                     // 48000 Hz, one channel, from standard input
    for (short s; fread(&s, 2, 1, stdin) == 1;) in.push_back(s);
    if (in.size() < RATE) return 2;
    double sum = 0, n = 0;
    for (short s : in) if (abs(s) > 300) sum += (double)s * s, n++;
    const double loud = sqrt(sum / n) / 32768;                 // of the parts with a voice
    int bad = 0;
    printf("The highest bar of a voice, 0 to 255, in the middle of all moments with a voice, and without one (9 of 10 are lower)\n"
           "voice    fan |  Flow OS: voice  cut off  fan alone | bars.h: voice  cut off  fan alone  the fan gets 15 dB louder: quiet again after\n");
    for (const auto &[voice, room] : { std::pair{-50, -75}, {-30, -65}, {-10, -60}, {-2, -60}, {-25, -45}, {-25, -40}, {-25, -35}, {-10, -25} }) {
        static struct sound sound;
        static struct sound_frame f;
        static struct bars bars;
        memset(&bars, 0, sizeof bars), memset(&sound, 0, sizeof sound), sound_start(&sound, RATE);
        std::vector<float> clean(BEFORE);
        for (int k = 0; k < 2; k++) for (short s : in) clean.push_back((float)(s / 32768. / loud * pow(10, voice / 20.)));
        const size_t end = clean.size(), louder = end + AFTER, all = louder + 14 * RATE;
        clean.resize(all);
        std::vector<float> heard = fan(all);
        for (size_t i = 0; i < all; i++) heard[i] = clean[i] + heard[i] * (float)pow(10, (room + (i > louder ? 15 : 0)) / 20.), heard[i] = fmaxf(-1, fminf(1, heard[i]));
        std::vector<int> words[2], still[2];
        double again = 0;
        for (size_t at = SOUND_WINDOW; at < all; at += RATE / 60) {
            float window[SOUND_WINDOW];
            memcpy(window, &heard[at - SOUND_WINDOW], sizeof window);
            sound_hear(&sound, window, 1 / 60.f, &f);
            double e = 0;
            for (int i = 0; i < SOUND_WINDOW; i++) e += clean[at - SOUND_WINDOW + i] * clean[at - SOUND_WINDOW + i];
            const bool speaks = sqrt(e / SOUND_WINDOW) > pow(10, voice / 20.) / 2, alone = (at > 3 * RATE && at < BEFORE) || (at > end + RATE && at < louder);
            for (int k = 0; k < 2; k++) {
                if (k) bars_raise(&bars, f.spectrum, 1 / 60.f, 3, 81, false, 1);
                const int top = *std::max_element(f.spectrum + 3, f.spectrum + 82);
                if (speaks) words[k].push_back(top);
                else if (alone) still[k].push_back(top);
                else if (k && at > louder && top > 40) again = (double)(at - louder) / RATE;
            }
        }
        printf("%4d dB %4d |", voice, room);
        for (int k = 0; k < 2; k++) {
            std::sort(words[k].begin(), words[k].end()), std::sort(still[k].begin(), still[k].end());
            const int middle = words[k][words[k].size() / 2], quiet = still[k][still[k].size() * 9 / 10];
            const double cut = 100. * (double)std::count(words[k].begin(), words[k].end(), 255) / (double)words[k].size();
            printf("           %3d    %3.0f %%        %3d%s", middle, cut, quiet, k ? "" : " |");
            if (k) printf("  %18.1f s%s\n", again, middle < 120 || cut > 0 || quiet > 30 || again > 9 ? (bad++, "   BAD") : "");
        }
    }
    // The same, but it is known to be a voice: how long the lines are, in hundredths of the longest one, in the middle of all moments
    printf("\nHow long the lines of a voice are, of 100: the longest one, and all of them together. The fan is at -60 dB\n   voice |  as before  |  ten times  | together x | the fan alone, ten times\n");
    for (const int voice : { -45, -35, -25, -10 }) {
        double longest[2], together[2], alone = 0;
        for (int k = 0; k < 2; k++) {
            static struct sound sound; static struct sound_frame f; static struct bars bars;
            memset(&bars, 0, sizeof bars), memset(&sound, 0, sizeof sound), sound_start(&sound, RATE);
            const size_t all = BEFORE + in.size() + AFTER;
            std::vector<float> heard = fan(all);
            std::vector<double> top, sums;
            for (size_t i = 0; i < all; i++) heard[i] = heard[i] * (float)pow(10, -60 / 20.) + (i >= BEFORE && i < BEFORE + in.size() ? (float)(in[i - BEFORE] / 32768. / loud * pow(10, voice / 20.)) : 0);
            for (size_t at = SOUND_WINDOW; at < all; at += RATE / 60) {
                sound_hear(&sound, &heard[at - SOUND_WINDOW], 1 / 60.f, &f);
                double e = 0;
                for (size_t i = at - SOUND_WINDOW; i < at; i++) if (i >= BEFORE && i < BEFORE + in.size()) e += pow(in[i - BEFORE] / 32768. / loud, 2);
                const bool speaks = sqrt(e / SOUND_WINDOW) > 0.5;
                bars_raise(&bars, f.spectrum, 1 / 60.f, 3, 81, speaks, k ? 10 : 1);
                double most = 0, sum = 0;
                for (int i = 3; i < 82; i++) { const double l = pow(f.spectrum[i] / 255., 2) * 100; sum += l, most = l > most ? l : most; }
                if (speaks) top.push_back(most), sums.push_back(sum);
                else if (k && (at < BEFORE && at > 3 * RATE)) alone = most > alone ? most : alone;
            }
            std::sort(top.begin(), top.end()), std::sort(sums.begin(), sums.end());
            longest[k] = top[top.size() / 2], together[k] = sums[sums.size() / 2];
        }
        printf("%5d dB | %11.0f | %11.0f | %10.1f | %.0f%s\n", voice, longest[0], longest[1], together[1] / together[0], alone, longest[1] < 80 || longest[1] > 99.9 || alone > 3 ? (bad++, "   BAD") : "");
    }
    return bad ? 1 : 0;
}
