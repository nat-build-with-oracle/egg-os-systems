// It begins to listen in the middle of a sentence, at any moment of it: is it told apart from a whole one? test/bars.sh
#include "../../flow-os-pi/src/core/phrase.h"
#include "../src/half.h"
#include <stdio.h>
#include <string.h>
#include <vector>
int main(void)
{
    enum { RATE = 48000, STEP = RATE / 100 };
    std::vector<short> in;
    for (short s; fread(&s, 2, 1, stdin) == 1;) in.push_back(s);
    in.insert(in.begin(), 3 * RATE, 0), in.insert(in.end(), 2 * RATE, 0);
    static int16_t place[PHRASE_RATE * 20]; static struct phrase p;
    double begins = 0, ends = 0, latest = 0; int cut = 0, before = 0, now = 0, after = 0, whole = 0, lost = 0;
    for (size_t from = 0; from + STEP <= in.size(); from += from ? 2 * STEP : 2 * RATE) {
        const double at = (double)from / RATE;                 // from here on it listens
        if (begins > 0 && at > ends) break;
        phrase_start(&p, RATE, place, PHRASE_RATE * 20);
        for (size_t k = from; k + STEP <= in.size(); k += STEP) {
            short frames[STEP][2]; bool ready = false;
            for (int i = 0; i < STEP; i++) frames[i][0] = frames[i][1] = in[k + (size_t)i];
            for (int done = 0, used; done < STEP && !ready; done += used) ready = phrase_hear(&p, frames + done, STEP - done, &used) == PHRASE_READY;
            if (!ready) continue;
            const double first = (double)p.first / PHRASE_RATE;
            if (begins <= 0) { begins = at + first + PHRASE_BEFORE / 1000., ends = begins + (double)p.samples / PHRASE_RATE - 0.8; break; }
            if (at < begins - 0.3) whole++, lost += half_after(&p);
            if (at < begins + 0.05) break;                     // nothing is missing
            cut++, before += p.first > 0, now += !half(&p), after += !half_after(&p);
            if (first > latest) latest = first;
            if (p.first > 0) printf("  cut %.2f s after its beginning: what is left begins %.2f s later\n", at - begins, first + PHRASE_BEFORE / 1000.);
            break;
        }
    }
    printf("the voice: %.2f to %.2f s. Cut at %d moments: %d passed as whole ones by the old rule, %d by half.h. The latest one begins %.2f s after the button\n", begins, ends, cut, before, now, latest + PHRASE_BEFORE / 1000.);
    printf("after an answer: %d of these %d pass as whole ones, and %d of %d are lost that begin 0.3 s or more after it listens\n", after, cut, lost, whole);
    const int bad = now + !cut + (after > cut / 20) + (!whole || lost);
    printf("%d BAD\n", bad);
    return bad;
}
