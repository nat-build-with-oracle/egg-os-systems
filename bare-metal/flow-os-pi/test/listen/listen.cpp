// The phrases: src/pi/listen.cpp on a normal computer, with the real ears.c and a small model. The writing begins in the pause already, and somebody may go on
// speaking: each phrase has to get its own text, once, and never one of a guess. Cores 1 to 3 are threads that stop now and then in the middle of a piece.
// The tasks of core 0 are threads, too, but only one of them runs at a time, as in the Pi. So the thread sanitizer sees whether the cores touch what is not theirs.
//     listen PHRASES [SEED [MODEL [CUTTER [talk]]]]     MODEL 0 or 1: see model.c. CUTTER 0: the simple one that stands here, 1: phrase.c with a real voice
// The simple cutter hears a sound or none, and often changes its mind at the end. listen.sh builds this
#define _circle_spinlock_h
#define _circle_memory_h
#define _circle_sched_scheduler_h
#define _circle_net_dnsclient_h
#define _circle_net_error_h
#define _circle_net_in_h
#define _circle_net_netsubsystem_h
#define _circle_net_socket_h
#include <atomic>
#include <circle/types.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <time.h>
#include <unistd.h>
#include <vector>

extern "C" const char *__asan_default_options(void) { return "detect_leaks=0"; }                  // it ends while the tasks still run
extern "C" void *listen_model(int which, size_t *n, void **words, size_t *words_n);

static thread_local uint64_t dice = 1;                         // each thread has its own
static unsigned chance(unsigned n) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (unsigned)(dice >> 20) % n; }
static uint64_t seed_of(uint64_t n) { return (n + 1) * 0x9E3779B97F4A7C15ull | 1; }

// ---- the parts of Circle. Of the tasks only the one that has the turn runs

static uint64_t ms = 1000;                                     // the time. It goes on when all tasks sleep
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned slowness;                                      // so many real us for each ms
static void watch(void);

class CTask
{
public:
    CTask(void) : number(tasks) { all[tasks++] = this, wakes = ms, pthread_create(&thread, NULL, enter, this); }
    virtual ~CTask(void) { }
    virtual void Run(void) = 0;
    void SetName(const char *) { }

    static void pass_on(uint64_t until)                        // the next one
    {
        watch();
        CTask *me = all[turn];
        me->wakes = until;
        int next = -1;
        for (int k = 1; k <= tasks; k++) {
            const int i = (turn + k) % tasks;
            if (all[i]->wakes <= ms) { next = i; break; }
            if (next < 0 || all[i]->wakes < all[next]->wakes) next = i;
        }
        if (all[next]->wakes > ms) {
            const uint64_t passes = all[next]->wakes - ms;
            ms = all[next]->wakes;
            if (slowness) usleep((unsigned)(passes * slowness));
        }
        turn = next;
        if (all[next] == me) return;
        pthread_cond_signal(&all[next]->mine);
        while (all[turn] != me) pthread_cond_wait(&me->mine, &lock);
    }
    static inline CTask *all[16];
    static inline int tasks = 0, turn = 0;

private:
    static void *enter(void *p)
    {
        CTask *me = (CTask *)p;
        pthread_mutex_lock(&lock);
        dice = seed_of((uint64_t)me->number + 100);
        while (all[turn] != me) pthread_cond_wait(&me->mine, &lock);
        me->Run();
        for (;;) pass_on(~0ull);
    }
    pthread_t thread;
    pthread_cond_t mine = PTHREAD_COND_INITIALIZER;
    uint64_t wakes;
    int number;
};
class CSpinLock { public: void Acquire(void) { } void Release(void) { } };
#define HEAP_LOW 0
class CMemorySystem { public: static CMemorySystem *Get(void) { static CMemorySystem it; return &it; } size_t GetHeapFreeSpace(int) { return 1 << 30; } };
class CIPAddress { };                                          // there is no network. What talk() sends is a thing for speech.c
class CNetSubSystem { };
class CDNSClient { public: CDNSClient(CNetSubSystem *) { } bool Resolve(const char *, CIPAddress *) { return false; } };
enum { IPPROTO_TCP, MSG_DONTWAIT, NET_ERROR_WOULD_BLOCK, FRAME_BUFFER_SIZE = 1600 };
class CSocket
{
public:
    CSocket(CNetSubSystem *, int) { }
    int Connect(CIPAddress &, u16) { return -1; }
    int Receive(void *, unsigned, int) { return -1; }
    int Send(const void *, unsigned, int) { return -1; }
    void SetOptionSendTimeout(unsigned) { }
};

#include "../../src/core/phrase.h"
static enum phrase_event cuts(struct phrase *p, const int16_t (*from)[2], int frames, int *used);
static enum phrase_event cuts_end(struct phrase *p);
static void cuts_start(struct phrase *p, unsigned rate, int16_t *room, int samples);
#define phrase_start cuts_start
#define phrase_hear cuts
#define phrase_end cuts_end
#include "../../src/pi/listen.cpp"
#undef phrase_hear
#undef phrase_end
#undef phrase_start

static bool real_cutter;
static std::atomic<int> failed;
static void check(bool right, const char *what) { printf("%s %s\n", right ? "ok" : "FAILED", what), fflush(stdout); if (!right) failed = 1; }
static void wrong(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (failed++ < 5) printf("FAILED "), vprintf(fmt, ap), puts(""), fflush(stdout);
    va_end(ap);
}

// ---- the parts of our own kernel

struct settings settings;
struct screen screen;
static bool talks;
uint32_t now(void) { return (uint32_t)ms; }
uint32_t ago(uint32_t when) { return now() - when; }
uint64_t clock_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static unsigned busy = 40;                                     // so many ms can the others take. With many of them the writing takes as long as in a Pi
void let_others(unsigned long_) { CTask::pass_on(ms + long_ + (chance(6) ? 0 : chance(busy))); }
awake::awake(void) { }
awake::~awake(void) { }
void say(const char *fmt, ...)
{
    if (!talks) return;
    va_list ap;
    va_start(ap, fmt);
    printf("%8.3f ", (double)ms / 1000), vprintf(fmt, ap), puts("");
    va_end(ap);
}
struct air wifi_air(void) { struct air a = { }; a.state = "OFF"; return a; }
CNetSubSystem *wifi_net(void) { return NULL; }
CNetSubSystem *cable_net(void) { return NULL; }
void pmu_from(void) { }
void pmu_to(int) { }
void cores_call(void) { }
// The real one looks at the number of the step while another core may be writing the next one, and the thread sanitizer says so. It is only for the
// measurements (which kind of work a piece was), so a wrong answer now and then does no harm. listen.sh gives the real one another name
extern "C" int ears_kind(const struct ears *) { return 0; }
// There is no screen, so nobody makes a page
size_t said_size(int, int) { return 0; }
void said_begin(struct said *, void *, int, int, int, int, const struct said_row *, int, float, const struct said *) { }
bool said_step(struct said *) { return false; }
void said_part(struct said *, int, int) { }

static std::atomic<unsigned> pieces[CORES];
static thread_local int core;
void times_hear(uint32_t) { pieces[core]++; }
static unsigned right, vain, written_down, short_ways;
static uint32_t earliest = ~0u;
static void written(uint32_t waited);
static unsigned stopped, stopped_at, more_pieces;              // after a guess that was wrong: how many pieces the cores still finish
static unsigned all_pieces(void) { unsigned n = 0; for (auto &p : pieces) n += p; return n; }
void times_guess(bool well) { (well ? right : vain)++; if (!well) stopped = 1, stopped_at = all_pieces(); }
static bool begun;                                             // each writing says so, and only then come its pieces
static unsigned begun_at;
void times_begin(void) { begun = true, begun_at = all_pieces(); }
void times_phrase(uint32_t waited, uint32_t)                   // from the last word until the writing began
{
    if (!begun || all_pieces() == begun_at) wrong("phrase %u is written, and %s", written_down + 1, begun ? "nobody has worked for it" : "nobody said that it begins");
    begun = false;
    written_down++;
    written(waited);
}

static void *model, *words_file;
static size_t model_size, words_size;
bool card_works(void) { return true; }
bool card_ok(int result) { return result == FR_OK; }
size_t card_file(const char *name) { return !strcmp(name, "ears.bin") ? model_size : !strcmp(name, "words.bin") ? words_size : 0; }
bool card_load(const char *name, char *to, size_t n) { memcpy(to, strcmp(name, "ears.bin") ? words_file : model, n); return let_others(5), true; }

static std::vector<uint8_t> wav;                               // the one file on the card
extern "C" FRESULT f_open(FIL *f, const TCHAR *, BYTE) { f->fptr = 0, f->obj.objsize = (FSIZE_t)wav.size(); return FR_OK; }
extern "C" FRESULT f_close(FIL *) { return FR_OK; }
extern "C" FRESULT f_lseek(FIL *f, FSIZE_t to) { f->fptr = to; return FR_OK; }
extern "C" FRESULT f_read(FIL *f, void *to, UINT n, UINT *got)
{
    *got = n < wav.size() - f->fptr ? n : (UINT)(wav.size() - f->fptr);
    memcpy(to, wav.data() + f->fptr, *got), f->fptr += *got;
    return FR_OK;
}

// ---- cores 1 to 3

static std::atomic<bool> over;
static std::atomic<unsigned> in_the_middle;                    // so often one slept in the middle of a piece
static thread_local int until_nap = 1000;
extern "C" void __sanitizer_cov_trace_pc(void)                 // at each branch of ears.c, see listen.sh. An interrupt, or a picture that comes first
{
    if (!core || --until_nap) return;
    until_nap = 1 + (int)chance(200000);
    in_the_middle++;
    usleep(chance(4) ? chance(200) : chance(3000));
}
static void *work(void *which)
{
    core = (int)(uintptr_t)which, dice = seed_of((uint64_t)core);
    while (!over) {
        if (!speech_thinks()) usleep(20 + chance(200));
        else if (!speech_piece()) sched_yield();
        if (!chance(300)) usleep(chance(2000));                // a picture
    }
    return NULL;
}

// ---- the sound: somebody who speaks and pauses, often for just as long as it takes to begin

enum { RATE = PHRASE_RATE };
static std::vector<int16_t> sound;
static uint64_t sound_from;                                    // when it began (ms)
static bool plugged = true;
static uint64_t frozen, frozen_at;                             // at the end the microphone sends nothing any more: as many frames as there were then
static uint64_t frames_now(void) { const uint64_t n = (ms - sound_from) * RATE / 1000; return frozen ? frozen : n < sound.size() ? n : sound.size(); }
struct mic mic(void) { struct mic m = { }; m.there = plugged, m.rate = RATE, m.channels = 1, m.frames = frames_now(), m.silent = plugged && frozen && ms - frozen_at > 2000; return m; }
uint64_t mic_frames(void) { return frames_now(); }
bool mic_copy(uint64_t from, int16_t (*to)[2], unsigned n)
{
    if (from + n > frames_now() || from + 5 * RATE < frames_now()) return false;
    for (unsigned i = 0; i < n; i++) to[i][0] = to[i][1] = sound[from + i];
    return true;
}

#include "../voice.h"
static void says(void)                                        // the sentence of voice.h, or a part of it. As in test/phrase.c
{
    static std::vector<int16_t> all;
    if (all.empty()) {
        static const int size[] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
            279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
            6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
        int at = 0, i = 0, bits[2];
        for (int n = 0; n < VOICE; n++) {
            for (int k = 0; k < 2; k++) bits[k] = voice[n / 3 * 2 + k], bits[k] = bits[k] == '~' ? '\\' - '0' : bits[k] == '}' ? '?' - '0' : bits[k] - '0';
            const int c = (bits[0] << 6 | bits[1]) >> (8 - n % 3 * 4) & 15, s = size[i], d = (s >> 3) + (c & 4 ? s : 0) + (c & 2 ? s >> 1 : 0) + (c & 1 ? s >> 2 : 0);
            at = c & 8 ? at - d : at + d, at = at > 32767 ? 32767 : at < -32768 ? -32768 : at;
            i += c & 4 ? (c & 3) * 2 + 2 : -1, i = i < 0 ? 0 : i > 88 ? 88 : i;
            all.push_back((int16_t)at);
        }
    }
    const int from = VOICE_BEGINS + (int)chance(VOICE_ENDS / 2), n = 8000 + (int)chance((unsigned)(VOICE_ENDS - from - 8000));
    sound.insert(sound.end(), all.begin() + from, all.begin() + from + n);
}
static void speaks(int steps)                                  // never the same twice
{
    for (int k = 0; k < steps; k++) {
        const int pitch = 20 + (int)chance(200), loud = 2000 + (int)chance(12000);
        for (int i = 0; i < PHRASE_STEP; i++) sound.push_back((int16_t)((i / pitch & 1 ? loud : -loud) + (int)chance(600) - 300));
    }
}
static void pauses(int steps) { for (int i = steps * PHRASE_STEP; i--; ) sound.push_back((int16_t)chance(9)); }
static void make_sound(size_t seconds)
{
    static const int longs[][2] = { { 5, 28 }, { 29, 45 }, { 29, 62 }, { 55, 66 }, { 65, 200 } };                 // steps of 10 ms: too short, then the dangerous ones, then the end
    pauses(100);
    while (sound.size() < seconds * RATE) {
        if (real_cutter) says();
        else speaks(10 + (int)chance(chance(5) ? 150 : 600));
        const int *l = longs[chance(5)];
        pauses(l[0] + (int)chance((unsigned)(l[1] - l[0])));
    }
    pauses(300);
}

// ---- the simple cutter. phrase.h says what a cutter promises, and no more: the same number of samples from the same place are the same phrase

static struct { int16_t past[50][PHRASE_STEP], step[PHRASE_STEP]; int have, steps, last, filled, ends; uint64_t at; bool open; } simple;
static void simple_start(struct phrase *p, int16_t *to, int samples)
{
    memset(&simple, 0, sizeof simple);
    p->room = to, p->most = samples / PHRASE_STEP;
}
static enum phrase_event simple_ready(struct phrase *p)
{
    int steps = least((uint32_t)simple.last + 30, (uint32_t)simple.steps);
    if (!chance(4)) steps -= chance(2) ? 1 : (int)chance((unsigned)least((uint32_t)steps, 40));                    // it has thought again
    else if (!chance(8)) steps = simple.steps;
    p->samples = steps * PHRASE_STEP, p->ended = (simple.steps - simple.last) * 10;
    simple.open = false;
    return PHRASE_READY;
}
static enum phrase_event simple_hear(struct phrase *p, const int16_t (*from)[2], int frames, int *used)
{
    *used = 0;
    if (simple.open && simple.filled < 0) simple.filled = 0;
    while (*used < frames) {
        simple.step[simple.filled++] = from[(*used)++][0];
        if (simple.filled < PHRASE_STEP) continue;
        simple.filled = 0, simple.at++;
        bool loud = false;
        for (int16_t s : simple.step) loud |= s > 500;
        if (!simple.open) {
            memcpy(simple.past[simple.at % 50], simple.step, sizeof simple.step);
            simple.have = (int)least((uint32_t)simple.have + 1, 50);
            if (!loud) continue;
            const int n = simple.have;                         // half a second from before it
            for (int i = 0; i < n; i++) memcpy(p->room + i * PHRASE_STEP, simple.past[(simple.at - (unsigned)(n - 1 - i)) % 50], sizeof simple.step);
            simple.open = true, simple.steps = simple.last = n, simple.have = 0;
            simple.ends = chance(3) ? 60 : 50 + (int)chance(30);
            p->first = (simple.at - (unsigned)n) * PHRASE_STEP;
            return PHRASE_BEGINS;
        }
        memcpy(p->room + simple.steps++ * PHRASE_STEP, simple.step, sizeof simple.step);
        if (loud) simple.last = simple.steps;
        p->silent = (simple.steps - simple.last) * 10;
        p->samples = (int)least((uint32_t)simple.last + 30, (uint32_t)simple.steps) * PHRASE_STEP;
        return simple.steps - simple.last >= simple.ends || simple.steps == p->most ? simple_ready(p) : PHRASE_GROWS;
    }
    return PHRASE_NOTHING;
}
static enum phrase_event simple_end(struct phrase *p) { return simple.open ? simple_ready(p) : PHRASE_NOTHING; }

// ---- what was said, and what became of it

static unsigned no_time;
struct heard { std::vector<int16_t> sound; std::string text; int state = -1; bool no_clock = false; uint32_t ended = 0, seen = 0; std::vector<std::string> so_far; };
static std::vector<struct heard> heard(1);                     // by its number
static std::vector<int16_t> just_ready;
static bool broken_off;                                        // by somebody who pulled the microphone out, for example: it may take a moment until the Pi sees that

static void cuts_start(struct phrase *p, unsigned rate, int16_t *to, int samples) { real_cutter ? phrase_start(p, rate, to, samples) : simple_start(p, to, samples); }
static enum phrase_event cuts(struct phrase *p, const int16_t (*from)[2], int frames, int *used)
{
    const enum phrase_event e = (real_cutter ? phrase_hear : simple_hear)(p, from, frames, used);
    if (e == PHRASE_READY) just_ready.assign(p->room, p->room + p->samples), broken_off = false;
    return e;
}
static enum phrase_event cuts_end(struct phrase *p)
{
    const enum phrase_event e = (real_cutter ? phrase_end : simple_end)(p);
    if (e == PHRASE_READY) just_ready.assign(p->room, p->room + p->samples), broken_off = true;
    return e;
}

static void written(uint32_t waited)                           // the phrase that the Pi is busy with
{
    struct heard &h = heard[pi->now.number];
    h.seen = ears_seen(ears);
    if ((int32_t)waited < 0) wrong("phrase %u was begun %d ms before its last word", pi->now.number, -(int32_t)waited);
    if (h.no_clock) return;                                    // as a file
    if (waited + 40 < least(h.ended, PHRASE_AFTER)) wrong("phrase %u was begun %u ms after its last word", pi->now.number, waited);           // 40: the sound comes in pieces
    if (h.ended >= PHRASE_AFTER) earliest = least(earliest, waited), short_ways += waited < 570;
}

static void watch(void)                                        // at the screen: it must never take anything back
{
    for (unsigned n = (unsigned)heard.size(); n <= phrases; n++) {
        struct heard h;
        h.sound = just_ready, h.no_clock = reads || broken_off, h.ended = (uint32_t)cutter.ended;
        if (n != phrases) return wrong("two phrases at once");  // this gets called in time
        heard.push_back(h);
    }
    if (pi && pi->next.number) stopped = 0;                    // it goes on with a real one
    if (stopped && idle) {
        const unsigned n = all_pieces() - stopped_at;
        stopped = 0, more_pieces = n > more_pieces ? n : more_pieces;
    }
    for (unsigned n = phrases > KEPT ? phrases - KEPT + 1 : 1; n <= phrases; n++) {
        const struct spoken *k = speech_spoken(n);
        if (!k) { wrong("phrase %u is gone", n); continue; }
        struct heard &h = heard[n];
        const struct writing &w = k->by[0], &other = k->by[1];
        if (h.state > SAID_WAITS && (h.state != w.state || h.text != w.text)) wrong("phrase %u was written down, and then changed from \"%s\" to \"%s\"", n, h.text.c_str(), w.text);
        if (w.state == SAID_WAITS && *w.text && (h.so_far.empty() || h.so_far.back() != w.text)) h.so_far.push_back(w.text);
        h.state = w.state, h.text = w.text;
        if (other.state == SAID_DONE) wrong("the computer without a network has written phrase %u down", n);
    }
}

// ---- somebody who disturbs

static unsigned shown_, files;
static bool departs, left;
static class Shell *const nobody = (class Shell *)&files;
static class Shell *here(void) { return nobody; }
static bool calm, rests;                                       // calm: nobody may disturb any more. rests: and nobody does

class Somebody : public CTask
{
    void Run(void) override
    {
        for (;;) {
            let_others(1000 + chance(9000));
            while (calm) rests = true, let_others(1000);
            slowness = chance(3) ? chance(8) : chance(80), busy = chance(4) ? 40 : 500;
            switch (chance(6)) {
            case 0: speech_turn(false), let_others(chance(3000)), speech_turn(true); break;
            case 1: plugged = false, let_others(chance(2000)), plugged = true; break;
            case 2: read_file(); break;
            case 3: read_file(); break;
            default: break;
            }
        }
    }
    static void read_file(void)
    {
        const size_t samples = RATE * (1 + chance(8)), from = chance((unsigned)(sound.size() - samples));
        const uint32_t head[] = { 0x46464952, (uint32_t)(36 + 2 * samples), 0x45564157, 0x20746d66, 16, 0x00010001, RATE, 2 * RATE, 0x00100002, 0x61746164, (uint32_t)(2 * samples) };
        wav.assign((const uint8_t *)head, (const uint8_t *)(head + 11));
        wav.insert(wav.end(), (const uint8_t *)&sound[from], (const uint8_t *)&sound[from + samples]);
        departs = !chance(3), left = false;
        const char *trouble = speech_hear("x.wav", [](class Shell *, unsigned n) {
            const struct spoken *k = speech_spoken(n);
            if (!k || k->by[0].state == SAID_WAITS) wrong("a phrase of a file is shown before it is written down");
            shown_++;
        }, [](class Shell *) { return left = left || (departs && !chance(300)); }, here());
        say("file: %s", trouble ? trouble : "heard");
        if (!trouble) files++;
    }
};

// ---- the right texts, from one core and without any hurry

static void alone(struct ears *e) { for (int k; (k = ears_pieces(e)); ) while (k--) ears_piece(e, k); }
static struct ears *slow_ears(void)
{
    const auto place = [](size_t n) { return aligned_alloc(64, (n + 63) / 64 * 64); };
    char *file = (char *)place(model_size), *more = words_size ? (char *)place(words_size) : NULL;
    memcpy(file, model, model_size);
    struct ears *e = ears_start(place(ears_size(file, model_size, LONGEST)), file, model_size, LONGEST);
    if (more) memcpy(more, words_file, words_size), ears_words(e, place(ears_words_size(e, more, words_size)), more, words_size), ears_quick(e, true);
    ears_prepare(e);                                           // as in the Pi. Without it the last bits of the scores are others
    alone(e);
    return e;
}

static void compare(void)
{
    static char raw[sizeof writing::text], tidy[sizeof writing::text];
    struct ears *e = slow_ears();
    uint32_t sum = 0;
    unsigned done = 0, lost = 0, texts = 0, bits = 0;
    for (unsigned n = 1; n < heard.size(); n++) {
        struct heard &h = heard[n];
        if (h.state == SAID_FAILED) { lost++, no_time += h.text == "(no time for this one)"; continue; }
        if (h.state != SAID_DONE) { wrong("phrase %u has never got a text", n); continue; }
        ears_hear(e, h.sound.data(), (int)h.sound.size());
        alone(e);
        ears_text(e, raw, sizeof raw), strcpy(tidy, raw), ears_tidy(tidy);
        if (h.seen != ears_seen(e)) wrong("phrase %u: the numbers behind the text are others", n);
        done++, sum += ears_seen(e), texts += !!*tidy;
        if (h.text != tidy) wrong("phrase %u, %zu samples: \"%s\" instead of \"%s\"", n, h.sound.size(), h.text.c_str(), tidy);
        for (const std::string &part : h.so_far) if (bits++, strncmp(raw, part.c_str(), part.size())) wrong("phrase %u had \"%s\" on its way to \"%s\"", n, part.c_str(), raw);
    }
    const struct speech s = speech();
    char line[300];
    snprintf(line, sizeof line, "%u phrases, %u of them with a text (and %u looks at one that was not ready): each is the right one", done, texts, bits);
    check(!failed && texts > done / 2, line);
    check(s.seen == sum && s.by[0].written == done && written_down == done, "each was written down once: the checksum over all of them is the same");
    snprintf(line, sizeof line, "%u got no text: for %u of them there was no time, and somebody has switched it off. Each was counted once", lost, no_time);
    check(s.by[0].lost + s.by[0].failed == lost && s.by[1].written == 0 && s.by[1].failed + s.by[1].lost == s.phrases && s.phrases == heard.size() - 1, line);
    snprintf(line, sizeof line, "begun in the pause: %u right, %u in vain; %u texts were begun before the pause was over, the first one %u ms after the last word", right, vain, short_ways, earliest);
    check(right > 2 && vain > 2 && right <= done && short_ways, line);
    snprintf(line, sizeof line, "%u, %u, %u and %u pieces on the four cores, %u times one slept in the middle of a piece; %u files; at most %u pieces more after a guess was wrong", pieces[0].load(), pieces[1].load(), pieces[2].load(), pieces[3].load(), in_the_middle.load(), files, more_pieces);
    check(pieces[1] && pieces[2] && pieces[3] && in_the_middle && more_pieces < 60, line);
}

static unsigned wanted;                                        // so many phrases
class Main : public CTask
{
    void Run(void) override
    {
        for (int i = 0; i < 1000 && !ready; i++) let_others(20);
        if (!ready) return wrong("it does not start");
        while (frames_now() < sound.size() - 1 && (phrases < wanted || right < 3 || vain < 3 || !short_ways)) let_others(100);
        // The microphone stays plugged in, but in the middle of a guess nothing comes from it any more (see mic.cpp). What was said has to appear all the same
        for (calm = true; !rests; ) let_others(100);
        while (!guess && frames_now() < sound.size() - 1) let_others(1);
        const bool guessed = guess;
        frozen = frames_now(), frozen_at = ms;
        while (guess && ms - frozen_at < 20000) let_others(20);
        check(guessed && !guess, "a microphone that is there but sends nothing any more: the last phrase is over all the same");
        plugged = !guess;                                      // so that the rest can be looked at
        for (int quiet = 0, i = 0; quiet < 50 && i < 100000; i++) {
            let_others(20);
            const struct speech s = speech();
            quiet = s.by[0].busy || s.by[1].busy || guess || !idle ? 0 : quiet + 1;
        }
        over = true;
        for (pthread_t c : cores) pthread_join(c, NULL);
        compare();
        fflush(stdout);
        exit(failed != 0);
    }
public:
    pthread_t cores[CORES - 1];
};

int main(int argc, char **argv)
{
    wanted = argc > 1 ? (unsigned)atoi(argv[1]) : 20;
    dice = seed_of(argc > 2 ? strtoull(argv[2], 0, 10) : 1);
    model = listen_model(argc > 3 ? atoi(argv[3]) : 0, &model_size, &words_file, &words_size);
    real_cutter = argc > 4 && atoi(argv[4]), talks = argc > 5;
    make_sound(1000);                                          // seconds. It ends much earlier
    settings.speech = true;
    strcpy(settings.send_to[0].name, "mac"), strcpy(settings.send_to[0].host, "mac.local"), settings.send_to[0].port = 80;
    pthread_mutex_lock(&lock);
    sound_from = ms;
    Main *m = new Main;
    speech_start();
    new Somebody;
    for (uintptr_t c = 1; c < CORES; c++) pthread_create(&m->cores[c - 1], NULL, work, (void *)c);
    pthread_mutex_unlock(&lock);
    for (;;) pause();
}
