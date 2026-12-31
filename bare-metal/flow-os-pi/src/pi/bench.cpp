// The same work again and again, to compare two versions of this system: "bench flow" draws pictures, "bench ears" writes down a WAV file. A
// checksum says whether the result is still the same. And "pmu": what the counters inside of the processor say about both.
#include "shell.h"
#include "../core/ears.h"
#include "../core/loops.h"
#include <circle/machineinfo.h>
#include <circle/memory.h>
#include <circle/multicore.h>
#include <string.h>

// ---- the counters. Arm's manual (DDI 0500, chapter 12) and Circle's start allow to read them here. If the program in the firmware that starts
// the cores forbids it, the first look at one ends everything: so nobody touches them before somebody has typed "pmu"

static const struct { unsigned number; const char *name; } events[] = {                // the most important first: some processors have only four
    { 0x08, "instructions" }, { 0x03, "L1 data refills" }, { 0x17, "L2 refills" }, { 0x19, "bus accesses" }, { 0x01, "L1 code refills" }, { 0x04, "L1 data accesses" },
};
enum { EVENTS = sizeof events / sizeof *events };
struct counted { uint64_t n, cycles, event[EVENTS]; };         // n: pieces of work

static struct { struct counted slot[PMU_SLOTS]; unsigned round; bool open, begun; uint64_t cycles; uint32_t event[EVENTS]; } __attribute__((aligned(64))) counter[CORES];
static volatile bool counting;
static volatile unsigned pmu_round;                            // each core throws away the numbers of an older one itself
static int counters;                                           // so many events at the same time

#define EACH_COUNTER(X) X(0) X(1) X(2) X(3) X(4) X(5)

static void pmu_open(void)                                     // on this core
{
    uint64_t control;
    asm volatile("mrs %0, pmcr_el0" : "=r"(control));
    counters = (int)least(control >> 11 & 31, EVENTS);
#define X(i) if (counters > i) asm volatile("msr pmevtyper" #i "_el0, %0" : : "r"((uint64_t)events[i].number));
    EACH_COUNTER(X)
#undef X
    asm volatile("msr pmccfiltr_el0, xzr; msr pmcntenset_el0, %0; msr pmcr_el0, %1; isb" : : "r"(1ul << 31 | ((1ul << counters) - 1)), "r"(0x47ul));       // from 0, cycles with 64 bits
    counter[CMultiCoreSupport::ThisCore()].open = true;
}

static void pmu_read(uint64_t *cycles, uint32_t event[EVENTS])
{
    uint64_t v;
    asm volatile("isb; mrs %0, pmccntr_el0" : "=r"(*cycles));
#define X(i) if (counters > i) { asm volatile("mrs %0, pmevcntr" #i "_el0" : "=r"(v)); event[i] = (uint32_t)v; }
    EACH_COUNTER(X)
#undef X
}

void pmu_from(void)
{
    auto c = &counter[CMultiCoreSupport::ThisCore()];
    c->begun = counting;                                       // "pmu" may come in the middle of a piece: that one does not count
    if (!c->begun) return;
    if (!c->open) pmu_open();
    pmu_read(&c->cycles, c->event);
}

void pmu_to(int slot)
{
    auto c = &counter[CMultiCoreSupport::ThisCore()];
    if (!counting || !c->begun) return;
    uint64_t cycles;
    uint32_t event[EVENTS] = { };
    pmu_read(&cycles, event);
    if (c->round != pmu_round) memset(c->slot, 0, sizeof c->slot), c->round = pmu_round;
    struct counted *to = &c->slot[slot];
    to->n++, to->cycles += cycles - c->cycles;
    for (int i = 0; i < counters; i++) to->event[i] += event[i] - c->event[i];         // 32 bits: right even if it has just begun again at 0
}

static struct counted total[PMU_SLOTS];                        // of all cores, since pmu_new()

static void pmu_new(void) { pmu_round = pmu_round + 1; }

static void pmu_sum(void)                                      // on any core, but while nobody else does
{
    memset(total, 0, sizeof total);
    for (const auto &c : counter)
        for (int slot = 0; slot < PMU_SLOTS && c.round == pmu_round; slot++) {
            total[slot].n += c.slot[slot].n, total[slot].cycles += c.slot[slot].cycles;
            for (int i = 0; i < counters; i++) total[slot].event[i] += c.slot[slot].event[i];
        }
}

static void pmu_show(Shell *s, bool zeros = true)              // zeros: says which counters stay 0
{
    static const char *const what[PMU_SLOTS] = { "picture, step 1", "picture, step 2", "picture, step 3", "speech, sound", "speech, matrices", "speech, attention",
                                                 "speech, filters", "speech, the rest" };
    struct counted all = { };
    for (const struct counted &t : total) {
        all.n += t.n, all.cycles += t.cycles;
        for (int i = 0; i < counters; i++) all.event[i] += t.event[i];
    }
    if (!all.n) return s->print("  nothing was counted\n");
    s->print("  %-24s%8s%11s", "a piece, on average", "pieces", "cycles");
    for (int i = 0; i < counters; i++)
        if (all.event[i]) s->print("%18s", events[i].name);
    s->print("\n");
    for (int slot = 0; slot < PMU_SLOTS; slot++) {
        const struct counted &t = total[slot];
        if (!t.n) continue;
        s->print("  %-24s%8lu%11lu", what[slot], t.n, t.cycles / t.n);
        for (int i = 0; i < counters; i++)
            if (all.event[i]) s->print("%18.1f", (double)t.event[i] / (double)t.n);
        s->print("\n");
    }
    if (all.cycles && all.event[0]) s->print("  %.2f instructions in a cycle\n", (double)all.event[0] / (double)all.cycles);
    if (!zeros) return;
    const char *before = "  these stay 0, so this processor does not count them (QEMU knows only cycles): ";
    if (!all.cycles) s->print("%scycles", before), before = ", ";
    for (int i = 0; i < counters; i++)
        if (!all.event[i]) s->print("%s%s", before, events[i].name), before = ", ";
    if (*before == ',') s->print("\n");
}

void pmu(Shell *s, char **w)
{
    if (!strcmp(w[1], "off")) {
        counting = false;
        return;
    }
    if (*w[1]) return s->print("pmu, or: pmu off\n");
    if (counting) {
        pmu_sum();
        pmu_new();
        return pmu_show(s);
    }
    uint64_t has;
    asm volatile("mrs %0, id_aa64dfr0_el1" : "=r"(has));       // this one may always be read
    has = has >> 8 & 15;
    if (!has || has == 15) return s->print("this processor has no such counters\n");
    s->print("if nothing moves any more after this line, the firmware forbids it: pull the plug, and never type \"pmu\" on this Pi again\n");
    say("pmu: the first look at the counters of the processor");
    let_others(500);                                           // both lines get out
    pmu_open();                                                // here first: Circle has told only this core where to go with such a fault, and the picture may still show the log
    uint64_t cycles;
    uint32_t event[EVENTS];
    pmu_read(&cycles, event);
    pmu_new();
    counting = true;
    say("pmu: %d counters and the cycles", counters);
    s->print("it counts from now on. \"pmu\" again shows what, and \"bench\" shows it, too. \"pmu off\" ends it\n");
}

// ---- both begin and end with the state of the processor. If it did not run with the same speed all the time, the numbers are worth nothing

static struct processor first;
static int slowest, fastest;

static void look_again(void)
{
    const int mhz = processor(true).mhz;
    if (mhz < slowest) slowest = mhz;
    if (mhz > fastest) fastest = mhz;
}

static void begin(Shell *s, const char *what)
{
    processor(true);                                           // this answer is also about the time before, the next one is not
    first = processor(true);
    slowest = fastest = first.mhz;
    s->print("%s, version " VERSION ", %s. Before: %d MHz, %d degrees, held back so far %u times for the voltage, %u times for the heat\n", what,
             CMachineInfo::Get()->GetMachineName(), first.mhz, first.degrees, first.weak, first.hot);
    s->print("loops:");
    const struct race *r;
    for (int i = 0; (r = loops_race(i)); i++) s->print("%s %s %s", i ? "," : "", r->name, loops_name(loops_way(i)));
    s->print("\n");
}

static void end(Shell *s, bool same)
{
    look_again();
    const struct processor last = processor();
    s->print("after: %d MHz (from %d to %d meanwhile), %d degrees, held back %u times for the voltage, %u times for the heat\n", last.mhz, slowest, fastest,
             last.degrees, last.weak - first.weak, last.hot - first.hot);
    const char *why = !same ? "the checksums differ, and they must not" : last.weak != first.weak ? "the voltage was too low" : last.hot != first.hot ? "it was too hot"
                    : !first.mhz ? "nobody knows how fast the processor was" : fastest - slowest > fastest / 100 ? "the speed of the processor has changed" : NULL;
    if (why) s->print("THIS DOES NOT COUNT: %s\n", why);
    else s->print("this counts: the same speed and the same checksums all the time\n");
}

static uint32_t mixed(uint32_t sum, uint32_t with) { return (sum ^ with) * 16777619u; }                 // FNV-1a

// ---- pictures

static struct run {
    int cores, cell, pictures;                                 // what core 1 shall do
    int late;                                                  // and this part of a picture takes longer: 1 to 3 the steps, 0 what is before them
    uint32_t late_us;                                          // so much. 0: none does
    uint32_t *to;                                              // NULL: into the memory of the screen
    size_t pitch;
    uint64_t look[2], step[FLOW_STEPS], frame;                 // what it says: us for the porthole and the voice box; for the steps, and before them
    uint32_t most, sum;                                        // the longest picture; the checksum
    volatile bool enough;                                      // nobody waits for the rest
} job;

// A mistake on purpose, only in the pictures of "bench": it has to show up in the numbers of this part, and in no others
static void dawdle(int part)
{
    if (!job.late_us || part != job.late) return;
    for (const uint64_t end = clock_us() + job.late_us; clock_us() < end; ) asm volatile("yield");
}

static void draw(struct flow *flow, uint32_t *page)            // on core 1. Without text: that would never be the same
{
    static unsigned char spectrum[256];
    uint32_t *to = job.to ? job.to : page;
    const int half = job.pictures / 2, looked = half > 4 ? half / 5 : 1;
    flow_quality(flow, job.cell);
    flow_over(flow, NULL, NULL);
    job.sum = 2166136261u;
    for (int i = -1; i < job.pictures && !job.enough; i++) {
        const bool voice = i >= half;
        struct flow_look l = { };
        const float wave = (float)(i * 37 % 100) / 100;        // the levels go up and down like those of a voice, always in the same way
        l.time = 10 + (float)i / 60;
        l.level = .2f + .6f * wave, l.peak = .3f + .7f * wave, l.bass = .5f * wave, l.voice = wave;
        l.box = l.flip = voice;
        for (int k = 0; k < 256; k++) spectrum[k] = (unsigned char)(((k * 11 + i * 29) & 255) * (320 - k) / 320);
        l.spectrum = spectrum;
        if (i == half) flow_frame(flow, &l, to, job.pitch);    // the first one with another look fills some tables. It does not count, like picture -1
        uint64_t at[FLOW_STEPS + 2] = { clock_us() };
        flow_frame(flow, &l, to, job.pitch);
        dawdle(0);
        at[1] = clock_us();
        for (int step = 0; step < FLOW_STEPS; step++) cores_step(step, job.cores), dawdle(step + 1), at[step + 2] = clock_us();
        if (i < 0) {
            pmu_new();
            continue;
        }
        const uint32_t us = (uint32_t)(at[FLOW_STEPS + 1] - at[0]);
        job.look[voice] += us;
        job.frame += at[1] - at[0];
        for (int step = 0; step < FLOW_STEPS; step++) job.step[step] += at[step + 2] - at[step + 1];
        if (us > job.most) job.most = us;
        if (i % looked != looked - 1) continue;                // reading the memory of the screen takes long
        asm volatile("dsb sy");
        for (int y = 0; y < screen.h; y++) {
            auto row = (volatile uint64_t *)((char *)to + job.pitch * (size_t)y);
            for (int x = 0; x < screen.w / 2; x++) {
                const uint64_t two = row[x];
                job.sum = mixed(mixed(job.sum, (uint32_t)two & 0xffffff), (uint32_t)(two >> 32) & 0xffffff);
            }
        }
    }
    pmu_sum();
}

static void bench_flow(Shell *s, char **w)
{
    static char *memory;                                       // once, and for good: Circle never uses such a large block again
    int pictures = 300, late = 0, late_us = 0;
    if (*w[2] && !number_read(w[2], 2, 3000, &pictures)) return s->print("bench flow [PICTURES], from 2 to 3000. Without a number: 300\n");
    if (*w[3]) {
        late = w[3][0] - '0';
        if (late < 0 || late > FLOW_STEPS || w[3][1] != ':' || !number_read(w[3] + 2, 1, 1000000, &late_us))
            return s->print("bench flow PICTURES STEP:US makes one step longer, by so many us, to test this test: bench flow 20 2:5000. Step 0 is what comes before the others\n");
    }
    if (!screen.w) return s->print("there is no picture\n");
    const size_t pitch = (size_t)screen.w * 4, size = pitch * (size_t)screen.h;
    if (!memory && CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW) > size + (16 << 20)) memory = new char[size + 64];
    if (!memory) s->print("there is not enough memory for a picture: only into the memory of the screen\n");
    const bool listens = speech().on;
    speech_turn(false);                                        // core 3 has to be free
    for (const uint32_t since = now(); speech_thinks() && ago(since) < 60000 && !s->stopped(); ) let_others(20);
    const bool busy = speech_thinks();
    if (busy) s->print("a phrase is still being written down: try it again later\n");
    if (!busy) begin(s, "bench flow");
    if (!busy && late_us) s->print("ON PURPOSE step %d takes %d us longer: this tests the test\n", late, late_us);
    if (!busy) s->print("between two lines the picture on the monitor stands still, for some seconds up to a minute\n");
    if (!busy) s->print("%d x %d, %d pictures each. ms for one picture:\ncores  soft part  into     all   longest  porthole  voice box  = before +  step 1 + step 2 + step 3  checksum\n",
                        screen.w, screen.h, pictures);
    // Core 1 draws only for us then. Somebody at the Pi's own keyboard has to see first that Enter has done something: two pictures, the first may have begun before
    for (const uint32_t since = now(), seen = picture().frames; !busy && picture().frames < seen + 2 && ago(since) < 1000 && !s->gone(); ) let_others(10);
    bool same = true, done = !busy;
    times_pause(true);
    for (int cell = 8; done && cell >= 4; cell /= 2) {
        uint32_t sum = 0;
        for (int normal = 0; done && normal < (memory ? 2 : 1); normal++)
            for (int cores = 1; done && cores < CORES; cores++) {
                job = { };
                job.cores = cores, job.cell = cell, job.pictures = pictures;
                job.late = late, job.late_us = (uint32_t)late_us;
                job.to = normal ? (uint32_t *)(memory + (64 - (uintptr_t)memory % 64)) : NULL;
                job.pitch = normal ? pitch : screen.pitch;
                while (!cores_ask(draw)) let_others(5);
                for (; cores_asked(); let_others(5)) job.enough = s->stopped();       // this also gives the connection its turn, or ssh gives up after some time
                if (job.enough) {                              // half a row says nothing
                    done = false;
                    break;
                }
                look_again();
                if (!sum) sum = job.sum;
                same = same && sum == job.sum;
                const double n = 1000. * pictures, half = pictures / 2 * 1000.;
                s->print("%5d %5d x %d  %s %7.3f %9.3f %9.3f %10.3f %10.3f %9.3f %8.3f %8.3f  %08x\n", cores, cell, cell, normal ? "normal" : "screen",
                         (double)(job.look[0] + job.look[1]) / n, job.most / 1000., (double)job.look[0] / half, (double)job.look[1] / (n - half), (double)job.frame / n,
                         (double)job.step[0] / n, (double)job.step[1] / n, (double)job.step[2] / n, job.sum);
                if (counting) pmu_show(s, cell == 4 && normal && cores == CORES - 1);
                done = !s->stopped();
            }
    }
    times_pause(false);
    if (listens) speech_turn(true);
    if (done) end(s, same);
    else if (!busy) s->print("stopped\n");
}

// ---- speech to text

static volatile bool still;                                    // the picture

static void stand_still(struct flow *, uint32_t *)             // on core 1: it helps with the speech instead, and so does core 2
{
    while (still)
        if (!cores_write()) sleep_until(clock_us() + 1000);
}

static struct { int phrases, ms; uint32_t sum; bool failed; } heard;                   // of one run through the file

static void add_phrase(Shell *, unsigned number)
{
    const struct spoken *k = speech_spoken(number);
    const struct speech all = speech();
    for (int i = 0; k && i < all.writers; i++) {
        if (strcmp(all.by[i].name, "Pi")) continue;            // the computers in flow.txt have other clocks
        heard.phrases++, heard.ms += k->by[i].ms;
        if (k->by[i].state != SAID_DONE) heard.failed = true;
        for (const char *c = k->by[i].text; *c; c++) heard.sum = mixed(heard.sum, (unsigned char)*c);
        heard.sum = mixed(heard.sum, '\n');
    }
}

static void bench_ears(Shell *s, char **w)
{
    enum { RUNS = 5 };
    if (!*w[2]) return s->print("bench ears FILE.wav\n");
    char path[256];
    text(path, sizeof path, "SD:/%s", *w[2] == '/' ? w[2] + 1 : w[2]);
    begin(s, "bench ears");
    s->print("the text gets a checksum, nobody sees it here, and so does what the model thought of each moment: the text alone hides many small mistakes.\n"
             "ms from the end of the phrases to their texts, and ms that each core has worked for them:\n"
             "picture       run  phrases       ms    core 0   core 1   core 2   core 3   together  text      thoughts\n");
    bool same = true;
    uint32_t sum = 0, thoughts = 0;
    // What somebody has just said gets written down first: else it would be among the work of run 1
    const char *trouble = speech_finish([](Shell *shell) { return shell->stopped(); }, s) ? NULL : "a phrase is still being written down: try it again later";
    for (int stands = 0; stands < (screen.w ? 2 : 1) && !trouble; stands++) {
        int all = 0, least_ms = 0, most_ms = 0;
        still = stands;
        if (stands) while (!cores_ask(stand_still)) let_others(5);
        pmu_new();
        for (int run = 1; run <= RUNS && !trouble; run++) {
            const struct times before = times();
            const uint32_t seen = speech().seen;
            heard = { };
            heard.sum = 2166136261u;
            trouble = speech_hear(path, add_phrase, [](Shell *shell) { return shell->stopped(); }, s);
            if (!trouble && !heard.phrases) trouble = "there is no voice in it, or no ears.bin on the card";
            if (!trouble && heard.failed) trouble = "the model did not work";
            if (trouble) break;
            let_others(2);                                     // the core with the last piece has counted it, too
            const struct times after = times();
            look_again();
            const uint32_t thought = speech().seen - seen;
            if (!sum) sum = heard.sum, thoughts = thought;
            same = same && sum == heard.sum && thoughts == thought;
            s->print("%-14s%3d %8d %8d ", !screen.w ? "none" : stands ? "stands still" : "moves", run, heard.phrases, heard.ms);
            double together = 0;
            for (int core = 0; core < CORES; core++) {
                const double ms = (double)(after.hear[core].us - before.hear[core].us) / 1000;
                together += ms;
                s->print(" %8.1f", ms);
            }
            s->print(" %10.1f  %08x  %08x\n", together, heard.sum, thought);
            all += heard.ms;
            if (run == 1 || heard.ms < least_ms) least_ms = heard.ms;
            if (heard.ms > most_ms) most_ms = heard.ms;
        }
        still = false;
        while (cores_asked()) let_others(5);
        if (trouble) break;
        s->print("%-14s on average %.0f ms, from %d to %d: %.1f %% apart\n", !screen.w ? "none" : stands ? "stands still" : "moves", (double)all / RUNS, least_ms, most_ms,
                 100. * (most_ms - least_ms) * RUNS / (all ? all : 1));
        if (counting) pmu_sum(), pmu_show(s, stands);
    }
    if (trouble) s->print("%s: %s\n", w[2], trouble);
    else end(s, same);
}

void bench(Shell *s, char **w)
{
    static bool busy;                                          // another shell. All tasks are on core 0, so this is enough
    if (busy) return s->print("another bench is running\n");
    busy = true;
    if (!strcmp(w[1], "flow")) bench_flow(s, w);
    else if (!strcmp(w[1], "ears")) bench_ears(s, w);
    else s->print("bench flow [PICTURES [STEP:US]], or: bench ears FILE.wav\n");
    busy = false;
}
