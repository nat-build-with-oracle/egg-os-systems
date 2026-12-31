// What the system knows about its own speed: src/pi/times.cpp on a normal computer. Of Circle there is nothing but what stands here
#define _circle_spinlock_h
#define _circle_multicore_h
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
class CSpinLock { public: void Acquire(void) { } void Release(void) { } };
static thread_local unsigned core;
class CMultiCoreSupport { public: static unsigned ThisCore(void) { return core; } };
#include "../src/pi/times.cpp"

static uint32_t ms;
static bool thinks;
uint32_t now(void) { return ms; }
uint32_t ago(uint32_t when) { return ms - when; }
bool speech_thinks(void) { return thinks; }

static int failed;
static void check(bool right, const char *what) { printf("%s %s\n", right ? "ok" : "FAILED", what); failed |= !right; }
static bool is(const struct spent &s, unsigned n, uint64_t us, uint32_t most) { return s.n == n && s.us == us && s.most == most; }

static void *work(void *which)
{
    core = (unsigned)(uintptr_t)which;
    for (uint32_t i = 1; i <= 100000; i++) times_draw((int)(i % FLOW_STEPS), i), times_hear(core + 1);
    return NULL;
}

int main(void)
{
    ms = 5000, times_new();
    core = 1, times_draw(0, 10), times_draw(0, 30), times_draw(2, 7), times_flip(4), times_picture(900), times_step(1, 300);
    core = 2, times_draw(0, 50);
    struct times t = times();
    check(is(t.draw[1][0], 2, 40, 30) && is(t.draw[1][2], 1, 7, 7) && is(t.draw[2][0], 1, 50, 50) && !t.draw[1][1].n && !t.draw[0][0].n, "each core and step by itself: how often, together, the longest");
    check(is(t.flip, 1, 4, 4) && is(t.picture, 1, 900, 900) && is(t.step[1], 1, 300, 300) && !t.step[0].n, "flip, picture and its steps");

    core = 1, thinks = true, times_begin_picture(thinks), times_draw(0, 1000), thinks = false, times_picture(2000);        // the phrase is over before the picture
    check(is(times(TIMES_QUIET).draw[1][0], 2, 40, 30) && is(times(TIMES_WRITING).draw[1][0], 1, 1000, 1000) && is(times().draw[1][0], 3, 1040, 1000)
          && is(times(TIMES_WRITING).picture, 1, 2000, 2000), "while the model works it counts elsewhere, all of a picture as it was when that began, and together it is the sum");
    times_begin_picture(thinks);

    static const unsigned stayed[] = { 0u, 1u, 1u, 2u, 5u, 6u, 4000000000u };
    for (unsigned turns : stayed) times_held(turns, turns > 1);
    t = times();
    check(t.held[0] == 1 && t.held[1] == 2 && t.held[2] == 1 && !t.held[3] && !t.held[4] && t.held[5] == 3 && t.odd == 4, "how long pictures stayed: five turns and more are one row");

    times_pause(true), times_draw(0, 77), times_flip(77), times_held(3, true), times_pause(false);
    check(is(times().draw[1][0], 3, 1040, 1000) && times().flip.n == 1 && !times().held[3] && times().odd == 4, "what \"bench\" does counts nowhere");

    for (core = 0; core < CORES; core++) for (unsigned i = 0; i <= core; i++) times_hear(100);
    core = 0, times_guess(true), times_guess(false), times_guess(true), times_phrase(300, 2000);
    t = times();
    check(t.phrases == 1 && t.waited_ms == 300 && t.worked_ms == 2000 && t.phrase_pieces[0] == 1 && t.phrase_pieces[3] == 4 && t.guesses_right == 2 && t.guesses_wrong == 1, "a phrase, its pieces on each core, and the guesses");
    times_begin(), core = 3, thinks = true, times_hear(100), times_hear(100), thinks = false;
    core = 0, times_phrase(310, 1500), t = times();
    check(t.phrases == 2 && t.waited_ms == 310 && t.worked_ms == 1500 && !t.phrase_pieces[0] && t.phrase_pieces[3] == 2 && t.hear[3].n == 6, "the next phrase has only its own pieces");

    core = 3, times_hear(100), times_hear(100), core = 0, times_guess(false), times_begin();
    core = 3, times_hear(100), core = 0, times_phrase(290, 1400), t = times();
    check(!t.phrase_pieces[0] && t.phrase_pieces[3] == 1 && t.hear[3].n == 9, "and nothing of a guess that was wrong, or of what the model does once after the start");

    ms = 9000, times_new(), ms = 9250, t = times();
    bool empty = times_since() == 250 && !t.odd && !t.held[1] && !t.phrases && !t.flip.n && !t.picture.n && !t.guesses_right;
    for (int c = 0; c < CORES; c++) empty &= !t.draw[c][0].n && !t.hear[c].n && !t.phrase_pieces[c];
    check(empty, "\"times new\": all is empty at once, before any core has done something");
    core = 1, times_draw(0, 5), t = times();
    check(is(t.draw[1][0], 1, 5, 5) && !t.draw[2][0].n && !t.picture.n && !times(TIMES_WRITING).draw[1][0].n, "and a core that begins again has thrown all of its old numbers away");
    core = 3, times_hear(9), core = 0, times_phrase(1, 2), t = times();
    check(t.phrases == 1 && t.phrase_pieces[3] == 1 && !t.phrase_pieces[0], "the first phrase of a new round, too");

    times_new();
    pthread_t cores[CORES];
    for (uintptr_t c = 0; c < CORES; c++) pthread_create(&cores[c], NULL, work, (void *)c);
    for (int i = 0; i < 200; i++) t = times();                 // somebody asks meanwhile
    for (pthread_t c : cores) pthread_join(c, NULL);
    t = times();
    bool all_there = true;
    for (unsigned c = 0; c < CORES; c++) {
        all_there &= is(t.hear[c], 100000, 100000ull * (c + 1), c + 1);
        uint64_t n = 0, us = 0;
        for (const struct spent &s : t.draw[c]) n += s.n, us += s.us;
        all_there &= n == 100000 && us == 5000050000ull;
    }
    check(all_there, "four cores at the same time: nothing is lost, and no 32 bits run over");
    return failed;
}
