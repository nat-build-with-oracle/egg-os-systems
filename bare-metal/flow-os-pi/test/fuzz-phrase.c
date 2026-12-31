// Any sound in any pieces, with any room, at any rate, for two listeners: both must give the same phrases, whatever the pieces are, and
// never the same sound twice. The first byte says how: through all of it, or only through the part that decides where a phrase begins
// and ends. That one is a thousand times quicker, so it gets a copy of phrase.c in which the net is replaced by the sound itself: a loud
// step is a voice.
#include <stdint.h>
struct phrase;
static unsigned char simple(struct phrase *p, const int16_t *x, unsigned char *loud);
#define phrase_start quick_start
#define phrase_hear quick_hear
#define phrase_end quick_end
#define PHRASE_JUDGE simple
#include "../src/core/phrase.c"
#undef phrase_start
#undef phrase_hear
#undef phrase_end
#include "voice.h"
#include <stdio.h>
#include <stdlib.h>

void phrase_start(struct phrase *p, unsigned rate, int16_t *room, int samples);
enum phrase_event phrase_hear(struct phrase *p, const int16_t (*from)[2], int frames, int *used);
enum phrase_event phrase_end(struct phrase *p);

#define MUST(what) do { if (!(what)) { fprintf(stderr, "%s, line %d\n", #what, __LINE__); abort(); } } while (0)
enum { MOST = 60 * PHRASE_RATE, NOTES = 4000 };

static unsigned char simple(struct phrase *p, const int16_t *x, unsigned char *loud)
{
    (void)p, (void)hear;
    *loud = (unsigned char)(x[STEP / 2] >> 7 & 255);
    return (unsigned char)(x[STEP / 2] & 255);
}

static int16_t sound[MOST][2];
static int frames;

struct note { uint64_t is, first, sum, samples; };
struct listener { struct phrase p; int16_t *room; int samples, n; bool open; uint64_t end; struct note note[NOTES]; };

static void hears(struct listener *l, enum phrase_event is, int at, unsigned rate)
{
    MUST(is == PHRASE_NOTHING || is == PHRASE_BEGINS || is == PHRASE_GROWS || is == PHRASE_READY);
    if (is == PHRASE_BEGINS || is == PHRASE_NOTHING) MUST(!l->open);
    if (is == PHRASE_GROWS || is == PHRASE_READY) MUST(l->open);
    l->open = is == PHRASE_BEGINS || is == PHRASE_GROWS;
    if (is == PHRASE_NOTHING) return;
    MUST(l->p.samples > 0 && l->p.samples <= l->samples && l->p.samples <= 20 * PHRASE_RATE);
    MUST(l->p.silent >= 0 && l->p.silent <= 20000);
    MUST(l->p.first >= l->end);                                // never the same sound twice
    // and none that was not there yet
    MUST(l->p.first + (uint64_t)l->p.samples <= (uint64_t)at * PHRASE_RATE / rate + 1);
    if (is == PHRASE_GROWS) return;
    MUST(l->n < NOTES);
    struct note *n = &l->note[l->n++];
    *n = (struct note){ .is = (uint64_t)is };
    if (is != PHRASE_READY) return;
    l->end = l->p.first + (uint64_t)l->p.samples;
    n->first = l->p.first, n->samples = (uint64_t)l->p.samples;
    for (int i = 0; i < l->p.samples; i++) n->sum = n->sum * 1000003 + (uint16_t)l->room[i];
}

static void both(const uint8_t *cut, size_t cuts, unsigned rate, int samples, int pause, bool quick)
{
    static struct listener l[2];
    for (int k = 0; k < 2; k++) {
        memset(&l[k].p, k ? 0xff : 0, sizeof l[k].p);
        l[k].samples = samples, l[k].n = 0, l[k].open = false, l[k].end = 0;
        l[k].room = malloc((size_t)samples * sizeof *l[k].room + 1);
        MUST(l[k].room);
        (quick ? quick_start : phrase_start)(&l[k].p, rate, l[k].room, samples);
        l[k].p.pause = pause;
        int used, none = 0;
        for (int at = 0; at < frames; at += used) {
            int n = k ? 4800 : 1 + cut[(unsigned)at % cuts] * (cut[(unsigned)at / 7 % cuts] % 32 + quick * 20);
            if (n > frames - at) n = frames - at;
            enum phrase_event is = (quick ? quick_hear : phrase_hear)(&l[k].p, (const int16_t (*)[2])sound + at, n, &used);
            MUST(used >= 0 && used <= n);
            MUST(used == n || is == PHRASE_BEGINS || is == PHRASE_READY);
            MUST(used || ++none < NOTES);
            hears(&l[k], is, at + used, rate ? rate : 1);
        }
        const bool open = l[k].open, rest = !open && l[k].p.next && l[k].p.more;       // of a voice that was cut, and then no more sound came
        enum phrase_event is = (quick ? quick_end : phrase_end)(&l[k].p);
        MUST(is == PHRASE_READY || is == PHRASE_NOTHING);
        MUST((is == PHRASE_READY) == open || rest);
        l[k].open |= rest && is == PHRASE_READY;
        hears(&l[k], is, frames, rate ? rate : 1);
        MUST((quick ? quick_end : phrase_end)(&l[k].p) == PHRASE_NOTHING);
        free(l[k].room);
    }
    MUST(l[0].n == l[1].n && !memcmp(l[0].note, l[1].note, (size_t)l[0].n * sizeof *l[0].note));
}

static void decides(const uint8_t *d, size_t size)             // each two bytes are up to 0.64 s: how sure, how loud
{
    const int samples = d[0] * 1300 + 7, pause = d[1] < 200 ? d[1] * 6 : (d[1] - 202) * 400;          // or many seconds, or none at all
    const int times = d[1] < 200 ? 1 : 8;                      // and then up to 5 s, or few bytes would never get to the end of a pause
    frames = 0;
    for (const uint8_t *p = d + 2; p < d + size - 1 && frames <= MOST - 64 * times * STEP; p += 2)
        for (int steps = (1 + (p[1] & 63)) * times; steps--;)
            for (int i = 0; i < STEP; i++, frames++)
                sound[frames][0] = sound[frames][1] = (int16_t)(p[0] | ((p[1] >> 6) * 60 + steps % 7) << 7);
    both(d, size, PHRASE_RATE, samples, pause, true);
}

static void hears_all(const uint8_t *d, size_t size)
{
    static const unsigned rates[] = { 48000, 44100, 32000, 16000, 24000, 22050, 8000, 0 };
    static int16_t voice_at[VOICE];
    // rough is good enough here: the way up and down of ADPCM without its size of steps
    if (!voice_at[2000])
        for (int i = 1; i < VOICE; i++) voice_at[i] = (int16_t)((voice_at[i - 1] * 7 + ((voice[i * 2 / 3] & 31) - 16) * 700) / 8);
    const unsigned rate = rates[d[0] % 8];
    const int samples = 32000 + d[1] * 300, most = (int)rate * 4;
    uint32_t r = d[3] + 1u;
    frames = 0;
    for (const uint8_t *p = d + 3, *end = d + size; end - p >= 3 && frames < most; p += 3) {
        const int loud = 1 << (p[0] >> 4), kind = p[0] & 7, at = p[2] * 170;
        int n = p[1] * (p[0] & 8 ? 200 : 10);
        if (kind == 7 && n > (end - p - 3) / 4) n = (int)(end - p - 3) / 4;
        for (int i = 0; i < n && frames < most; i++, frames++) {
            r = r * 1664525 + 1013904223;
            int v = 0, w = 0;
            switch (kind) {
            case 0: break;
            case 1: v = w = (int)(r >> 16) - 32768; break;
            case 2: v = i / (p[2] + 1) % 2 ? 32767 : -32768, w = v; break;
            case 3: case 4: case 5: v = w = voice_at[(at + (int)((int64_t)i * PHRASE_RATE / rate)) % VOICE] * 16; break;
            case 6: v = 32767, w = -32768; break;
            case 7: v = (int16_t)(p[3 + 4 * i] | p[4 + 4 * i] << 8), w = (int16_t)(p[5 + 4 * i] | p[6 + 4 * i] << 8); break;
            }
            if (kind != 7) v = (int)((int64_t)v * loud / 32768), w = (int)((int64_t)w * loud / 32768);
            sound[frames][0] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            sound[frames][1] = (int16_t)(w > 32767 ? 32767 : w < -32768 ? -32768 : w);
        }
        if (kind == 7) p += 4 * n;
    }
    both(d + 3, size - 3, rate, samples, d[2] * 8, false);
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t size)
{
    if (size < 6) return 0;
    if (d[0] % 32) decides(d + 1, size - 1);
    else hears_all(d + 1, size - 1);
    return 0;
}
