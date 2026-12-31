// The clock of the monitor and the pace of the pictures (src/core/pace.c), with a monitor that is played here
#include "../src/core/pace.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failed;
static void check(bool right, const char *what) { printf("%s %s\n", right ? "ok" : "FAILED", what); failed |= !right; }

// A monitor whose clock runs so many millionths faster than ours. Each turn has 1125 lines, the page changes 40 lines after line 0. Returns the largest
// error of our clock in turns, after the first ten seconds
static double follow(double millionths, bool looks, double hours)
{
    enum { LINES = 1125, BLANK = 40 };
    const double real = 16666.7 * (1 - millionths / 1e6), begin = 5000;            // us
    struct turns t = { begin, 16666.7, 16666.7 / LINES, 16666.7 / LINES * BLANK };
    double worst = 0;
    for (double us = begin + 20000; us < hours * 3.6e9; us += 9000 + rand() % 9000) {
        const double turn = (us - begin) / real + (double)BLANK / LINES;           // line 0 comes before the page changes
        if (looks) turns_see(&t, (uint64_t)us, (unsigned)((turn - floor(turn)) * LINES));
        const double next = ((double)turns_time(&t, turns_number(&t, (uint64_t)us) + 1) - begin) / real, error = fabs(next - round(next));
        if (us > 1e7 && error > worst) worst = error;
    }
    return worst;
}

static void the_clock(void)
{
    const struct turns t = { 1000, 16683.3, 0, 0 };
    bool right = turns_number(&t, 0) == 0 && turns_number(&t, 1000) == 0;
    for (uint64_t n = 0; n < 20000000; n += 1 + (uint64_t)(rand() % 9000)) {       // up to 92 hours
        const uint64_t at = turns_time(&t, n);
        right &= turns_number(&t, at + 1) == n && turns_number(&t, at + 16000) == n && turns_time(&t, n + 1) - at >= 16683;
    }
    check(right, "from a turn to its time and back, for days");

    char what[200];
    const double alone = follow(100, false, 0.02), slow = follow(-200, true, 1), fast = follow(200, true, 1), same = follow(0, true, 1);
    snprintf(what, sizeof what, "a monitor 200 millionths slower, faster, or like our clock: after an hour never more than %.3f, %.3f, %.3f of a turn beside it", slow, fast, same);
    check(slow < 0.02 && fast < 0.02 && same < 0.02, what);
    snprintf(what, sizeof what, "without looking it would be %.2f of a turn after a minute", alone);
    check(alone > 0.3, what);

    struct turns s = { 1000, 16000, 16, 0 }, was = s;          // 1000 lines
    check(!turns_see(&s, 1000 + 16000 * 9 + 160, 5) && !turns_see(&s, 1000 + 16000 * 9 + 15000, 900) && s.begin == was.begin, "the lowest and the highest lines say nothing: the counter may stand still there");
    check(!turns_see(&s, 1000 + 16000 * 9 + 8000 + 6000, 500) && s.begin == was.begin, "nor does one that is a quarter of a turn or more away from what is known");
    check(turns_see(&s, 1000 + 16000 * 9 + 8000 + 800, 500) && fabs(s.begin - was.begin - 100) < 1, "a small difference moves the clock by an eighth of it");
    s = was, s.each_line = 0;
    check(!turns_see(&s, 1000 + 16000 * 9 + 8800, 500) && s.begin == was.begin, "without a counter nothing changes");
}

static struct pace started(int fps, double hz) { struct pace p; pace_start(&p, fps, (float)(1000 / hz)); return p; }

// Pictures for so many seconds. One takes coarse ms at the coarsest, three times as much more at the finest; a picture that takes longer than its turns is late.
// changes: how often the pace became another one in the second half of the time
static struct pace play(double hz, double coarse, int seconds, int *changes, int *late)
{
    const double turn = 1000 / hz;
    struct pace p = started(60, hz);
    *changes = *late = 0;
    for (int s = 0; s < seconds; s++) {
        const struct pace before = p;
        double ms = 0;
        for (double left = 1000; left > 0; left -= p.turns * turn) {
            ms = coarse * (p.cell == 8 ? 1 : 2.2);
            if (ms > p.turns * turn) pace_late(&p, (float)ms, (float)turn), *late += s >= seconds / 2, left -= turn;
        }
        ms = coarse * (p.cell == 8 ? 1 : 2.2);
        pace_second(&p, (float)ms, (float)turn);
        *changes += s >= seconds / 2 && (p.turns != before.turns || p.cell != before.cell);
    }
    return p;
}

static void the_pace(void)
{
    check(started(60, 60).turns == 1 && started(60, 59.94).turns == 1 && started(30, 60).turns == 2 && started(60, 144).turns == 3 && started(25, 60).turns == 3
          && started(60, 30).turns == 1 && started(1, 60).turns == 60, "so many turns for each picture: never more pictures than flow.txt allows");
    int changes, late;
    struct pace p = play(60, 5, 600, &changes, &late);
    check(p.turns == 1 && p.cell == 4 && !changes && !late, "a fast computer: 60 pictures a second, the finest ones, and it stays so");
    p = play(60, 21, 600, &changes, &late);
    check(p.turns == 2 && !changes && !late, "21 ms for a picture: each stays for two turns. It tries finer ones once, and that was too much");
    for (int s = 0; s < 5; s++) pace_second(&p, 18, 16.7f);
    check(p.cell == 4, "they have become cheaper: another try");
    p = play(60, 70, 600, &changes, &late);
    check(p.turns >= 5 && !changes && !late, "70 ms: slower, but steady");
    bool steady = true;
    for (double ms = 2; ms < 150; ms += 0.7) {
        p = play(60, ms, 7200, &changes, &late);
        steady &= changes <= 8 && late <= 24 && p.turns >= 1 && p.turns <= 13 && (p.cell == 4 || p.cell == 8);
    }
    check(steady, "from 2 to 150 ms for a picture: in the second hour it tries another pace four times at most");

    bool back = true;
    for (float ms = 9; ms < 15; ms += 0.1f) {                  // the start of the system makes some pictures late
        p = started(60, 60);
        for (int i = 0; i < 3; i++) pace_late(&p, ms > 13.4f ? ms : 13.4f, 16.7f);
        back &= p.turns == 2;
        for (int s = 0; s < 32; s++) pace_second(&p, ms, 16.7f);
        back &= p.turns == 1;
    }
    check(back, "up to 15 ms for a picture: some late ones, and half a minute later it is back at 60 a second");

    char what[200];
    for (int minutes = 60; minutes >= 20; minutes -= 40) {     // now and then something makes the pictures too slow for a second. 12 ms for one otherwise
        p = started(60, 60);
        int quick = 0;
        enum { TIME = 10 * 3600 };
        for (int s = 1; s <= TIME; s++) {
            if (s % (minutes * 60) == 0) for (int i = 0; i < 3; i++) pace_late(&p, 15, 16.7f);
            pace_second(&p, 12, 16.7f);
            quick += p.turns == 1;
        }
        snprintf(what, sizeof what, "one bad second each %d minutes, for ten hours: 60 a second for %d %% of the time", minutes, quick * 100 / TIME);
        check(quick > TIME / 100 * 95, what);
    }

    int longest = 0;
    for (int bad = 5; bad < 400; bad += 5) {                   // the quick pace goes well for so many seconds each time, and then it is too fast
        p = started(60, 60);
        for (int s = 0, quick = 0, slow = 0; s < 48 * 3600; s++) {
            quick = p.turns == 1 ? quick + 1 : 0, slow = p.turns == 1 ? 0 : slow + 1;
            if (quick == bad) for (int i = 0; i < 3; i++) pace_late(&p, 15, 16.7f);
            pace_second(&p, 12, 16.7f);
            longest = slow > longest ? slow : longest;
        }
    }
    snprintf(what, sizeof what, "too fast again and again, for two days: the next try comes after %d minutes at the latest", (longest + 30) / 60);
    check(longest <= 1800, what);

    p = started(60, 60);
    bool enough = true, known = true;
    for (float ms = 1; ms < 60; ms += 0.1f) {
        while ((float)p.turns * 16.7f < ms) p.turns++;
        const int turns = pace_writing(&p, 0, ms, 0, 16.7f);
        enough &= turns >= p.turns && (float)turns * 16.7f >= ms * 1.5f * 1.25f && (turns == p.turns || (float)(turns - 1) * 16.7f < ms * 1.5f * 1.25f);
        known &= pace_writing(&p, ms * 1.5f, 1, 0, 16.7f) == turns;
    }
    check(enough, "while text is written each picture stays as short as possible, but so long that a fifth of the time is left");
    check(known, "and once the time of two cores is known, that one counts");
    p = started(60, 60);
    check(pace_writing(&p, 0, 0, 0, 16.7f) == 1 && pace_writing(&p, 1e6f, 0, 0, 16.7f) == 12, "nothing known yet: as before. Never rarer than five a second");

    p = started(60, 60), p.cell = 4;
    pace_late(&p, 15, 16.7f), pace_late(&p, 15, 16.7f);
    check(p.cell == 4 && p.turns == 1, "two late pictures change nothing");
    pace_late(&p, 15, 16.7f);
    check(p.cell == 8 && p.turns == 1 && p.wait > 0, "the third makes them coarser, not rarer");
    for (int i = 0; i < 3; i++) pace_late(&p, 15, 16.7f);
    check(p.cell == 8 && p.turns == 2, "and only then rarer");
    p = started(60, 60);
    for (int i = 0; i < 100; i++) pace_late(&p, 3, 16.7f);
    check(p.turns == 1 && p.cell == 8, "short pictures that come late: others are to blame, and it stays as it is");
    p = started(60, 60);
    for (int i = 0; i < 3; i++) pace_late(&p, 15, 16.7f);
    for (int i = 0; i < 100; i++) pace_late(&p, 12, 16.7f);
    int seconds = 0;
    while (p.turns > 1 && seconds < 1000) pace_second(&p, 12, 16.7f), seconds++;
    snprintf(what, sizeof what, "too slow once, and then 100 late ones for which others are to blame: 60 a second again after %d seconds", seconds);
    check(seconds <= 40, what);
    for (int i = 0; i < 10000; i++) pace_late(&p, 1e6f, 16.7f);
    check(p.turns * 16.7f >= 200 && p.turns * 16.7f < 217, "never rarer than five a second");
}

int main(void)
{
    the_clock(), the_pace();
    return failed;
}
