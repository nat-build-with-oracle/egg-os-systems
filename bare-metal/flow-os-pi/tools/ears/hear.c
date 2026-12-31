// The speech engine of the Pi on this computer: writes down what is said in sound files (16000 Hz, mono, 16 bits).
//   hear [-q] [-w WORDS.bin] [-y] [-j THREADS] [-t] MODEL.ears FILE.wav...
// -q: the quick way (CTC), if the model has both. -w: a file that says which tokens follow each other (ears-words.h), for the quick way.
// -y: numbers in digits and so on (ears-tidy.h). -t: also the time of each kind of step, for all files together
#include "../../src/core/ears-in.h"
#include "../../src/core/ears-tidy.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool alone = true;                                      // one thread: processor time, which other programs do not change as much
static double now(void)
{
    struct timespec t;
    clock_gettime(alone ? CLOCK_PROCESS_CPUTIME_ID : CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
}

static const uint8_t *open_file(const char *path, size_t *size)
{
    const int f = open(path, O_RDONLY);
    struct stat s;
    if (f < 0 || fstat(f, &s)) { perror(path); exit(2); }
    const void *p = mmap(NULL, (size_t)s.st_size, PROT_READ, MAP_PRIVATE, f, 0);
    if (p == MAP_FAILED) { perror(path); exit(2); }
    close(f);
    *size = (size_t)s.st_size;
    return p;
}

static const int16_t *sound_of(const char *path, int *samples)                    // the part "data" of a WAV file
{
    size_t n;
    const uint8_t *w = open_file(path, &n);
    const uint8_t *format = NULL;
    for (size_t at = 12; at + 8 <= n;) {
        uint32_t size;
        memcpy(&size, w + at + 4, 4);
        if (!memcmp(w + at, "fmt ", 4)) format = w + at + 8;
        if (!memcmp(w + at, "data", 4)) {
            if (size > n - at - 8) size = (uint32_t)(n - at - 8);
            if (!format || memcmp(format, "\1\0\1\0\x80\x3e\0\0", 8) || memcmp(format + 14, "\20\0", 2)) break;
            *samples = (int)(size / 2);
            return (const int16_t *)(const void *)(w + at + 8);
        }
        at += 8 + (size_t)size + size % 2;
    }
    fprintf(stderr, "%s: 16000 Hz, mono, 16 bits are needed\n", path);
    exit(2);
}

// ---- threads that share the pieces of a step
static struct ears *engine;
static int threads = 1, count, next, busy;
static unsigned turn;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t start = PTHREAD_COND_INITIALIZER, end = PTHREAD_COND_INITIALIZER;

static void *helper(void *nothing)
{
    (void)nothing;
    unsigned seen = 0;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (turn == seen) pthread_cond_wait(&start, &lock);
        seen = turn;
        pthread_mutex_unlock(&lock);
        for (int i; (i = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED)) < count;) ears_piece(engine, i);
        pthread_mutex_lock(&lock);
        if (!--busy) pthread_cond_signal(&end);
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

static void step(int pieces)
{
    if (threads == 1 || pieces == 1) {
        for (int i = 0; i < pieces; i++) ears_piece(engine, i);
        return;
    }
    pthread_mutex_lock(&lock);
    count = pieces, next = 0, busy = threads - 1, turn++;
    pthread_cond_broadcast(&start);
    pthread_mutex_unlock(&lock);
    for (int i; (i = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED)) < pieces;) ears_piece(engine, i);
    pthread_mutex_lock(&lock);
    while (busy) pthread_cond_wait(&end, &lock);
    pthread_mutex_unlock(&lock);
}

int main(int n, char **argument)
{
#define NAME(x) [x] = #x
    static const char *const names[] = {
        NAME(MEL), NAME(LEVEL), NAME(HALVE), NAME(HALVE_AGAIN), NAME(SUB), NAME(SINES), NAME(PLACE), NAME(PLACE_ROWS), NAME(PLACE_PACK),
        NAME(FF1), NAME(FF1_IN), NAME(FF1_BEND), NAME(FF1_OUT), NAME(ATT), NAME(ATT_QKV), NAME(ATT_LOOK), NAME(ATT_MIX), NAME(ATT_OUT),
        NAME(CONV), NAME(CONV_IN), NAME(CONV_GATE), NAME(CONV_DEEP), NAME(CONV_OUT), NAME(FF2), NAME(FF2_IN), NAME(FF2_BEND), NAME(FF2_OUT),
        NAME(LAST), NAME(CTC_IN), NAME(CTC_GATE), NAME(CTC_DEEP), NAME(CTC_OUT), NAME(CTC_NEXT), NAME(SCORE), NAME(BEST), NAME(FOLLOW),
        NAME(HEAR), NAME(GATES), NAME(CELL), NAME(AHEAD),
    };
    static double spent[READY + 1];
    static long steps[READY + 1], pieces[READY + 1];
    bool quick = false, times = false, tidy = false;
    const char *words = NULL;
    int at = 1;
    for (; at < n && argument[at][0] == '-'; at++) {
        if (argument[at][1] == 'q') quick = true;
        else if (argument[at][1] == 't') times = true;
        else if (argument[at][1] == 'y') tidy = true;
        else if (argument[at][1] == 'w' && at + 1 < n) words = argument[++at];
        else if (argument[at][1] == 'j' && at + 1 < n) threads = most(1, least(atoi(argument[++at]), EARS_HANDS));
    }
    if (n - at < 2) return fprintf(stderr, "hear [-q] [-w WORDS.bin] [-y] [-j THREADS] [-t] MODEL.ears FILE.wav...\n"), 2;
    size_t size;
    const void *model = open_file(argument[at], &size);
    const size_t need = ears_size(model, size, 60 * EARS_RATE);
    if (!need) return fprintf(stderr, "%s: no model that I can use\n", argument[at]), 2;
    void *memory = aligned_alloc(64, need);
    memset(memory, 0xff, need);
    engine = ears_start(memory, model, size, 60 * EARS_RATE);
    if (!engine) return fprintf(stderr, "no start\n"), 2;
    ears_quick(engine, quick);
    if (words) {
        size_t bytes;
        const void *file = open_file(words, &bytes);
        const size_t more = ears_words_size(engine, file, bytes);
        if (!more || !ears_words(engine, aligned_alloc(64, more), file, bytes))
            return fprintf(stderr, "%s: no good file, or made for another model\n", words), 2;
    }
    alone = threads == 1;
    for (int i = 1; i < threads; i++) {
        pthread_t t;
        pthread_create(&t, NULL, helper, NULL);
    }
    double seconds = 0, all = 0;
    for (at++; at < n; at++) {
        int samples;
        const int16_t *sound = sound_of(argument[at], &samples);
        const double begin = now();
        ears_hear(engine, sound, samples);
        double before = begin;
        for (int p; (p = ears_pieces(engine));) {
            step(p);
            const double t = now();
            spent[engine->step] += t - before, steps[engine->step]++, pieces[engine->step] += p;
            before = t;
        }
        all += now() - begin;
        seconds += samples / (double)EARS_RATE;
        static char text[65536];
        ears_text(engine, text, sizeof text);
        if (tidy) ears_tidy(text);
        const char *name = strrchr(argument[at], '/');
        printf("%s\t%s\n", name ? name + 1 : argument[at], text);
        fflush(stdout);
        munmap((void *)((uintptr_t)sound & ~(uintptr_t)4095), (size_t)samples * 2);
    }
    if (times) {
        for (int i = 0; i < READY; i++)
            if (steps[i]) fprintf(stderr, "%-12s %8.1f ms %5.1f %%  %5ld times, %5.1f pieces of %7.3f ms\n", names[i], 1e3 * spent[i],
                                  100 * spent[i] / all, steps[i], (double)pieces[i] / (double)steps[i],
                                  1e3 * spent[i] * threads / (double)pieces[i]);
        fprintf(stderr, "%.1f s of sound in %.2f s%s with %d threads\n", seconds, all, alone ? " of processor time" : "", threads);
    }
    return 0;
}
