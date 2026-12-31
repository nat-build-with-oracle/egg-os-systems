// The button is held: what the microphones of the HAT give goes into the memory. It is let go: that was a phrase, and it waits for send.cpp.
#include "pi.h"
#include "shrink.h"
#include <circle/synchronize.h>
#include <math.h>
#include <string.h>

enum { FRAMES = 48000 * LONGEST, WAITING = 3, LATE = 960, SHORTEST = 48000 / 5 };      // LATE: frames, 20 ms: an interrupt may come so late. SHORTEST: a touch is no phrase

static struct take is;
static int16_t (*frames)[2];                                   // the phrase that is being spoken
static volatile bool held;
static volatile unsigned taken;
static volatile uint32_t came;                                 // ms, when the HAT gave something the last time, whether we take it or not
static volatile uint64_t first_us, last_us;                    // of the phrase: when its first and its last piece came
static volatile unsigned first_n;
static volatile float loud;

static bool over;
static struct phrase_out waits[WAITING];                       // number 0: it is free
static unsigned number;

static void put(const int16_t (*from)[2], unsigned n)          // from an interrupt, every 5.3 ms
{
    came = now();
    if (!held) return;                                         // the button is up: nobody hears it
    const unsigned at = taken, room = FRAMES - at;
    if (n > room) n = room;
    if (!n) return;
    memcpy(frames + at, from, n * sizeof *frames);
    last_us = clock_us();
    if (!at) first_us = last_us, first_n = n;
    taken = at + n;
    float sum = 0;
    for (unsigned i = 0; i < n; i++) { const float x = (float)(from[i][0] + from[i][1]) / 65536; sum += x * x; }
    const float level = sum / (float)n;                        // the square: a task makes the root
    loud = level > loud ? level : loud * .9f + level * .1f;
}

static struct phrase_out *place(void)
{
    for (struct phrase_out &p : waits) if (!p.number) return &p;
    return NULL;
}

struct phrase_out *phrase_next(void)
{
    struct phrase_out *oldest = NULL;
    for (struct phrase_out &p : waits) if (p.number && p.samples && (!oldest || p.number < oldest->number)) oldest = &p;
    return oldest;
}

void phrase_done(struct phrase_out *p)
{
    memset(p->sound, 0, (size_t)p->samples * sizeof *p->sound);
    p->samples = 0, p->number = 0;
}

static void finish(struct phrase_out *p)
{
    held = false;                                              // from here on the interrupt takes nothing
    const unsigned n = taken;
    const uint32_t ended = now();
    // The clock of the Pi says how much should have come since the first piece
    unsigned lost = 0;
    if (n) {
        const uint64_t silent = n < FRAMES && ago(came) > 100 ? (uint64_t)ago(came) * 1000 : 0;
        const uint64_t due = (last_us - first_us + silent) * 48 / 1000 + first_n;
        if (due > n + LATE) lost = (unsigned)(due - n);
    }
    if (n < SHORTEST && !lost) {
        memset(frames, 0, n * sizeof *frames);
        p->number = 0, number--;                               // not a gap for black
        return say("voice: %u ms, too short for a phrase", n / 48);
    }
    const int samples = (int)((n + 2) / 3);
    for (int at = 0; at < samples; at += SHRINK_MOST, let_others()) {
        const int some = samples - at < SHRINK_MOST ? samples - at : SHRINK_MOST;
        shrink(p->sound + at, some, frames, (int)n, at);
    }
    shrink_wipe();
    memset(frames, 0, n * sizeof *frames);
    p->lost = (int)(lost / 3), p->ended = ended;
    p->samples = samples;                                      // now send.cpp may have it
    say("voice: phrase %u, %d samples, %d lost", p->number, samples, p->lost);
}

class Hat : public CTask
{
public:
    Hat(void) : CTask(0x8000) { SetName("hat"); }
    void Run(void) override
    {
        while (!(is.there = hat_find(is.name, sizeof is.name))) let_others(3000);
        say("hat: %s", is.name);
        struct phrase_out *p = NULL;
        bool was = false;
        for (uint32_t tried = 0, wait = 0; ; let_others(5)) {
            if (over) continue;
            if (is.listens && ago(came) > 2000 && !p) hat_stop(), is.listens = false, say("hat: nothing comes from it any more");
            if (!is.listens && !p && ago(tried) >= wait) {
                is.listens = hat_listen(put);
                came = tried = now(), wait = 3000;
                say("hat: %s", is.listens ? "listens" : "does not start");
            }
            const bool down = hat_button();
            if (down && !was) {
                is.full = is.listens && !(p = place());
                if (!is.listens) p = NULL;
                if (p) p->number = ++number, p->samples = 0, taken = 0, loud = 0, is.held = held = true;
                say("button: down%s", p ? "" : is.full ? ", three phrases wait already" : ", the microphones are not ready");
            }
            if (p && (!down || taken == FRAMES)) finish(p), p = NULL, is.held = false;         // after LONGEST it is over, and the next one needs a new press
            if (!down && was) is.full = false, say("button: up");
            was = down;
            is.level = is.held ? sqrtf(loud) : 0;
            is.ms = is.held ? (int)(taken / 48) : 0;
        }
    }
};

struct take take(void) { return is; }

void take_end(void)
{
    over = true, held = false;
    hat_stop();
    memset(frames, 0, FRAMES * sizeof *frames);
    for (struct phrase_out &p : waits) memset(p.sound, 0, RATE * LONGEST * sizeof *p.sound);
    shrink_wipe();
    CleanDataCache();                                          // and not only in the cache
}

void take_start(void)
{
    shrink_start();
    frames = new int16_t[FRAMES][2];
    for (struct phrase_out &p : waits) p = { new int16_t[RATE * LONGEST], 0, 0, 0, 0 };
    text(is.name, sizeof is.name, "is being looked for");
    new Hat;
}
