// Which of the loops that exist more than once suit this processor: ../core/loops.h. A few milliseconds at the start, while nothing else runs.
#include "pi.h"
#include "../core/loops.h"

enum { DOTS = MATH_RACES, ALL };                               // those of speech, then the one of the picture
static struct race races[ALL];
static int ways[ALL];                                          // what runs now

static void take(int n, int way)
{
    ways[n] = way;
    if (n == DOTS) flow_way(way);
    else math_way(n, way);
}

void loops_start(void)
{
    const size_t size = flow_race_size() > math_race_size() ? flow_race_size() : math_race_size();
    char *memory = new char[size + 64], *room = memory + (64 - (uintptr_t)memory % 64);
    char line[LOG_LENGTH];
    flow_race(&races[DOTS], room, clock_us);
    math_race(races, room, clock_us);
    delete[] memory;
    for (int i = 0; i < ALL; i++) ways[i] = races[i].way;
    int n = text(line, sizeof line, "loops, us as always / for a Cortex-A53 / eight deep:");
    for (int i = ALL - 1; i >= 0; i--) {
        const struct race *r = &races[i];
        n += text(line + n, sizeof line - n, "%s %s %u / %u", i < ALL - 1 ? "," : "", r->name, r->us[0], r->us[1]);
        if (r->ways > DEEP_LOOP) n += text(line + n, sizeof line - n, " / %u", r->us[DEEP_LOOP]);
        n += text(line + n, sizeof line - n, ", %s", r->way == DEEP_LOOP ? "deep" : r->way ? "new" : "old");
        for (int way = 1; way < r->ways; way++)
            if (!r->same[way]) say("loops: the one for %s that is %s gives other results. It stays off, and this should not be", r->name, loops_name(way));
    }
    say("%s", line);
}

// Below 0: what was faster; else this one for all. Who has no such loop, or a wrong one, takes the one before it
void loops_take(int way)
{
    for (int i = 0; i < ALL; i++) {
        const struct race *r = &races[i];
        int to = way < 0 ? r->way : way;
        while (to && (to >= r->ways || !r->same[to])) to--;
        take(i, to);
    }
}

const struct race *loops_race(int n) { return n < ALL ? &races[n] : NULL; }
int loops_way(int n) { return ways[n]; }
const char *loops_name(int way) { return way == DEEP_LOOP ? "eight deep" : way ? "for a Cortex-A53" : "as always"; }
