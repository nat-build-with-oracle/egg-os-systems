// Does Flow OS find a sentence beside a fan, and its beginning? ../flow-os-pi/src/core/phrase.c on this computer, unfiltered as on the Pi. test/bars.sh
#include "../../flow-os-pi/src/core/phrase.h"
#include "noise.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void)
{
    enum { RATE = 48000, BEFORE = 12 * RATE };
    std::vector<short> in;
    for (short s; fread(&s, 2, 1, stdin) == 1;) in.push_back(s);
    double sum = 0, n = 0;
    for (short s : in) if (abs(s) > 300) sum += (double)s * s, n++;
    const double loud = sqrt(sum / n) / 32768;
    double first = 0; int bad = 0;
    printf("voice    fan | sentences  begins too late by  ends too early by | false ones: fan alone, on, 15 dB louder\n");
    double begin0 = 0, end0 = 0;
    for (const auto &[voice, room] : { std::pair{-25, -90}, {-25, -50}, {-25, -45}, {-25, -40}, {-25, -35}, {-25, -30}, {-45, -65}, {-45, -60}, {-45, -55} }) {
        const size_t end = BEFORE + in.size(), all = end + 20 * RATE;
        std::vector<float> a = fan(all);
        static short frames[RATE / 100][2]; static int16_t place[PHRASE_RATE * 20]; static struct phrase p;
        phrase_start(&p, RATE, place, PHRASE_RATE * 20);
        int right = 0, wrong = 0; double begin = 0, over = 0;
        for (size_t at = 0; at + RATE / 100 <= all; at += RATE / 100) {
            for (int i = 0; i < RATE / 100; i++) {
                const size_t k = at + i;
                const double r = k < 4 * RATE ? 1e-4 : pow(10, (room + (k > end + 8 * RATE ? 15 : 0)) / 20.);          // it is switched on after 4 s
                double s = a[k] * r + (k >= BEFORE && k < end ? in[k - BEFORE] / 32768. / loud * pow(10, voice / 20.) : 0);
                s = s > 1 ? 1 : s < -1 ? -1 : s;
                frames[i][0] = frames[i][1] = (short)lrint(s * 32767);
            }
            for (int done = 0, used; done < RATE / 100; done += used) {
                const enum phrase_event e = phrase_hear(&p, frames + done, RATE / 100 - done, &used);
                if (e != PHRASE_READY) continue;
                const double b = (double)p.first / PHRASE_RATE, z = b + (double)p.samples / PHRASE_RATE;
                if (z > BEFORE / RATE && b < (double)end / RATE) { if (!right++) begin = b; over = z; } else wrong++;
            }
        }
        if (!first) first = 1, begin0 = begin, end0 = over;
        printf("%4d dB %4d | %9d  %15.2f s  %15.2f s | %d%s\n", voice, room, right, begin - begin0, end0 - over, wrong, right != 1 || begin - begin0 > 0.3 || end0 - over > 0.3 || wrong ? (bad++, "   BAD") : "");
    }
    printf("%d BAD\n", bad);
    return bad ? 1 : 0;
}
