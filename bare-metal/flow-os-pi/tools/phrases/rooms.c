// Sentences said softly and in rooms that are not silent, on this computer: what the cutter (src/core/phrase.c) makes of them, what the model
// writes down, and whether the early start in the pause (src/pi/listen.cpp) ever changes a letter. rooms.py compiles it, starts a few of
// them side by side and makes a table of what they write.
//   rooms [-n SENTENCES] [-p PART/PARTS] [-l LOUD,...] [-d DISTANCE,...] [-r ROOM,...] [-w] [-c] EARS.bin WORDS.bin FOLDER
// FOLDER: WAV files, 16000 Hz, mono, 16 bits or floating point, the first ones by name. LOUD: of the voice while it speaks, dB below the
// loudest there is. DISTANCE: so many dB below the voice is the room. -w: also the words, to look at. One line comes for each sentence in
// each room, in the order of "head" below. -c: only the cutter, without the model: 20 times as quick, and what is about texts stays 0.
#include "../../src/core/ears.h"
#include "../../src/core/phrase.h"
#include "../../src/core/thai.h"
#include <dirent.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.283185307179586
enum { RATE = PHRASE_RATE, LONGEST = PHRASE_STEPS * PHRASE_STEP, BEFORE = 3 * RATE, AFTER = 4 * RATE, CLIP = 40 * RATE,
       ALL = BEFORE + CLIP + AFTER, TURN = RATE / 50, PHRASES = 40, TEXT = 4096, LETTERS = 3000, CLIPS = 2000 };

static const char head[] = "clip\tloud\troom\tdistance"
    "\tclean"                      // so many phrases it is without any room, at normal loudness
    "\tpieces\tothers"             // phrases with something of the sentence, and those without
    "\topen"                       // 1: 4 s behind the sentence its phrase was not over yet
    "\tbegins\tends"               // ms from the first and last voice of the clean one to the edge of the phrases; below 0: something is missing
    "\tmissing"                    // ms of what the phrases of the clean one hold, without their edges, that are in none here
    "\twaited"                     // ms from the last voice until the phrase was READY
    "\tdiffer\tdropped"            // phrases whose early text is another one; that nobody had time for
    "\tguesses\tvain"              // begun in a pause; and thrown away again
    "\tletters\twrong_whole\twrong_cut"        // of the clean text; how many are others if the noisy sentence is not cut; if it is
    "\tfirst_whole\tlast_whole\tfirst_cut\tlast_cut";                  // 1: its first or last word is missing

static void *need(void *p) { if (!p) exit((fprintf(stderr, "not enough memory\n"), 2)); return p; }

static void *file(const char *path, size_t *n)                 // at a multiple of 64
{
    FILE *f = fopen(path, "rb");
    if (!f) exit((perror(path), 2));
    fseek(f, 0, SEEK_END), *n = (size_t)ftell(f), rewind(f);
    void *p = need(aligned_alloc(64, (*n + 127) / 64 * 64));
    if (fread(p, 1, *n, f) != *n) exit((perror(path), 2));
    fclose(f);
    return p;
}

// ---- the sound

static uint32_t random_state;
static double noise(void)
{
    random_state = random_state * 1664525 + 1013904223;
    return (double)(int32_t)random_state / 2147483648.0;
}

static int16_t limited(double v) { return (int16_t)lrint(fmax(-32768, fmin(32767, v))); }

static float *clip(const char *path, int *length)              // as loud as 1 while somebody speaks
{
    size_t n;
    uint8_t *w = file(path, &n);
    uint16_t kind = 0, channels = 0, bits = 0;
    uint32_t rate = 0, size;
    float *x = need(calloc(CLIP, sizeof *x));
    *length = 0;
    for (size_t at = 12; at + 8 <= n; at += 8 + (size_t)size + size % 2) {
        memcpy(&size, w + at + 4, 4);
        if (size > n - at - 8) size = (uint32_t)(n - at - 8);
        const uint8_t *d = w + at + 8;
        if (!memcmp(w + at, "fmt ", 4) && size >= 16)
            memcpy(&kind, d, 2), memcpy(&channels, d + 2, 2), memcpy(&rate, d + 4, 4), memcpy(&bits, d + 14, 2);
        if (memcmp(w + at, "data", 4)) continue;
        if (rate != RATE || channels != 1 || !((kind == 1 && bits == 16) || (kind == 3 && bits == 32))) break;
        for (*length = 0; *length < (int)(size / (bits / 8)) && *length < CLIP; ++*length) {
            int16_t v;
            if (bits == 16) memcpy(&v, d + 2 * *length, 2), x[*length] = v;
            else memcpy(&x[*length], d + 4 * *length, 4);
        }
    }
    free(w);
    if (*length < RATE) exit((fprintf(stderr, "%s: 16000 Hz, mono, 16 bits or floating point are needed\n", path), 2));
    // how loud: of all steps of 10 ms those that are less than 20 dB below the loud ones, so that the pauses do not count
    static double step[CLIP / PHRASE_STEP], order[CLIP / PHRASE_STEP];
    const int steps = *length / PHRASE_STEP;
    for (int s = 0; s < steps; s++) {
        double sum = 0;
        for (int i = s * PHRASE_STEP; i < (s + 1) * PHRASE_STEP; i++) sum += x[i] * (double)x[i];
        step[s] = sum / PHRASE_STEP;
        int k = s;
        for (; k && order[k - 1] > step[s]; k--) order[k] = order[k - 1];
        order[k] = step[s];
    }
    double sum = 0;
    int many = 0;
    for (int s = 0; s < steps; s++) if (step[s] > order[steps * 95 / 100] / 100) sum += step[s], many++;
    const double loud = sqrt(sum / many);
    for (int i = 0; i < *length; i++) x[i] = (float)(x[i] / loud);
    return x;
}

static char *names[CLIPS];
static int clips;
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static const char *path_of(const char *folder, int k)
{
    static char path[2000];
    snprintf(path, sizeof path, "%s/%s", folder, names[k]);
    return path;
}

enum room { SILENCE, QUIET, FAN, HUM, PEOPLE, ROOMS };
static const char *const room_name[] = { "silence", "quiet", "fan", "hum", "people" };

static void room(enum room r, int k, const char *folder, float *to, int n)               // as loud as 1, always the same for clip k
{
    memset(to, 0, (size_t)n * sizeof *to);
    random_state = 12345u + 7919u * (unsigned)k + 104729u * r;
    for (int i = 0; i < 100; i++) noise();
    double a = 0, b = 0, c = 0, turn = TAU * noise(), sum = 0;
    switch (r) {
    case QUIET:                                                // what is left when nobody moves: the lower, the louder, 3 dB for each half
        for (int i = 0; i < n; i++) {
            const double w = noise() + noise();
            a = 0.99765 * a + w * 0.0990460, b = 0.96300 * b + w * 0.2965164, c = 0.57000 * c + w * 1.0526913;
            to[i] = (float)(a + b + c + w * 0.1848);
        }
        break;
    case FAN:                                                  // air, mostly below 800 Hz, a little louder with each blade, and the tone of these
        for (int i = 0; i < n; i++) {
            const double w = noise() + noise(), blade = turn + TAU * 87 * i / RATE;
            a += 0.27 * (w - a), b += 0.27 * (a - b);
            to[i] = (float)((b + 0.05 * w) * (1 + 0.2 * sin(blade)) + 0.08 * sin(blade) + 0.05 * sin(2 * blade));
        }
        break;
    case HUM:                                                  // the mains, a bad cable: up to 1950 Hz, the odd ones louder, and a little hiss
        for (int i = 0; i < n; i++)
            for (int h = 1; h < 40; h++) to[i] += (float)(sin(h * (turn + TAU * 50 * i / RATE)) / (h % 2 ? h : 3 * h));
        for (int i = 0; i < n; i++) to[i] += (float)(0.03 * (noise() + noise()));
        break;
    case PEOPLE:                                               // four others, one sentence of the folder after the other
        for (int who = 0; who < 4; who++) {
            int next = k + 1 + 29 * who, length;
            for (int at = -(int)(fabs(noise()) * 4 * RATE); at < n; at += length, next += 7) {
                if (next % clips == k) next++;
                float *x = clip(path_of(folder, next % clips), &length);
                for (int i = at < 0 ? -at : 0; i < length && at + i < n; i++) to[at + i] += x[i];
                free(x);
            }
        }
        break;
    default: return;
    }
    for (int i = 0; i < n; i++) sum += to[i] * (double)to[i];
    const float loud = (float)sqrt(sum / n);
    for (int i = 0; i < n; i++) to[i] /= loud;
}

// ---- the model: one engine writes as the Pi does, the other one only what is finished

static struct ears *open_ears(const void *model, size_t n, const void *words, size_t more)
{
    const size_t size = ears_size(model, n, CLIP);
    struct ears *e = size ? ears_start(need(aligned_alloc(64, size)), model, n, CLIP) : NULL;
    const size_t room = e ? ears_words_size(e, words, more) : 0;
    if (!room || !ears_words(e, need(aligned_alloc(64, room)), words, more)) exit((fprintf(stderr, "ears.bin and words.bin are of no use\n"), 2));
    ears_quick(e, 1);
    return e;
}

static void write_down(struct ears *e, const int16_t *sound, int samples, char *to)
{
    *to = 0;
    if (!e) return;
    ears_hear(e, sound, samples);
    while (ears_done(e) < 1) ears_help(e);
    ears_text(e, to, TEXT);
}

// ---- src/pi/listen.cpp, without everything around it. The names are the same there

struct job { int16_t *sound; int samples, number; };
static struct { struct job now, next; } pi;
static struct ears *ears;                                      // NULL: only the cutter works, and texts are empty
static bool idle, guess, waits;                                // waits: the text is there, the phrase is not over
static uint64_t guess_first;
static int phrases, guesses, vain, dropped;
static struct { int64_t first, told; int samples; bool lost; int16_t *sound; char early[TEXT]; } said[PHRASES + 1];

static bool guess_fits(const struct phrase *p) { return guess && p->samples == pi.now.samples && p->first == guess_first; }

static void guess_wrong(void)
{
    if (!guess) return;
    guess = false, vain++;
    if (!idle) ears_stop(ears);
}

static void guess_look(const struct phrase *p, const int16_t *sound)
{
    if (!guess_fits(p)) guess_wrong();
    if (!ears || guess || !idle || p->silent < PHRASE_AFTER || pi.now.number || pi.next.number) return;
    memcpy(pi.now.sound, sound, (size_t)p->samples * sizeof *sound);
    pi.now.samples = p->samples, guess_first = p->first;
    guess = true, guesses++;
}

static void hand_out(const struct phrase *p, const int16_t *sound, int64_t told)
{
    if (phrases == PHRASES) exit((fprintf(stderr, "more than %d phrases\n", PHRASES), 2));
    const int number = ++phrases;
    said[number].first = (int64_t)p->first, said[number].samples = p->samples, said[number].told = told, said[number].lost = false;
    said[number].sound = need(malloc((size_t)p->samples * sizeof *sound));
    memcpy(said[number].sound, sound, (size_t)p->samples * sizeof *sound);
    *said[number].early = 0;
    if (!ears) return;
    const bool right = guess_fits(p);
    if (!right) guess_wrong();
    struct job *j = right ? &pi.now : &pi.next;
    if (j->number) dropped++, said[j->number].lost = true;
    if (!right) memcpy(j->sound, sound, (size_t)p->samples * sizeof *sound);
    j->samples = p->samples, j->number = number;
    if (right) guess = false;
}

static void work(int pieces)                                   // the task "ears", for as long as this many pieces take
{
    while (ears) {
        if (idle) {
            if (!guess && !pi.now.number && !pi.next.number) return;
            idle = false;
            if (!guess && !pi.now.number) {
                const struct job j = pi.now;
                pi.now = pi.next, pi.next = j, pi.next.number = 0;
            }
            ears_hear(ears, pi.now.sound, pi.now.samples);
            waits = false;
        }
        while (!waits && pieces && ears_done(ears) < 1) ears_help(ears), pieces--;
        if (!waits && ears_done(ears) < 1) return;
        waits = true;
        if (guess) return;
        if (pi.now.number) ears_text(ears, said[pi.now.number].early, TEXT);
        pi.now.number = 0, idle = true, waits = false;
    }
}

static bool listen(const int16_t *x, int n, int pace)          // -> said. true: at the end a phrase was still open
{
    static struct phrase cutter;
    static int16_t room[LONGEST], some[TURN][2];
    for (int i = 1; i <= phrases; i++) free(said[i].sound);
    phrases = guesses = vain = dropped = 0;
    idle = true, guess = waits = false, pi.now.number = pi.next.number = 0;
    phrase_start(&cutter, RATE, room, LONGEST);
    for (int at = 0; at + TURN <= n; at += TURN) {             // every 20 ms the Pi takes what has come
        for (int i = 0; i < TURN; i++) some[i][0] = some[i][1] = x[at + i];
        for (int done = 0, used; done < TURN; done += used)
            switch (phrase_hear(&cutter, some + done, TURN - done, &used)) {
            case PHRASE_READY: hand_out(&cutter, room, at + done + used); break;
            case PHRASE_GROWS: guess_look(&cutter, room); break;
            default: break;
            }
        work(pace);
    }
    const bool open = phrase_end(&cutter) == PHRASE_READY;
    if (open) hand_out(&cutter, room, n);
    guess_wrong();
    for (int i = 0; i < 3; i++) work(1 << 30);
    return open;
}

// ---- two texts

struct letters { int n; uint64_t is[LETTERS]; bool begins[LETTERS]; };                   // without spaces. begins: a word, very probably

static void letters(const char *text, struct letters *to)
{
    static struct thai t[LETTERS + 1];
    const int n = thai_read(t, LETTERS, text, strlen(text));
    to->n = 0;
    for (int i = 0; i < n; i++) {
        if (thai_code(&t[i]) == ' ') continue;
        to->begins[to->n] = !to->n || t[i].cut >= THAI_WORD || thai_code(&t[i - 1]) == ' ';
        to->is[to->n++] = (uint64_t)t[i].letter << 24 | (uint64_t)t[i].above[0] << 16 | (uint64_t)t[i].above[1] << 8 | t[i].below;
    }
}

// How many letters are to be changed, taken away or put in. gone: of the first and the last word of the clean text (of two letters at least)
// half or more have nothing in their place. A word that was heard as another one is not gone
static int compare(const struct letters *clean, const char *text, bool gone[2])
{
    static struct letters is;
    static uint16_t d[LETTERS + 1][LETTERS + 1];
    static bool missing[LETTERS];
    letters(text, &is);
    for (int i = 0; i <= clean->n; i++)
        for (int k = 0; k <= is.n; k++) {
            int best = !i ? k : !k ? i : d[i - 1][k - 1] + (clean->is[i - 1] != is.is[k - 1]);
            if (i && k && d[i - 1][k] + 1 < best) best = d[i - 1][k] + 1;
            if (i && k && d[i][k - 1] + 1 < best) best = d[i][k - 1] + 1;
            d[i][k] = (uint16_t)best;
        }
    for (int i = clean->n, k = is.n; i || k; ) {
        if (i && k && d[i][k] == d[i - 1][k - 1] + (clean->is[i - 1] != is.is[k - 1])) missing[--i] = false, k--;
        else if (i && d[i][k] == d[i - 1][k] + 1) missing[--i] = true;
        else k--;
    }
    int first = 2, last = clean->n - 2, none = 0;
    gone[0] = gone[1] = false;
    if (clean->n < 4) return d[clean->n][is.n];
    while (first < clean->n && !clean->begins[first]) first++;
    while (last > 0 && !clean->begins[last]) last--;
    for (int i = 0; i < first; i++) none += missing[i];
    gone[0] = 2 * none >= first, none = 0;
    for (int i = last; i < clean->n; i++) none += missing[i];
    gone[1] = 2 * none >= clean->n - last;
    return d[clean->n][is.n];
}

static int numbers(char *from, double *to)                     // "a,b,c"
{
    int n = 0;
    for (char *s = strtok(from, ","); s && n < 20; s = strtok(NULL, ",")) to[n++] = atof(s);
    return n;
}

int main(int count, char **a)
{
    int sentences = 120, part = 0, parts = 1, at = 1, louds, distances;
    char loud_text[200] = "-26,-38,-50,-62", distance_text[200] = "30,20,10,5", rooms[200] = "silence,quiet,fan,hum,people";
    double loud[20], distance[20];
    bool words = false, only_cut = false;
    for (; at < count && a[at][0] == '-'; at++) {
        const char o = a[at][1];
        if (o == 'w') { words = true; continue; }
        if (o == 'c') { only_cut = true; continue; }
        if (++at == count) break;
        if (o == 'n') sentences = atoi(a[at]);
        if (o == 'p') sscanf(a[at], "%d/%d", &part, &parts);
        if (o == 'l') snprintf(loud_text, sizeof loud_text, "%s", a[at]);
        if (o == 'd') snprintf(distance_text, sizeof distance_text, "%s", a[at]);
        if (o == 'r') snprintf(rooms, sizeof rooms, "%s", a[at]);
    }
    if (count - at != 3) return fprintf(stderr, "rooms [-n SENTENCES] [-p PART/PARTS] [-l LOUD,...] [-d DISTANCE,...] [-r ROOM,...] [-w] [-c] "
        "EARS.bin WORDS.bin FOLDER\n"), 2;
    louds = numbers(loud_text, loud), distances = numbers(distance_text, distance);
    DIR *folder = opendir(a[at + 2]);
    if (!folder) return perror(a[at + 2]), 2;
    for (struct dirent *e; (e = readdir(folder)) && clips < CLIPS; ) {
        const char *end = strrchr(e->d_name, '.');
        if (end && !strcmp(end, ".wav")) names[clips++] = need(strdup(e->d_name));
    }
    closedir(folder);
    qsort(names, (size_t)clips, sizeof *names, by_name);
    if (clips > sentences) clips = sentences;
    if (clips < 2) return fprintf(stderr, "%s: no WAV files\n", a[at + 2]), 2;

    struct ears *calm = NULL;
    if (!only_cut) {
        size_t n, more;
        const void *model = file(a[at], &n), *next = file(a[at + 1], &more);
        ears = open_ears(model, n, next, more), calm = open_ears(model, n, next, more);
    }
    pi.now.sound = need(malloc(LONGEST * sizeof(int16_t))), pi.next.sound = need(malloc(LONGEST * sizeof(int16_t)));
    if (!part) printf("%s\n", head);

    static float around[ALL];
    static int16_t x[ALL];
    static char whole[TEXT], cut[PHRASES * TEXT], text[TEXT];
    static struct letters clean;
    static bool wanted[ALL];
    for (int k = part; k < clips; k += parts) {
        int length;
        float *voice = clip(path_of(a[at + 2], k), &length);
        const int all = BEFORE + length + AFTER;
        // The clean one: its text, and where the cutter finds its voice
        for (int i = 0; i < all; i++) x[i] = 0;
        for (int i = 0; i < length; i++) x[BEFORE + i] = limited(voice[i] * 32768 * pow(10, -26 / 20.));
        write_down(calm, x + BEFORE, length, whole);
        letters(whole, &clean);
        listen(x, all, 12);
        const int usual = phrases;
        const int64_t begin = usual ? said[1].first + RATE * PHRASE_BEFORE / 1000 : BEFORE,
            end = usual ? said[usual].first + said[usual].samples - RATE * PHRASE_AFTER / 1000 : BEFORE + length;
        for (int i = 0; i < all; i++) wanted[i] = false;
        for (int i = 1; i <= usual; i++)
            for (int s = RATE * PHRASE_BEFORE / 1000; s < said[i].samples - RATE * PHRASE_AFTER / 1000; s++) wanted[said[i].first + s] = true;
        if (words) printf("# %s\tclean\t%s\n", names[k], whole);
        for (int r = 0; r < ROOMS; r++) {
            if (!strstr(rooms, room_name[r])) continue;
            room((enum room)r, k, a[at + 2], around, all);
            for (int j = 0; j < louds * (r == SILENCE ? 1 : distances); j++) {
                const double l = loud[j % louds], away = r == SILENCE ? 99 : distance[j / louds];
                const double v = 32768 * pow(10, l / 20), q = v * pow(10, -away / 20);
                for (int i = 0; i < all; i++) {
                    const double s = around[i] * q + (i >= BEFORE && i < BEFORE + length ? voice[i - BEFORE] * v : 0);
                    x[i] = limited(s);
                }
                // How many pieces of work the Pi gets done in 20 ms: a slow one, one like the 3 A+, a quick one, and one that is always ready
                // before the pause is over
                static const int paces[] = { 4, 12, 40, 400 };
                const bool open = listen(x, all, paces[(k + j) % 4]);
                int pieces = 0, others = 0, differ = 0, missing = 0;
                int64_t first = 0, last = 0, told = 0, seen = 0;
                *cut = 0;
                for (int i = 1; i <= phrases; i++) {
                    write_down(calm, said[i].sound, said[i].samples, text);
                    if (!said[i].lost && strcmp(text, said[i].early))
                        differ++, fprintf(stderr, "%s: early \"%s\", else \"%s\"\n", names[k], said[i].early, text);
                    if (said[i].first >= end || said[i].first + said[i].samples <= begin) { others++; continue; }
                    if (!pieces++) first = said[i].first;
                    last = said[i].first + said[i].samples, told = said[i].told;
                    if (*cut) strcat(cut, " ");
                    strcat(cut, text);
                }
                for (int i = 1; i <= phrases; seen = said[i].first + said[i].samples, i++)
                    for (; seen < said[i].first; seen++) missing += wanted[seen];
                for (; seen < all; seen++) missing += wanted[seen];
                // The same without the cutter, or with a perfect one: half a second before the sentence, and 0.3 s behind it
                write_down(calm, x + BEFORE - RATE / 2, length + RATE / 2 + RATE * 3 / 10, whole);
                bool gone[2], cut_gone[2];
                const int wrong = compare(&clean, whole, gone), cut_wrong = compare(&clean, cut, cut_gone);
                printf("%s\t%g\t%s\t%g\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
                    names[k], l, room_name[r], away, usual,
                    pieces, others, open, pieces ? (int)((begin - first) * 1000 / RATE) : 0, pieces ? (int)((last - end) * 1000 / RATE) : 0,
                    missing / (RATE / 1000), pieces ? (int)((told - end) * 1000 / RATE) : 0, differ, dropped, guesses, vain,
                    clean.n, wrong, cut_wrong, gone[0], gone[1], cut_gone[0], cut_gone[1]);
                for (int c = 0; words && c < 2; c++)
                    printf("# %s\t%g %s %g\t%s\t%s\n", names[k], l, room_name[r], away, c ? "cut" : "whole", c ? cut : whole);
                fflush(stdout);
            }
        }
        free(voice);
    }
    return 0;
}
