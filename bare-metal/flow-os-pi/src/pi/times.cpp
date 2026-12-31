// What the system knows about its own speed. Whoever does the work counts it here, each core its own numbers: nobody waits for anybody.
#include "pi.h"
#include <circle/multicore.h>
#include <string.h>

// Of one core. Nobody else writes here, so "times new" only says that another round has begun: each core throws its old numbers away itself
struct mine { struct times by[TIMES_KINDS]; unsigned round; } __attribute__((aligned(64)));
static struct mine all[CORES];
static volatile unsigned round;
static volatile uint32_t began;                                // this round, in ms
static volatile bool pause;                                    // "bench" draws pictures that nobody sees
static volatile int drawn_kind;                                // of the picture that gets drawn now. A phrase may begin or end in the middle of it

static int kind_now(void) { return speech_thinks() ? TIMES_WRITING : TIMES_QUIET; }

static struct times *mine(int kind)
{
    static struct times nobody;
    struct mine *m = &all[CMultiCoreSupport::ThisCore()];
    if (pause) return &nobody;
    if (m->round != round) {
        for (struct times &t : m->by) t = { };
        __atomic_store_n(&m->round, round, __ATOMIC_RELEASE);
    }
    return &m->by[kind];
}

static void add(struct spent *s, uint32_t us)
{
    s->n++;
    s->us += us;
    if (us > s->most) s->most = us;
}

static void add(struct spent *s, const struct spent &more)
{
    s->n += more.n;
    s->us += more.us;
    if (more.most > s->most) s->most = more.most;
}

struct times times(int kind)
{
    struct times t = { };
    for (const struct mine &m : all) {
        if (__atomic_load_n(&m.round, __ATOMIC_ACQUIRE) != round) continue;            // it has counted nothing since then
        for (int k = 0; k < TIMES_KINDS; k++) {
            if (kind != TIMES_ALL && kind != k) continue;
            const struct times &from = m.by[k];
            for (int core = 0; core < CORES; core++) {
                for (int step = 0; step < FLOW_STEPS; step++) add(&t.draw[core][step], from.draw[core][step]);
                add(&t.hear[core], from.hear[core]);
                t.phrase_pieces[core] += from.phrase_pieces[core];
            }
            add(&t.flip, from.flip);
            for (int i = 0; i < TIMES_HELD; i++) t.held[i] += from.held[i];
            t.odd += from.odd;
            t.phrases += from.phrases, t.waited_ms += from.waited_ms, t.worked_ms += from.worked_ms;
            t.guesses_right += from.guesses_right, t.guesses_wrong += from.guesses_wrong;
            add(&t.picture, from.picture);
            for (int step = 0; step < FLOW_STEPS; step++) add(&t.step[step], from.step[step]);
        }
    }
    return t;
}

void times_new(void) { began = now(), round = round + 1; }
uint32_t times_since(void) { return ago(began); }
void times_pause(bool on) { pause = on; }

void times_begin_picture(bool writes) { drawn_kind = writes ? TIMES_WRITING : TIMES_QUIET; }
void times_draw(int step, uint32_t us) { add(&mine(drawn_kind)->draw[CMultiCoreSupport::ThisCore()][step], us); }
void times_hear(uint32_t us) { add(&mine(kind_now())->hear[CMultiCoreSupport::ThisCore()], us); }
void times_flip(uint32_t us) { add(&mine(drawn_kind)->flip, us); }
void times_held(unsigned turns, bool odd)
{
    struct times *t = mine(drawn_kind);
    t->held[turns < TIMES_HELD ? turns : TIMES_HELD - 1]++;
    t->odd += odd;
}
void times_step(int step, uint32_t us) { add(&mine(drawn_kind)->step[step], us); }
void times_picture(uint32_t us) { add(&mine(drawn_kind)->picture, us); }
void times_guess(bool right) { struct times *t = mine(kind_now()); right ? t->guesses_right++ : t->guesses_wrong++; }

// The pieces of a phrase are those that have come since its writing began. Those before that were for another one, or for a guess that was wrong
static unsigned before[CORES], of;                             // of: the round that these are from
void times_begin(void)
{
    const struct times t = times();
    of = round;
    for (int core = 0; core < CORES; core++) before[core] = t.hear[core].n;
}

void times_phrase(uint32_t waited_ms, uint32_t worked_ms)
{
    const struct times t = times();
    struct mine *m = &all[CMultiCoreSupport::ThisCore()];
    mine(TIMES_QUIET);                                         // this core may be the first in a new round
    struct times *to = &m->by[TIMES_QUIET];                    // always here, whether the model has just finished or not yet: there is only one last phrase
    if (of != round) of = round, memset(before, 0, sizeof before);
    for (int core = 0; core < CORES; core++) to->phrase_pieces[core] = t.hear[core].n - before[core];
    to->phrases++, to->waited_ms = waited_ms, to->worked_ms = worked_ms;
}
