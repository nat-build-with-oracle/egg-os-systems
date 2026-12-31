// Is it only the second half of a sentence? Somebody was speaking already when it began to listen: after the button, or while the HAT was getting ready.
// The beginning is missing then, and without it an order may say the opposite. If the button came between two words, the voice begins a little later: until a
// pause is as long as the one that ends a sentence, what comes belongs to the sentence before it.
#pragma once

static inline bool half(const struct phrase *p) { return p->first < (uint64_t)(PHRASE_RATE / 1000 * (600 + 200 - PHRASE_BEFORE)); }        // 600: see phrase.h, pause

// The same when it was deaf because it has just spoken: whoever answers does so at once, and 0.8 s would take their first sentence away. So the loudness decides,
// which is there from the first 10 ms on; the net needs some 0.2 s. A whole sentence has 0.2 s before it that are 18 dB below its loud parts. Of 580 moments in five
// sentences, with and without a fan, where it began to listen in the middle, 15 pass as whole. In a room that is louder than that the rule above counts
static inline bool half_after(const struct phrase *p)
{
    enum { BELOW = 2 * 18, CLEAR = 200 };                      // "loud" counts half dB; ms
    const int n = p->samples / PHRASE_STEP;
    if (p->first >= (uint64_t)(PHRASE_RATE / 1000 * (600 + 200 - PHRASE_BEFORE))) return false;
    int many[256] = { }, top = 255, at = 0;
    for (int i = 0; i < n; i++) many[p->loud[i]]++;
    for (int above = 0; top > 0 && (above += many[top]) <= n / 5; ) top--;             // a fifth of it is louder
    while (at + 1 < n && !(p->loud[at] > top - BELOW && p->loud[at + 1] > top - BELOW)) at++;
    return p->first / (PHRASE_RATE / 1000) + (uint64_t)at * 10 < CLEAR;
}
