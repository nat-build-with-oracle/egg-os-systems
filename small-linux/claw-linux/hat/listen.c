// Writes down what is said. stdin: the microphones, as hat gives them (48000 frames a second, 16 bits, left and right). stdout: a line for each event:
//
//   BEGINS                    somebody speaks
//   GROWS WORDS               so far, while somebody still speaks. Only for the eyes: the next one, or SAID, may say it otherwise
//   ENDS                      nobody speaks any more: now it writes down
//   CUT                       instead of ENDS: 20 s are full and somebody speaks on. The next BEGINS belongs to the same talk
//   LOST                      right after one of these two: too much at once, nobody writes this one down
//
// And for each one that is not lost, in the same order, as soon as it is written down, so also after the next BEGINS:
//
//   NOTHING                   it was no word after all
//   SAID SECONDS MS CUT WORDS   so long it was, so many ms it took to write down; CUT 1: it goes on in the next one, and WORDS may be empty
//
//   listen MODEL [WORDS [RATE]]      ears.bin and words.bin of Flow OS. RATE: 48000, if nobody says otherwise
//
// When stdin ends it tells two checksums, those that "bench ears" of Flow OS shows for the same sound: what is written here must be what is written there.
//
// The cutter and the ears are phrase.c and ears.c of Flow OS as they are (../../../bare-metal/flow-os-pi/src/core). What was said goes to stdout only: no word of it to stderr, which
// may become a log. Three threads write down, at the lowest priority but one, so the sound never waits: it is read by a thread of its own.
#define _GNU_SOURCE
#include "ears.h"
#include "ears-tidy.h"
#include "ears-words.h"
#include "phrase.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { HANDS = 3, WAITING = 4, MOST = PHRASE_RATE * 20 };
struct piece { int samples, cut; int16_t sound[MOST]; };
static struct piece *line[WAITING];                            // phrases that wait for the ears, the oldest first
static int waiting; static bool ended;
static struct piece draft; static bool draft_full, drafting, given_up; static double not_before;                  // the sentence so far, for GROWS
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t news = PTHREAD_COND_INITIALIZER;
static struct ears *ears;
static uint32_t text_sum = 2166136261u, thoughts; static int phrases;
static pthread_barrier_t begin, done;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void out(const char *s) { for (size_t n = strlen(s); n; ) { const ssize_t w = write(1, s, n); if (w > 0) s += w, n -= w; else if (errno != EINTR) exit(0); } }

static void help(void)                                         // nothing to do just now: the others end their pieces in a millisecond or two
{
    while (ears_done(ears) < 1) if (!ears_help(ears)) sched_yield();
}
static void *hand(void *a) { (void)a; setpriority(PRIO_PROCESS, 0, 10); for (;;) { pthread_barrier_wait(&begin); help(); pthread_barrier_wait(&done); } return NULL; }
static void work(void) { pthread_barrier_wait(&begin); help(); pthread_barrier_wait(&done); }

static const void *file(const char *name, size_t *n)
{
    struct stat s; const int fd = open(name, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &s) || !s.st_size) return NULL;
    const void *at = mmap(NULL, *n = s.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd);
    return at == MAP_FAILED ? NULL : at;
}
static void *room(size_t n) { void *p; return posix_memalign(&p, 64, n) ? NULL : p; }

static void write_down(const struct piece *p, char *to, size_t size, int *ms)
{
    const double t = now();
    ears_hear(ears, p->sound, p->samples); work();
    ears_text(ears, to, size); ears_tidy(to); *ms = (int)((now() - t) * 1000);
    for (const char *c = to; *c; c++) text_sum = (text_sum ^ (unsigned char)*c) * 16777619u;
    text_sum = (text_sum ^ '\n') * 16777619u, thoughts += ears_seen(ears), phrases++;
}

// The whole sentence so far, anew each time. A sentence that is over never waits for it: in_line() gives the draft up, and the ears let go after 2 ms at most. Then a pause, half as long
// again as the draft took: so they work for two fifths of the time, as in claw-pi. With the lock, which it gives back
static void write_draft(char *words, char *all, size_t size)
{
    const double t = now();
    draft_full = false, drafting = true, given_up = false;
    ears_hear(ears, draft.sound, draft.samples);               // with the lock: it takes back an ears_stop, so none may come in between
    pthread_mutex_unlock(&lock); work(); pthread_mutex_lock(&lock);
    const bool good = !given_up; const double took = now() - t;
    drafting = false, not_before = now() + (took * 1.5 > .6 ? took * 1.5 : .6);
    pthread_mutex_unlock(&lock);
    if (!good) return;
    ears_text(ears, words, 8192); ears_tidy(words);
    for (char *c = words; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    if (*words) snprintf(all, size, "GROWS %s\n", words), out(all);
}
static void grows(const struct phrase *c)
{
    static int last;
    if (c->samples < PHRASE_RATE * 5 / 4 || c->samples == last) return;                                               // too short for a word, or nobody has said more
    pthread_mutex_lock(&lock);
    if (!waiting && !draft_full && !drafting && now() >= not_before) {
        draft.samples = last = c->samples; memcpy(draft.sound, c->room, c->samples * 2);
        draft_full = true, pthread_cond_signal(&news);
    }
    pthread_mutex_unlock(&lock);
}

static void *writer(void *a)                                   // one phrase after the other
{
    (void)a; static char words[8192], all[8300];
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!waiting && !draft_full && !ended) pthread_cond_wait(&news, &lock);
        if (!waiting && draft_full) { write_draft(words, all, sizeof all); continue; }
        struct piece *p = waiting ? line[0] : NULL;
        pthread_mutex_unlock(&lock);
        if (!p) return NULL;
        int ms; write_down(p, words, sizeof words, &ms);
        for (char *c = words; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
        if (*words || p->cut) snprintf(all, sizeof all, "SAID %.1f %d %d %s\n", p->samples / (double)PHRASE_RATE, ms, p->cut, words); else strcpy(all, "NOTHING\n");
        out(all);
        pthread_mutex_lock(&lock); memmove(line, line + 1, --waiting * sizeof *line); pthread_mutex_unlock(&lock); free(p);
    }
}

// A phrase is over, but whether somebody speaks on is known only with the next step of the cutter: until then its sound is kept here, because the cutter forgets it
static struct piece *over;
static void keep(const struct phrase *c)
{
    if ((over = malloc(sizeof *over))) over->samples = c->samples, memcpy(over->sound, c->room, c->samples * 2);
}
static void in_line(bool goes_on)
{
    static int lost;
    struct piece *const p = over; bool good = false;
    over = NULL;
    pthread_mutex_lock(&lock); draft_full = false; if (drafting) given_up = true, ears_stop(ears); pthread_mutex_unlock(&lock);
    out(goes_on ? "CUT\n" : "ENDS\n");                       // before the writer has it: SAID comes later
    if (p) {
        p->cut = goes_on;
        pthread_mutex_lock(&lock); if (waiting < WAITING) line[waiting++] = p, good = true; pthread_cond_signal(&news); pthread_mutex_unlock(&lock);
    }
    if (!good) { free(p); out("LOST\n"); fprintf(stderr, "listen: too much at once, %d phrases lost\n", ++lost); }
}

int main(int n, char **a)
{
    const int rate = n == 4 ? atoi(a[3]) : 48000;
    if (n < 2 || n > 4 || (rate != 48000 && rate != 16000)) { fprintf(stderr, "listen MODEL [WORDS [48000 | 16000]]\n"); return 2; }
    size_t size, more; const void *model = file(a[1], &size);
    const size_t need = model ? ears_size(model, size, MOST) : 0;
    void *memory = need ? room(need) : NULL;
    if (!memory || !(ears = ears_start(memory, model, size, MOST))) { fprintf(stderr, "listen: %s is no model for these ears\n", a[1]); return 1; }
    pthread_barrier_init(&begin, NULL, HANDS); pthread_barrier_init(&done, NULL, HANDS);
    setpriority(PRIO_PROCESS, 0, 10);
    for (int i = 1; i < HANDS; i++) { pthread_t t; if (pthread_create(&t, NULL, hand, NULL)) return 1; }
    if (n > 2) {
        const void *w = file(a[2], &more); const size_t m = w ? ears_words_size(ears, w, more) : 0; void *at = m ? room(m) : NULL;
        if (at && ears_words(ears, at, w, more)) ears_quick(ears, true);                                              // as Flow OS: the quick way, and what it lacks comes from the words
        else fprintf(stderr, "listen: %s does not belong to these ears: without it\n", a[2]);
    }
    const double t = now(); ears_prepare(ears); work();
    fprintf(stderr, "listen: ready after %.1f s, %.0f MB\n", now() - t, (need + size) / 1e6);

    pthread_t w; pthread_attr_t normal; pthread_attr_init(&normal); if (pthread_create(&w, &normal, writer, NULL)) return 1;
    setpriority(PRIO_PROCESS, 0, 0);                           // this thread only: Linux takes it for one thread

    static struct phrase cutter; static int16_t sound[MOST], in[480][2]; size_t have = 0; bool ends = false;
    phrase_start(&cutter, rate, sound, MOST); cutter.pause = 1000;                                                   // as in claw-pi: somebody who thinks for a moment has not ended
    for (ssize_t r; (r = read(0, (char *)in + have, sizeof in - have)) > 0 || (r < 0 && errno == EINTR); ) {
        if (r < 0) continue;
        if ((have += r) < sizeof in) continue;
        have = 0;
        for (int at = 0, used; at < 480; at += used) {
            const enum phrase_event e = phrase_hear(&cutter, (const int16_t (*)[2])in + at, 480 - at, &used);
            if (ends) ends = false, in_line(e == PHRASE_BEGINS && !used);      // it begins without a new sample: that is the rest of the one before
            if (e == PHRASE_BEGINS) out("BEGINS\n");
            if (e == PHRASE_GROWS) grows(&cutter);
            if (e == PHRASE_READY) keep(&cutter), ends = true;
        }
    }
    const bool rest = phrase_end(&cutter) == PHRASE_READY;
    if (ends) in_line(rest), rest ? out("BEGINS\n") : (void)0;
    if (rest) keep(&cutter), in_line(false);
    pthread_mutex_lock(&lock); ended = true; pthread_cond_signal(&news); pthread_mutex_unlock(&lock); pthread_join(w, NULL);
    fprintf(stderr, "listen: %d phrases, text %08x, thoughts %08x\n", phrases, text_sum, thoughts);
    return 0;
}
