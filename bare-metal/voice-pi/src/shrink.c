// From the 48000 frames of the HAT to 16000 samples of one channel, with the filter of Flow OS and not a copy of it: phrase.c keeps it to itself, so all of it stands in here
#include "phrase.c"
#include "shrink.h"

static struct phrase filter;
static int16_t mono[TAPS + 3 * SHRINK_MOST];

void shrink_start(void)
{
    filter.most = 1;
    filter_start(&filter, 48000);
}

void shrink(int16_t *to, int samples, const int16_t (*from)[2], int frames, int first)
{
    const int before = TAPS / 2 - 1;                           // the middle of the filter lies over the frame. Outside of the phrase it is silent
    if (samples > SHRINK_MOST) samples = SHRINK_MOST;
    const int n = TAPS + 3 * (samples - 1);
    for (int i = 0; i < n; i++) {
        const int at = 3 * first - before + i;
        mono[i] = at < 0 || at >= frames ? 0 : (int16_t)((from[at][0] + from[at][1]) >> 1);
    }
    for (int i = 0; i < samples; i++) to[i] = filtered(mono + 3 * i, filter.weight[0], TAPS);
}

void shrink_wipe(void) { memset(mono, 0, sizeof mono); }
