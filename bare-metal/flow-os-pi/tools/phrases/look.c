// What phrase.c shows to its net, for the training in net.py: the same code, so that there is no difference between the two
#include "../../src/core/phrase.c"
#include <stdlib.h>

int look_at(const int16_t *x, int samples, float *out)         // 16000 Hz -> steps of 10 ms, NET_IN numbers for each
{
    static struct phrase p;
    static int16_t room[1];
    unsigned char loud;
    int n = 0;
    phrase_start(&p, PHRASE_RATE, room, 0);
    for (; (n + 1) * STEP <= samples; n++, p.now++) look(&p, x + n * STEP, &loud, out + n * NET_IN);
    return n;
}

int hear_all(const int16_t *x, int samples, unsigned char *out)                        // what the net in phrase-net.h says to it
{
    static struct phrase p;
    static int16_t room[1];
    unsigned char loud;
    int n = 0;
    phrase_start(&p, PHRASE_RATE, room, 0);
    for (; (n + 1) * STEP <= samples; n++) out[n] = hear(&p, x + n * STEP, &loud);
    return n;
}
