// From the microphone's sound to phrases: the filter, a voice among other sounds, and everything that has to hold whatever the sound is.
// The voice is a real one, voice.h. "room" is always exactly as large as phrase.c was told, so that the sanitizer sees one sample too
// far.
#include "../src/core/phrase.h"
#include "voice.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.283185307179586
enum { RATE = PHRASE_RATE, SECOND = RATE, MOST = 60 * SECOND };

static int failed;

static void check(bool right, const char *what)
{
    printf("%s %s\n", right ? "ok" : "FAILED", what);
    failed |= !right;
}

static uint32_t random_state = 1;
static double noise(void)                                      // -1..1, the same on every computer
{
    random_state = random_state * 1664525 + 1013904223;
    return (double)(int32_t)random_state / 2147483648.0;
}
static double hiss(double loud) { return loud * (noise() + noise() + noise()) ; }     // rms = loud

static int16_t limited(double v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v)); }

static void unpack(int16_t to[VOICE])                          // IMA ADPCM
{
    static const int size[] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
        107, 118, 130, 143, 157, 173, 190, 209, 230, 253,
        279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499,
            2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
        6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
    int at = 0, i = 0, bits[2];
    for (int n = 0; n < VOICE; n++) {
        for (int k = 0; k < 2; k++) bits[k] = voice[n / 3 * 2 + k],
            bits[k] = bits[k] == '~' ? '\\' - '0' : bits[k] == '}' ? '?' - '0' : bits[k] - '0';
        int c = (bits[0] << 6 | bits[1]) >> (8 - n % 3 * 4) & 15, s = size[i],
            d = (s >> 3) + (c & 4 ? s : 0) + (c & 2 ? s >> 1 : 0) + (c & 1 ? s >> 2 : 0);
        at = c & 8 ? at - d : at + d;
        at = at > 32767 ? 32767 : at < -32768 ? -32768 : at;
        i += c & 4 ? (c & 3) * 2 + 2 : -1;
        i = i < 0 ? 0 : i > 88 ? 88 : i;
        to[n] = (int16_t)at;
    }
}

// ---- a recording, and what comes out of it

static double x[MOST];                                         // 16000 Hz
static int length;

static void quiet(double seconds, double loud) { for (int n = (int)(seconds * RATE); n--;) x[length++] = hiss(loud); }
static void says(double loud)                                  // the sentence. 1: about -25 dBFS
{
    static int16_t v[VOICE];
    if (!v[1000]) unpack(v);
    for (int i = 0; i < VOICE; i++) x[length++] = v[i] * loud + hiss(2);
}

struct found { int n, early, guesses; struct { enum phrase_event is; int64_t at, told; int samples; uint64_t sum; } e[200]; bool bad; };

static uint64_t sum_of(const int16_t *room, int n)
{
    uint64_t sum = 0;
    for (int i = 0; i < n; i++) sum = sum * 31 + (uint16_t)room[i];
    return sum;
}

static void note(struct found *f, const struct phrase *p, enum phrase_event is, const int16_t *room, int64_t at)
{
    if (is != PHRASE_BEGINS && is != PHRASE_READY) return;
    if (f->n == 200) { f->bad = true; return; }
    f->e[f->n].is = is;
    f->e[f->n].at = is == PHRASE_READY ? (int64_t)p->first : at;
    f->e[f->n].told = at;                                      // when it said so, in frames of the microphone
    f->e[f->n].samples = is == PHRASE_READY ? p->samples : 0;
    f->e[f->n++].sum = is == PHRASE_READY ? sum_of(room, p->samples) : 0;
}

// rate: of the microphone, which takes x as it is, so that anything but 16000 plays it faster. pieces: frames at a time, 0: random. all:
// gets every sample of every phrase
static struct found hear(unsigned rate, int seconds_of_room_x100, int pieces, int pause, double stop_at, int16_t (*frames)[2], int n,
    int16_t *all)
{
    struct found f = { .n = 0 };
    struct phrase *p = malloc(sizeof *p);
    const int samples = RATE / 100 * seconds_of_room_x100;
    int16_t *room = malloc((size_t)samples * sizeof *room);
    memset(p, 0xa5, sizeof *p);
    phrase_start(p, rate, room, samples);
    if (pause) p->pause = pause;
    bool open = false;
    int early = 0;
    uint64_t sum = 0;
    for (int at = 0, used; at < n; at += used) {
        int k = pieces ? pieces : 1 + rand() % 3000;
        if (k > n - at) k = n - at;
        int16_t (*piece)[2] = malloc((size_t)k * sizeof *piece);
        memcpy(piece, frames + at, (size_t)k * sizeof *piece);
        enum phrase_event is = phrase_hear(p, piece, k, &used);
        free(piece);
        f.bad |= used < 0 || used > k || (used < k && is != PHRASE_BEGINS && is != PHRASE_READY);
        f.bad |= is == PHRASE_BEGINS ? open : is == PHRASE_NOTHING ? open : !open;     // they come in the right order
        open = is == PHRASE_BEGINS || is == PHRASE_GROWS;
        if (is != PHRASE_NOTHING) f.bad |= p->samples <= 0 || p->samples > samples || p->samples > 20 * SECOND || p->silent < 0
            || (is == PHRASE_GROWS && p->silent >= p->pause + 300);
        // Somebody in a hurry: begins after a short silence, and anew when there are other samples
        if (is == PHRASE_GROWS && p->silent >= PHRASE_AFTER && p->samples != early) early = p->samples, sum = sum_of(room, early), f.guesses++;
        if (is == PHRASE_READY) {
            // As many samples as then: they are the same ones. After a whole pause it cannot be otherwise, if he looked often enough
            const bool same = p->samples == early;
            f.early += same;
            f.bad |= same ? sum != sum_of(room, early) : pieces <= 3000 && p->pause >= 600 && p->silent >= p->pause;
            early = 0;
            if (all) memcpy(all + p->first, room, (size_t)p->samples * sizeof *room);
        }
        note(&f, p, is, room, at);
        if (stop_at && at > stop_at * rate) break;
    }
    enum phrase_event last = phrase_end(p);
    f.bad |= (last == PHRASE_READY) != open || (last != PHRASE_READY && last != PHRASE_NOTHING);
    if (last == PHRASE_READY && all) memcpy(all + p->first, room, (size_t)p->samples * sizeof *room);
    note(&f, p, last, room, 0);
    f.bad |= phrase_end(p) != PHRASE_NOTHING;                  // once is enough
    free(room);
    free(p);
    return f;
}

static int16_t (*stereo(void))[2]                              // x as a microphone at 16000 Hz gives it
{
    static int16_t s[MOST][2];
    for (int i = 0; i < length; i++) s[i][0] = s[i][1] = limited(x[i]);
    return s;
}

static int phrases(const struct found *f)
{
    int n = 0;
    for (int i = 0; i < f->n; i++) n += f->e[i].is == PHRASE_READY;
    return n;
}

// ---- the filter

static double through(unsigned rate, double hz, double *worst_phase)   // how loud a tone is behind the filter, 1: as loud as before
{
    const int frames = (int)(rate + rate / 5);                 // 1.2 seconds of it, and what the filter makes of them
    int16_t (*in)[2] = malloc((size_t)frames * sizeof *in);
    for (int i = 0; i < frames; i++) in[i][0] = in[i][1] = limited(30000 * sin(TAU * hz * i / rate));
    struct phrase *p = malloc(sizeof *p);
    int16_t *room = malloc(4 * SECOND * sizeof *room);
    phrase_start(p, rate, room, 4 * SECOND);
    // whether it is a voice or not: everything stays in the room, but maybe the first steps
    p->pause = 60000;
    for (int at = 0, used; at < frames; at += used) phrase_hear(p, in + at, frames - at, &used);
    double same = 0, turned = 0, all = 0;
    const int begin = p->first > RATE / 10 ? (int)p->first : RATE / 10, end = RATE / 10 + RATE, n = end - begin;
    for (int i = begin; i < end; i++) {
        const double t = TAU * hz * i / RATE, v = room[i - (int)p->first];
        same += v * sin(t), turned += v * cos(t), all += v * v;
    }
    if (worst_phase) *worst_phase = fabs(atan2(turned, same));
    free(in), free(p), free(room);
    return sqrt(all / n) / (30000 / sqrt(2));
}

static void test_filter(void)
{
    static const unsigned rates[] = { 48000, 44100, 32000, 24000, 22050, 16000 };                      // all that src/pi/mic.cpp takes
    for (int r = 0; r < 6; r++) {
        const unsigned rate = rates[r];
        double worst = 0, late = 0, back = 0, phase;
        for (double hz = 100; hz <= 6700; hz += 330) {
            worst = fmax(worst, fabs(20 * log10(through(rate, hz, &phase) + 1e-9)));
            late = fmax(late, phase / TAU / hz * 1e6);
        }
        for (double hz = 9000; hz < rate / 2; hz += 431) back = fmax(back, through(rate, hz, NULL));
        char what[200];
        snprintf(what, sizeof what, "%u Hz: up to 6700 Hz off by %.2f dB, %.1f us late; from 9000 Hz on at most %.0f dB come back", rate,
            worst, late, 20 * log10(back + 1e-9));
        check(worst < 0.05 && late < 1 && back < 0.0004, what);
    }
    // the loudest there is. A sum that does not fit is found by the sanitizer; and the weights say that there can be none
    static int16_t in[96000][2], room[4 * SECOND];
    static struct phrase p;
    int used, bad = 0, most = 0;
    for (int r = 0; r < 6; r++) {
        for (int how = 0; how < 3; how++) {
            phrase_start(&p, rates[r], room, 4 * SECOND);
            for (int i = 0; i < 96000; i++) {
                bool up = how == 0 ? sin(TAU * 7900 * i / rates[r]) > 0 : how == 1 ? i / 100 % 2 : noise() > 0;
                in[i][0] = in[i][1] = up ? 32767 : -32768;
            }
            for (int at = 0; at < 96000; at += used) phrase_hear(&p, in + at, 96000 - at, &used);
        }
        for (int turn = 0; turn < p.up && rates[r] != RATE; turn++) {
            int sum = 0, size = 0;
            for (int k = 0; k < p.taps; k++) sum += p.weight[turn][k], size += abs(p.weight[turn][k]);
            bad += sum != 32768;
            if (size > most) most = size;
        }
    }
    char what[200];
    snprintf(what, sizeof what, "the loudest sound fits: the weights add up to %.3f, 2 is the limit", most / 32768.0);
    check(!bad && most < 65536, what);
    // Four times as loud is the same sound, cut off where it does not fit. Nothing turns around, not even one too far
    static int16_t soft[2 * SECOND];
    int off = 0;
    for (int r = 0; r < 9; r++)
        for (int loud = 1; loud <= 4; loud += 3) {
            const int n = (int)rates[r % 3] * 3 / 2, half = 31 + 5 * r;
            for (int i = 0; i < n; i++) in[i][0] = in[i][1] = (int16_t)((i / half % 2 ? loud : -loud) * (7300 + i / half * 13 % 890));
            phrase_start(&p, rates[r % 3], room, 4 * SECOND);
            p.pause = 60000;
            for (int at = 0; at < n; at += used) phrase_hear(&p, in + at, n - at, &used);
            for (int i = (int)p.first; i < p.steps * PHRASE_STEP; i++) {
                if (loud == 1) soft[i] = room[i - (int)p.first];
                else if (abs(limited(4 * soft[i]) - room[i - (int)p.first]) > 4) off++;
            }
        }
    check(!off, "too loud is cut off, and never turns around");
    // left and right are added
    for (int i = 0; i < 4800; i++) in[i][0] = 1000, in[i][1] = -300;
    phrase_start(&p, 48000, room, 4 * SECOND);
    phrase_hear(&p, in, 4800, &used);
    for (int i = 100; i < 1500; i++) bad += room[i] != 350;
    check(!bad, "both channels count the same, and a constant stays what it is");
}

// ---- voices and other sounds

static void test_voice(void)
{
    char what[200];
    static const double louds[] = { 1, 8, 0.1, 0.02 };
    for (int l = 0; l < 4; l++) {
        length = 0;
        quiet(2, 3), says(louds[l]), quiet(2, 3), says(louds[l]), quiet(0.1, 3), says(louds[l]), quiet(2, 3);
        struct found f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
        // where the voice is: 2 s, then the sentence, 2 s, then twice the sentence with 0.1 s and its own quiet ends between them
        const int one = 2 * SECOND + VOICE_BEGINS, two = 4 * SECOND + VOICE + VOICE_BEGINS, end_one = 2 * SECOND + VOICE_ENDS,
            end_two = (int)(4.1 * SECOND) + 2 * VOICE + VOICE_ENDS;
        bool right = !f.bad && phrases(&f) == 2 && f.n == 4;
        double before = 0, after = 0;
        if (right) {
            const double b1 = one - f.e[1].at, b2 = two - f.e[3].at, a1 = f.e[1].at + f.e[1].samples - end_one,
                a2 = f.e[3].at + f.e[3].samples - end_two;
            before = fmin(b1, b2) / RATE, after = fmin(a1, a2) / RATE;
            right = before > 0.3 && after > 0.1 && fmax(b1, b2) < 0.9 * RATE && fmax(a1, a2) < 0.6 * RATE;
        }
        snprintf(what, sizeof what, "a sentence, and two with a short pause, %.0f dB: %d phrases, %.2f s before the voice and %.2f s after"
            " it at least", 20 * log10(louds[l]) - 25, phrases(&f), before, after);
        check(right, what);
    }
    length = 0;
    quiet(1, 0.5), says(0.002), quiet(1, 0.5);
    struct found faint = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
    check(!faint.n && !faint.bad, "a sentence at -79 dB: nobody could write that down, so it is none");
    length = 0;
    quiet(1, 3), says(1), quiet(0.5, 3), says(1), quiet(1.5, 3);
    struct found shorter = hear(16000, 2000, 480, 200, 0, stereo(), length, NULL),
        longer = hear(16000, 2000, 480, 1200, 0, stereo(), length, NULL);
    check(phrases(&shorter) >= 2 && phrases(&longer) == 1, "the pause that ends a phrase can be set");
    // After a pause of seconds more steps are left than are kept while nobody speaks. They have to go, or the next silence fills the room
    bool fits = true;
    for (int seconds = 1; seconds < 20; seconds += 3) {
        length = 0;
        quiet(1, 3), says(1), quiet(seconds + 25, 3), says(1), quiet(1, 3);
        struct found f = hear(16000, 2000, 480, 1000 * seconds, 0, stereo(), length, NULL);
        fits &= !f.bad && phrases(&f) == 2 && f.e[3].at > (1 + seconds + 20) * SECOND;
    }
    check(fits, "a pause of 1 to 19 seconds: two phrases, however long nobody speaks between them");
    static struct phrase p;
    static int16_t room[8 * SECOND];
    int late[2], ended[2];
    for (int k = 0; k < 2; k++) {
        const int pause = k ? 1000 : 600;
        phrase_start(&p, 16000, room, 8 * SECOND);
        p.pause = pause;
        int at = 0, used;
        for (enum phrase_event is = PHRASE_NOTHING; is != PHRASE_READY && at < length; at += used)
            is = phrase_hear(&p, stereo() + at, length - at, &used);
        // behind the last voice are PHRASE_AFTER ms, then nothing may be missing of the pause
        late[k] = (int)((at - (int64_t)p.first - p.samples) * 1000 / RATE) + PHRASE_AFTER - pause;
        ended[k] = p.ended - pause;
    }
    check(late[0] >= 0 && late[0] <= 20 && late[1] >= 0 && late[1] <= 20, "a pause of 600 or of 1000 ms is as long as it should be");
    check(ended[0] >= 0 && ended[0] <= 20 && ended[1] >= 0 && ended[1] <= 20, "and it says how long ago the last word was over");
    // Somebody goes on just before the pause is over. The net knows that 160 ms later; until then the loudness has to be enough
    length = 0;
    quiet(1, 3), says(1), quiet(1.5, 3);
    struct found f = hear(16000, 2000, 480, 600, 0, stereo(), length, NULL);
    const double last = (double)(f.e[1].at + f.e[1].samples) / RATE - PHRASE_AFTER / 1000.0;
    int then[2];
    for (int k = 0; k < 2; k++) {
        length = 0;
        quiet(1, 3), says(1);
        quiet(last + (k ? 0.7 : 0.54) - (double)(length + VOICE_BEGINS) / RATE, 3), says(1), quiet(1.5, 3);
        f = hear(16000, 2000, 480, 600, 0, stereo(), length, NULL);
        then[k] = phrases(&f);
    }
    check(then[0] == 1 && then[1] == 2, "the pause is 600 ms: who goes on after 540 is still in the same phrase, after 700 in the next");
    check(!longer.bad && longer.early, "after a short silence the phrase is known, long before it is READY");
    f = hear(16000, 2000, 480, 0, 2, stereo(), length, NULL);
    check(phrases(&f) == 1 && f.e[0].is == PHRASE_BEGINS && !f.bad, "when the sound stops in the middle, there is a phrase up to there");
    length = 0;
    says(1), quiet(2, 3);
    f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
    check(phrases(&f) == 1 && f.e[1].at == 0 && !f.bad, "somebody speaks already when it starts");
}

// The answers of the net to one sentence in noise that nearly hides it: a wrong number anywhere before them, and they are others. After
// a new phrase-net.h: ANSWERS=1 shows them; look whether they make sense, and put them here
static void test_answers(void)
{
    static const unsigned char right[] = {
        0, 1, 3, 4, 2, 3, 1, 3, 4, 17, 107, 107, 181, 236, 205, 229, 237, 226, 238, 231, 235, 217, 243, 227,
        242, 249, 240, 250, 244, 232, 238, 242, 244, 216, 220, 153, 223, 250, 239, 238, 229, 223, 212, 226, 190, 173, 184, 142,
        147, 99, 57, 200, 236, 239, 207, 215, 223, 179, 146, 86, 18, 15, 6, 2, 6, 1, 0, 2, 0, 1, 1, 2,
    };
    const bool show = getenv("ANSWERS");
    static struct phrase p;
    static int16_t room[4 * SECOND];
    length = 0;
    random_state = 1;
    quiet(0.5, 300), says(0.12), quiet(0.6, 300);
    const int begin = SECOND / 2, end = begin + VOICE;
    for (int i = begin; i < end; i++) x[i] += hiss(300);
    int16_t (*in)[2] = stereo();
    phrase_start(&p, 16000, room, 4 * SECOND);
    p.pause = 60000;
    for (int at = 0, used; at < length; at += used) phrase_hear(&p, in + at, length - at, &used);
    int off = 0, n = 0, steps = (int)(length / PHRASE_STEP) - 16;
    for (int i = (int)(p.first / PHRASE_STEP); i < steps; i += 5, n++) {
        const int is = p.voice[i - (int)(p.first / PHRASE_STEP)];
        if (show) printf("%d,%s", is, n % 24 == 23 ? "\n" : " ");
        const int wrong = n < (int)sizeof right ? abs(is - right[n]) : 256;
        if (wrong > off) off = wrong;
    }
    char what[200];
    snprintf(what, sizeof what, "%d answers of the net to a sentence in noise are off by %d of 256 at most", n, off);
    check(n == (int)sizeof right && off <= 3, what);
}

static bool moon(void)                                         // moon.wav, a sentence of FLEURS, beside this file -> x
{
    char name[] = __FILE__ "      ", *end = strrchr(name, '/');
    strcpy(end ? end + 1 : name, "moon.wav");
    static int16_t v[20 * SECOND];
    FILE *f = fopen(name, "rb");
    if (!f) return false;
    const bool good = !fseek(f, 44, SEEK_SET);
    const int n = (int)fread(v, sizeof *v, sizeof v / sizeof *v, f);
    fclose(f);
    for (int i = 0; i < n; i++) x[length++] = v[i];
    return good && n > 5 * SECOND;
}

// its first half second is no silence: 60 to 70 dB below the loudest there is, something like a voice can be heard
static void test_moon(void)
{
    length = 0;
    bool there = moon();
    struct found f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
    check(there && !f.bad && phrases(&f) == 1 && f.e[1].samples > 6 * SECOND, "moon.wav as a file, from its first sample: one phrase");
    // From the other end of the room: its loudest sample is 108 of 32768 now, and m5's engine still writes every word of it
    for (int i = 0; i < length; i++) x[i] = nearbyint(x[i] * 0.1);
    f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
    check(there && !f.bad && phrases(&f) == 1 && f.e[1].samples > 6 * SECOND, "moon.wav 20 dB quieter: still one phrase, not in pieces");
    length = 0;
    quiet(1, 0), there = moon(), quiet(4, 0);
    static int16_t in[3 * MOST][2];
    for (int i = 0; i < 3 * (length - 1); i++) in[i][0] = in[i][1] = limited(x[i / 3] + (x[i / 3 + 1] - x[i / 3]) * (i % 3) / 3);
    f = hear(48000, 2000, 480, 0, 0, in, 3 * (length - 1), NULL);
    check(there && !f.bad && phrases(&f) == 1 && f.e[1].samples > 6 * SECOND,
        "moon.wav as a microphone at 48000 Hz gives it: one phrase, and none behind it");
}

// Somebody says one short word in a quiet room. For that, pieces of 0.15 s are taken out of two sentences: each is about one syllable
static void test_words(void)
{
    enum { PIECE = SECOND * 15 / 100 };
    static double all[2][20 * SECOND];
    int n[2], pieces = 0, heard = 0;
    bool bad = false;
    for (int k = 0; k < 2; k++) {                              // both as loud as somebody who sits at the table: -30 dBFS
        length = 0;
        if (k) says(1);
        else bad |= !moon();
        double sum = 0;
        for (int i = 0; i < length; i++) sum += x[i] * x[i];
        for (int i = 0; i < length; i++) all[k][i] = x[i] * 1036 / sqrt(sum / length);
        n[k] = length;
    }
    for (int k = 0; k < 2; k++)
        for (int from = 0; from + PIECE <= n[k]; from += PIECE / 2) {
            length = 0;
            quiet(2, 3);
            double sum = 0;
            for (int i = 0; i < PIECE; i++) {                  // soft at both ends, so that they are no clicks
                sum += all[k][from + i] * all[k][from + i];
                x[length++] = all[k][from + i] * fmin(1, fmin(i, PIECE - 1 - i) / (0.02 * RATE)) + hiss(3);
            }
            quiet(1.5, 3);
            if (sum < 500. * 500 * PIECE) continue;            // a pause, or only the end of a word
            const struct found f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
            pieces++, heard += phrases(&f) == 1;
            bad |= f.bad || phrases(&f) > 1;
        }
    char what[200];
    snprintf(what, sizeof what, "one short word in a quiet room: %d of %d pieces of 0.15 s begin a phrase", heard, pieces);
    check(!bad && pieces >= 80 && heard * 4 >= pieces * 3, what);
}

// Eight people further away, 11 dB quieter together, who go on when the one who speaks to us has ended: two sentences at eight speeds
static void test_crowd(void)
{
    static double others[14 * SECOND];
    bool there = true;
    memset(others, 0, sizeof others);
    for (int k = 0; k < 8; k++) {
        const double speed = 0.8 + 0.06 * k;
        length = 0;
        quiet(0.37 * k, 0);
        while (there && length < 19 * SECOND) k % 2 ? says(1) : (void)(there = moon());
        double sum = 0;
        for (int i = 0; i < length; i++) sum += x[i] * x[i];
        for (int i = 0; i < 14 * SECOND; i++) others[i] += x[(int)(i * speed)] / sqrt(sum / length * 8);
    }
    length = 0;
    quiet(1, 3), says(1), says(1);
    double sum = 0;
    for (int i = SECOND; i < length; i++) sum += x[i] * x[i];
    const double loud = sqrt(sum / (2 * VOICE)) * pow(10, -11 / 20.0);
    quiet(14 - length / (double)RATE, 3);
    for (int i = 0; i < length; i++) x[i] += others[i] * loud;
    struct found f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
    const int over = SECOND + VOICE + VOICE_ENDS;
    const double end = f.n > 1 ? (double)(f.e[1].at + f.e[1].samples - over) / RATE : 99;
    const double told = f.n > 1 ? (double)(f.e[1].told - over) / RATE : 0;
    char what[200];
    snprintf(what, sizeof what, "others talk on, 11 dB quieter: the phrase ends %.2f s after the one who spoke to us, READY after %.2f s",
        end, told);
    // it waits longer than for a pause between two sentences of the same person, but not for the others
    check(there && !f.bad && end > 0 && end < 1 && told > 0.9 && told < 2, what);
}

// What lies under x: silence, air, a fan or a hum, so many dB below a sentence that is as loud as "voice" says
static const char *const room_names[] = { "digital silence", "air", "a fan", "a hum" };
static void add_room(int which, double voice, double below)
{
    const double loud = 1843 * voice * pow(10, -below / 20);   // of says(1): -25 dBFS
    double a = 0, b = 0;
    for (int i = 0; i < length; i++) {
        a += 0.27 * (hiss(1) - a), b += 0.27 * (a - b);        // below 800 Hz
        const double turn = TAU * 50 * i / RATE;
        x[i] += which == 1 ? loud * hiss(1) : which == 2 ? loud * 3.6 * b
            : which == 3 ? loud * 1.25 * (sin(turn) + 0.4 * sin(3 * turn) + 0.3 * sin(5 * turn) + 0.1 * sin(12 * turn)) : 0;
    }
}

// The Pi begins to write 0.3 s after the last word. That may never cost a word, and least of all where it is easy to lose one: in a voice
// that fades at its end, in a room that is not silent. After it comes no digital silence, but the room
static void test_soft(void)
{
    enum { FADES = VOICE_ENDS - RATE * 6 / 10, WORD = VOICE_BEGINS + RATE * 35 / 100 };       // the first word ends at WORD
    static const double louds[] = { 0.3, 0.05, 0.02 };
    static int16_t all[MOST];
    char what[200];
    for (int r = 0; r < 4; r++) {
        bool whole = true, same = true, goes_on = true;
        for (int l = 0; l < 3; l++) {
            const double loud = louds[l];
            for (int more = 0; more < 2; more++) {
                // a sentence that gets 14 dB quieter in its last 0.6 s; and once more with the first word again behind it, 10 dB
                // quieter than before, after a pause of 0.45 s
                random_state = 1, length = 0;
                quiet(2, 0);
                const int begin = length;
                says(loud);
                for (int i = FADES; i < VOICE; i++) x[begin + i] *= pow(10, -14 / 20. * fmin(1, (i - FADES) / (0.3 * RATE)));
                int end = begin + VOICE_ENDS;
                if (more) {
                    length = end;
                    quiet(0.45, 0);
                    for (int i = VOICE_BEGINS; i < WORD; i++) x[length++] = x[begin + i] * 0.32;
                    end = length;
                }
                quiet(2, 0);
                add_room(r, loud, 20);
                const struct found f = hear(16000, 2000, 320, 0, 0, stereo(), length, all);
                const bool one = !f.bad && phrases(&f) == 1 && f.n == 2 && f.e[1].at < begin + VOICE_BEGINS && f.e[1].at + f.e[1].samples >= end;
                if (more) goes_on &= one && f.guesses >= 2;
                else whole &= one;
                same &= f.early == phrases(&f);                // what was begun in the last pause was all of the phrase
            }
        }
        snprintf(what, sizeof what, "a sentence that ends softly, 20 dB above %s, at -35 to -59 dB: all of it is in the phrase", room_names[r]);
        check(whole, what);
        snprintf(what, sizeof what, "  with %s: one more word, softly, after 0.45 s is in it, and what was begun in the pause is thrown away",
            room_names[r]);
        check(goes_on, what);
        snprintf(what, sizeof what, "  with %s: what was begun in the last pause has the same samples as the phrase", room_names[r]);
        check(same, what);
    }
}

static void test_pieces(void)
{
    static int16_t all[MOST], again[MOST];
    static const unsigned rates[] = { 16000, 48000, 44100, 24000, 22050 };
    bool same = true, right = true;
    length = 0;
    quiet(1, 30), says(1), quiet(1.2, 30), says(0.5), says(2), quiet(1, 30), says(1), quiet(0.1, 30), says(0.7);
    // the same sound at the rate of the microphone, by straight lines: good enough here
    for (int r = 0; r < 5; r++) {
        int n = (int)((int64_t)(length - 1) * rates[r] / RATE);
        int16_t (*in)[2] = malloc((size_t)n * sizeof *in);
        for (int i = 0; i < n; i++) {
            double t = (double)i * RATE / rates[r];
            int k = (int)t;
            in[i][0] = in[i][1] = limited(x[k] + (t - k) * (x[k + 1] - x[k]));
        }
        memset(all, 0, sizeof all);
        struct found first = hear(rates[r], 2000, 480, 0, 0, in, n, all);
        right &= !first.bad && phrases(&first) >= 2;
        for (int pieces = 0; pieces < 4; pieces++) {
            static const int sizes[] = { 0, 1, 7001, 1 << 30 };
            memset(again, 0, sizeof again);
            struct found f = hear(rates[r], 2000, sizes[pieces], 0, 0, in, n, again);
            same &= !f.bad && f.n == first.n && !memcmp(all, again, sizeof all);
            for (int i = 0; i < f.n && i < first.n; i++)
                same &= f.e[i].is == first.e[i].is && f.e[i].samples == first.e[i].samples && f.e[i].sum == first.e[i].sum
                    && (f.e[i].is == PHRASE_BEGINS || f.e[i].at == first.e[i].at);
        }
        free(in);
    }
    check(right, "sentences at 16000, 48000, 44100, 24000 and 22050 Hz");
    check(same, "in whatever pieces the sound comes, the phrases are the same, sample for sample");
}

// The oldest steps are forgotten again and again. What is known of the others has to stay beside them
static void test_memory(void)
{
    static struct phrase p;
    static int16_t room[5 * SECOND];
    static unsigned char loud[MOST / PHRASE_STEP], voice[MOST / PHRASE_STEP];
    int off = 0, forgot = 0, newest = -1;
    length = 0;
    quiet(4, 30), says(1), quiet(0.1, 30), says(0.3), quiet(1.2, 30), says(1), says(0.5), says(1), quiet(1, 30);
    int16_t (*in)[2] = stereo();
    phrase_start(&p, RATE, room, 5 * SECOND);
    for (int at = 0, used; at + PHRASE_STEP <= length; at += used) {
        const uint64_t was = p.first;
        phrase_hear(&p, in + at, PHRASE_STEP, &used);
        forgot += p.first != was;
        const int first = (int)(p.first / PHRASE_STEP), last = p.steps - 1;
        if (first + last > newest) {
            newest = first + last;
            loud[newest] = p.loud[last];
            if (last >= 16) voice[newest - 16] = p.voice[last - 16];       // the net knows it 16 steps later
        }
        for (int i = 0; i <= last; i++) off += p.loud[i] != loud[first + i] || (i <= last - 16 && p.voice[i] != voice[first + i]);
    }
    check(!off && forgot >= 6, "what is forgotten takes nothing else with it");
}

static void test_long(void)                                    // somebody who never stops: nothing of it may get lost, or come twice
{
    static int16_t all[MOST], v[VOICE];
    char what[200];
    unpack(v);
    static const int rooms[] = { 2000, 1200, 600, 400 };
    for (int r = 0; r < 4; r++) {
        length = 0;
        quiet(1, 3);
        while (length < 55 * SECOND) {
            for (int i = VOICE_BEGINS; i < VOICE_ENDS; i++) x[length++] = v[i];
            quiet(0.12, 3);
        }
        quiet(2, 3);
        memset(all, 0, sizeof all);
        int16_t (*in)[2] = stereo();
        struct found f = hear(16000, rooms[r], 480, 0, 0, in, length, all);
        int shortest = MOST, longest = 0, holes = 0, loud = 0;
        int64_t end = -1;
        for (int i = 0; i < f.n; i++) {
            if (f.e[i].is != PHRASE_READY) continue;
            holes += end >= 0 && f.e[i].at != end;
            end = f.e[i].at + f.e[i].samples;
            if (i < f.n - 1 && f.e[i].samples < shortest) shortest = f.e[i].samples;
            double sum = 0;
            for (int k = (int)end - RATE / 25; k < end + RATE / 25; k++) sum += k < length ? x[k] * x[k] : 0;
            loud += sqrt(sum / (RATE / 12.5)) > 20;            // it must cut between two sentences, not in a word
            if (f.e[i].samples > longest) longest = f.e[i].samples;
        }
        int wrong = 0;
        for (int i = SECOND; i < length - 2.3 * SECOND; i++) wrong += all[i] != in[i][0];
        snprintf(what, sizeof what, "55 s without a pause, room for %.1f s: %d phrases of %.1f to %.1f s", rooms[r] / 100.0, phrases(&f),
            (double)shortest / RATE, (double)longest / RATE);
        check(!f.bad && !holes && !wrong && !loud && longest <= rooms[r] * RATE / 100 && phrases(&f) >= 3, what);
        if (holes || wrong || loud) printf("  %d holes, %d samples wrong, %d cuts in a word\n", holes, wrong, loud);
    }
}

static void test_no_voice(void)
{
    static const struct { const char *what; double loud; } sounds[] = {
        { "nothing at all", 0 }, { "a quiet room", 3 }, { "a loud fan", 1000 }, { "a very loud fan", 8000 }, { "a deep rumble", 3000 },
            { "the hum of the mains", 3000 }, { "a clock", 20000 },
        { "somebody types", 3000 }, { "a tone", 5000 }, { "a room that gets louder and quieter", 2000 },
            { "a fan that is switched on", 2000 }, { "one loud bang", 30000 },
        { "a microphone that is not centred", 9000 }, { "the loudest noise there is", 60000 }, { "a melody", 5000 }, { "a siren", 5000 },
            { "an engine", 3000 }, { "a phone that rings", 6000 },
    };
    for (int s = 0; s < (int)(sizeof sounds / sizeof *sounds); s++) {
        double low = 0, phase = 0, key = 0;
        random_state = 1;
        length = 0;
        for (int i = 0; i < 24 * SECOND; i++) {
            const double t = (double)i / RATE, l = sounds[s].loud, n = hiss(1);
            double v = hiss(1);
            low += (n - low) * 0.02;
            switch (s) {
            case 0: v = 0; break;
            case 1: case 2: case 3: case 13: v = l * n; break;
            case 4: v = l * 8 * low; break;
            case 5: phase = TAU * 50 * t; v += l * (sin(phase) + 0.5 * sin(3 * phase) + 0.3 * sin(5 * phase)); break;
            case 6: v += i % (RATE / 2) < 40 ? l * noise() : 0; break;
            case 7: if (i % 1700 == 0) key = fabs(noise()); v += key * l * n * exp(-(i % 1700) / 90.0); break;
            case 8: v += l * sin(TAU * 440 * t); break;
            case 9: v = l * n * (1 + 0.9 * sin(TAU * t / 7)); break;
            case 10: v += t > 10 ? l * n : 0; break;
            case 11: v += i >= 12 * SECOND && i < 12 * SECOND + 3000 ? l * n * exp(-(i - 12 * SECOND) / 500.0) : 0; break;
            case 12: v += l; break;
            case 14: {                                         // notes of three strings, each one fades
                static const double notes[] = { 262, 330, 392, 523, 440, 349, 294, 247 };
                const int which = (int)(t / 0.4);
                const double hz = notes[which * 5 % 8], since = t - which * 0.4;
                for (int h = 1; h < 6; h++) v += l / h * exp(-4 * since * h) * (sin(TAU * hz * h * t) + 0.6 * sin(TAU * hz * 1.5 * h * t));
                break;
            }
            case 15: phase += TAU * (900 + 300 * sin(TAU * t / 3)) / RATE; v += l * (sin(phase) + 0.3 * sin(3 * phase)); break;
            case 16: phase = fmod(t * 38, 1); v += l * (exp(-phase * 12) * sin(TAU * phase * 6) + 0.2 * n); break;
            case 17: v += fmod(t, 3) < 1.2 && fmod(t, 0.08) < 0.04 ? l * (sin(TAU * 1100 * t) + 0.5 * sin(TAU * 2200 * t))
                : l * (fmod(t, 3) < 1.2) * sin(TAU * 1400 * t); break;
            }
            x[length++] = v;
        }
        struct found f = hear(16000, 2000, 480, 0, 0, stereo(), length, NULL);
        char what[200];
        snprintf(what, sizeof what, "no phrase: %s", sounds[s].what);
        check(!f.bad && !f.n, what);
    }
}

static void test_odd(void)
{
    static int16_t in[48000][2];
    static struct phrase p;
    int16_t room[1];                                           // it must not even look at it
    int used = -1;
    for (int i = 0; i < 48000; i++) in[i][0] = in[i][1] = limited(20000 * noise());
    static const struct { unsigned rate; int samples; } odd[] = {
        { 48000, 0 }, { 48000, 1 }, { 48000, -5 }, { 16000, 3 * SECOND }, { 0, 9 * SECOND }, { 8000, 9 * SECOND }, { 11025, 9 * SECOND },
        { 44101, 9 * SECOND }, { 96000, 9 * SECOND }, { 0xffffffff, 9 * SECOND } };
    bool right = true;
    for (size_t i = 0; i < sizeof odd / sizeof *odd; i++) {
        phrase_start(&p, odd[i].rate, room, odd[i].samples);
        right &= phrase_hear(&p, in, 48000, &used) == PHRASE_NOTHING && used == 48000 && phrase_end(&p) == PHRASE_NOTHING;
    }
    check(right, "no room, or a microphone that does not exist: no phrase, and nothing else happens");
    int16_t *enough = malloc(4 * SECOND * sizeof *enough);
    phrase_start(&p, 48000, enough, 4 * SECOND);
    check(phrase_hear(&p, in, 0, &used) == PHRASE_NOTHING && !used, "no sound: nothing happens");
    free(enough);
}

int main(int argc, char **argv)
{
    // For test/fuzz-phrase.c: a word and a silence, with room for 8 s and pauses of 0, 0.6, 4 and 14 s
    for (int i = 0; argc > 1 && i < 4; i++) {
        char name[1000];
        snprintf(name, sizeof name, "%s/phrase-%d", argv[1], i);
        FILE *f = fopen(name, "wb");
        if (!f) return perror(name), 1;
        fprintf(f, "%c%c%c", 1, 100, "\0\x64\xd4\xed"[i]);
        for (int k = 0; k < 4; k++) fprintf(f, "%c%c", k ? 0 : 255, k ? 63 : 0xca);
        fclose(f);
    }
    if (argc > 1) return 0;
    test_filter();
    test_no_voice();
    test_voice();
    test_answers();
    test_moon();
    test_words();
    test_crowd();
    test_soft();
    test_pieces();
    test_memory();
    test_long();
    test_odd();
    printf(failed ? "FAILED\n" : "all ok\n");
    return failed;
}
