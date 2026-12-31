// The speech engine: which step comes after which, and how each is cut into pieces.
//
// Almost all of the time goes into products of matrices. Those are cut by rows, so that each weight comes from the slow memory once for the
// whole phrase, and all other steps by frames (of 80 ms). In a step the pieces are about equal and never wait for each other.
#include "ears-in.h"
#include "ears-words.h"
#include <math.h>
#include <string.h>

enum { TOGETHER = 4 };                                         // frames that the transducer looks at in one step
enum { FOLLOWED = 32 };                                        // frames in which one core follows the words before it lets go
enum { LOOK = 16 };                                            // frames that look at all others in one unit of the attention
enum { ALONE = 16 };                                           // rows of a matrix in one unit: whole cache lines of the result
enum { MANY = (1 << 20) - 1 };                                 // more pieces than any step has
enum { LOT = 4, ROWS_OF_SOUND = 4 * LOT + 3 };                 // rows that the first convolutions make at once, and what they need for that
enum { SLICE = 32 };                                           // channels that their filters take at once

// ---- memory

static int halved(int n) { return (n + 1) / 2; }

struct sizes { size_t columns, results, room; int tens, quarters, frames, distances; };

static struct sizes sizes(const struct network *n, int samples)
{
    struct sizes s = { .tens = most(samples / n->hop, 8) };
    s.quarters = halved(halved(s.tens));
    s.frames = most(halved(s.quarters), 4 * TOGETHER);         // the transducer needs some, however short the phrase is
    s.distances = (int)up((size_t)s.frames, ALONE);
    const size_t c = (size_t)n->channels, d = (size_t)n->width, bands = (size_t)n->mels, long_ = (size_t)s.distances;
    size_t columns = bands / 8 * c, results = 3 * d;
    const size_t all[] = { d, (size_t)n->inner, (size_t)n->memory, (size_t)n->join };
    for (int i = 0; i < 4; i++) columns = columns > all[i] ? columns : all[i];
    const size_t rows[] = { (size_t)n->inner, 4 * (size_t)n->memory, (size_t)(n->tokens + 1 + n->steps) };
    for (int i = 0; i < 3; i++) results = results > rows[i] ? results : rows[i];
    s.columns = up(columns, LINE);
    s.results = up(results, LINE);
    // what one core needs in the first convolutions, and in the attention
    const size_t points = LOT * bands / 4, filters = 3 * (bands / 2 + 1) * SLICE + ROWS_OF_SOUND * (bands + 4);
    const size_t pictures = filters + (points + points / 2 + 1) * c + 3 * points;
    const size_t look = 2 * long_ * HEAD + 4 * long_ + 4 * (long_ + 2 * BAND) + 8 * HEAD;
    s.room = up(BAND * PART + (pictures > look ? pictures : look) + s.columns, LINE);
    return s;
}

// Lays everything out in "memory", or only counts the bytes if that is NULL
struct pile { char *memory; size_t used; };
static void *put(struct pile *p, size_t n, size_t each)
{
    void *at = p->memory ? p->memory + p->used : NULL;
    p->used += up(n * each, LINE);
    return at;
}

static size_t lay(struct ears *e, char *memory, const struct network *n, int samples, struct layer **layer, int32_t **sums)
{
    struct ears none;                                          // only to count
    struct pile p = { memory, up(sizeof *e, LINE) };
    const struct sizes s = sizes(n, samples);
    if (!e) e = &none;
    const size_t frames = (size_t)s.frames, d = (size_t)n->width, layers = (size_t)n->layers;
    *layer = put(&p, layers, sizeof **layer);
    e->mel = put(&p, 1, sizeof *e->mel);
    // two sums for each row of each matrix, whatever its format is
    const size_t rows = layers * 2 * ((size_t)n->inner + 5 * d) + BLOCKS * 3 * d + 2 * (size_t)n->channels + d + 2 * (size_t)n->join
                      + 8 * (size_t)n->memory + 2 * (size_t)(n->tokens + 1) + (size_t)n->steps;
    *sums = put(&p, rows + 4 * (layers * 11 + 20), 2 * sizeof **sums);
    e->tenth = put(&p, (size_t)s.tens * (size_t)n->mels, sizeof(float));
    e->quarter = put(&p, (size_t)s.quarters * (size_t)(n->mels / 4 * n->channels), sizeof(float));
    e->x = put(&p, frames * d, sizeof(float));
    e->y = put(&p, frames * s.results, sizeof(float));
    e->z = put(&p, frames * d, sizeof(float));
    e->in.step = s.columns;
    e->in.f = put(&p, frames * s.columns, sizeof(float));
    e->in.q = put(&p, frames * s.columns, 1);
    e->in.scale = put(&p, frames, sizeof(float));
    e->in.zero = put(&p, frames, sizeof(int32_t));
    e->in.sum = put(&p, frames, sizeof(int32_t));
    e->sines = put(&p, frames * d, sizeof(float));
    e->heard = put(&p, frames * (size_t)n->join, sizeof(float));
    e->state = put(&p, 2 * (size_t)n->memory, sizeof(float));
    e->next = put(&p, 2 * (size_t)n->memory + (size_t)n->join, sizeof(float));
    e->gates = put(&p, (size_t)most(8 * n->memory, n->join), sizeof(float));
    e->token = put(&p, frames * (size_t)most(n->most, 1), sizeof(uint32_t));
    for (int i = 0; i < EARS_HANDS; i++) e->hand[i].room = put(&p, s.room, sizeof(float));
    e->hand_room = s.room;
    e->y_step = s.results;
    e->middle = s.distances;
    for (size_t i = 0; i < layers; i++) {
        float *places = put(&p, 2 * (size_t)s.distances * d, sizeof(float));
        if (*layer) (*layer)[i].places = places;
    }
    return p.used;
}

enum { SHORTEST = 1600, LONGEST = 60 * EARS_RATE };            // samples. A minute of attention is more than a Pi likes, but it would work

size_t ears_size(const void *model, size_t n, int samples)
{
    struct network net;
    struct layer *layer;
    int32_t *sums;
    if (!model || !file_read(model, n, &net, NULL) || !file_whole(model, n)) return 0;
    return lay(NULL, NULL, &net, least(most(samples, SHORTEST), LONGEST), &layer, &sums);
}

static int32_t *look(struct matrix *m, int32_t *sums)
{
    if (!m->values) return sums;
    matrix_look(m, sums);
    return sums + matrix_sums(m) / sizeof *sums;
}

struct ears *ears_start(void *memory, const void *model, size_t n, int samples)
{
    struct ears *e = memory;
    struct network net;
    struct layer *layer;
    int32_t *sums;
    if (!memory || !model || !file_read(model, n, &net, NULL)) return NULL;
    samples = least(most(samples, SHORTEST), LONGEST);
    memset(e, 0, sizeof *e);
    lay(e, memory, &net, samples, &layer, &sums);
    if (!file_read(model, n, &e->net, layer)) return NULL;
    lay(e, memory, &net, samples, &layer, &sums);              // again: file_read has cleared "places"
    e->layer = layer;
    e->longest = samples;
    mel_start(e->mel, &e->net);
    struct network *w = &e->net;
    struct matrix *others[] = { &w->sub2, &w->sub4, &w->sub_out, &w->score, &w->pred_x, &w->pred_h, &w->join_enc, &w->join_pred,
                                &w->join_score };
    for (size_t i = 0; i < sizeof others / sizeof *others; i++) sums = look(others[i], sums);
    for (int i = 0; i < BLOCKS; i++) sums = look(&w->ctc[i].out, look(&w->ctc[i].in, sums));
    for (int i = 0; i < w->layers; i++) {
        struct layer *l = layer + i;
        struct matrix *own[] = { &l->ff1.in, &l->ff1.out, &l->att.q, &l->att.k, &l->att.v, &l->att.pos, &l->att.out, &l->conv.in,
                                 &l->conv.out, &l->ff2.in, &l->ff2.out };
        for (size_t k = 0; k < sizeof own / sizeof *own; k++) sums = look(own[k], sums);
        // these three get the same input: WHOLE can do what HALVES can, but not the other way round
        if (l->att.q.way == WHOLE || l->att.k.way == WHOLE || l->att.v.way == WHOLE)
            for (int k = 2; k < 5; k++)
                if (own[k]->way == HALVES) own[k]->way = WHOLE;
    }
    e->roughly = layer->ff1.out.way != FLOATS && layer->conv.out.way != FLOATS;
    e->step = READY;
    e->progress = 1;
    return e;
}

void ears_quick(struct ears *e, int on) { e->quick = on; }

size_t ears_words_size(const struct ears *e, const void *file, size_t n)
{
    return file ? words_size(file, n, sizes(&e->net, e->longest).frames, WORDS_WIDTH) : 0;
}

int ears_words(struct ears *e, void *memory, const void *file, size_t n)
{
    struct words *w = file ? words_start(memory, file, n, sizes(&e->net, e->longest).frames, WORDS_WIDTH) : NULL;
    if (file && (!w || !words_fit(w, e->net.tokens, e->net.words, e->net.letters))) return 0;
    e->words = w;
    return 1;
}

// ---- cutting

// All clocks here are those of a Cortex-A72. The Cortex-A53 of a Pi 3 does one instruction after the other and needs about three times as
// many (calculated, not measured), so its pieces have to be that much smaller to fit between two pictures
#if defined RASPPI && RASPPI < 4
enum { SLOWER = 3 };
#else
enum { SLOWER = 1 };
#endif

// How many clocks a step takes, about, decides into how many pieces it is cut. Two cores and three can share six pieces, twelve and so on
static int cut(struct ears *e, void (*work)(struct ears *, struct hand *, int, int), int count, int unit, double clocks)
{
    const int units = (count + unit - 1) / unit;
    const double good = 700e3;                                 // about 0.5 ms
    e->work = work;
    e->count = count;
    e->unit = unit;
    e->done += clocks;
    clocks *= SLOWER;
    const int six = 6 * (int)ceil(least((int)(clocks / good), 100000) / 6.0 + 0.01);
    e->pieces = most(1, least(units, clocks < 60e3 ? 1 : clocks < 200e3 ? 3 : six));
    return e->pieces;
}

static int cut_frames(struct ears *e, void (*work)(struct ears *, struct hand *, int, int), double clocks_each)
{
    return cut(e, work, e->frames, 1, clocks_each * e->frames);
}

static double clocks(const struct matrix *m, int frames)
{
    static const double each[] = { [FLOATS] = 0.28, [WHOLE] = 0.14, [HALVES] = 0.09 };
    return each[m->way] * m->rows * m->wide * frames;
}

static void work_rows(struct ears *e, struct hand *h, int from, int to)
{
    for (int i = 0, first = 0; i < e->tasks; first += (int)up((size_t)e->task[i++].m->rows, ALONE)) {
        const struct task *t = &e->task[i];
        const int a = most(from - first, 0), b = least(to - first, t->m->rows);
        if (a >= b) continue;
        multiply(t->m, &t->x, t->y, t->step, a, b, h->room);
        for (int k = 0; t->curve && k < t->x.frames; k++) {    // now, as long as the numbers are near
            float *y = t->y + (size_t)k * t->step + a;
            silu(y, y, b - a, e->roughly);
        }
    }
}

static void task(struct ears *e, const struct matrix *m, struct input x, float *y, size_t step)
{
    e->task[e->tasks++] = (struct task){ m, x, y, step, false };
}

static int cut_rows(struct ears *e)
{
    int rows = 0;
    double all = 0;
    for (int i = 0; i < e->tasks; i++) {
        rows += (int)up((size_t)e->task[i].m->rows, ALONE);
        all += clocks(e->task[i].m, e->task[i].x.frames);
    }
    return cut(e, work_rows, rows, ALONE, all);
}

static int cut_matrix(struct ears *e, const struct matrix *m, float *y, size_t step)       // the usual: the frames in e->in, times m
{
    e->in.frames = e->frames;
    e->tasks = 0;
    task(e, m, e->in, y, step);
    return cut_rows(e);
}

static int cut_curved(struct ears *e, const struct matrix *m)  // and then the curve, for all but the attention
{
    cut_matrix(e, m, e->y, e->y_step);
    e->task[0].curve = true;
    return e->pieces;
}

static struct input part_of(const struct input *x, int first, int frames)
{
    const size_t n = (size_t)first * x->step;
    return (struct input){ frames, x->step, x->f + n, x->q + n, x->scale + first, x->zero + first, x->sum + first };
}

TIGHT float *frame_x(struct ears *e, int t) { return e->x + (size_t)t * (size_t)e->net.width; }
TIGHT float *frame_y(struct ears *e, int t) { return e->y + (size_t)t * e->y_step; }

// ---- from sound to frames

static void work_mel(struct ears *e, struct hand *h, int from, int to)
{
    for (int t = from; t < to; t++) mel_frame(e->mel, &e->net, e->guard, e->sound, e->samples, t, e->tenth + t * e->net.mels, h->room);
}

static void work_level(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    mel_level(e->tenth, e->tens, e->net.mels, e->net.spread, from, to);
}

// Twice a filter that looks at 3 x 3 points and takes every second one, for each channel by itself; then a matrix mixes the channels.
// SLICE channels go through all rows at once: so what the filters need stays in the first cache. "split": the rows of the sound for the
// very first filter, which has one picture as its input; without it the rows come from e->quarter
static void halve(struct ears *e, struct hand *h, const float *taps, const struct matrix *point, int times, int bands, int from, int to,
                  const float *split, float *out)
{
    const int c = e->net.channels, small = bands / 2, points = (to - from) * small;
    float *rows = h->room + BAND * PART, *deep_ = rows + 3 * (bands + 1) * SLICE, *in = deep_ + points * c;
    for (int first = 0; first < c; first += SLICE) {
        const int n = least(SLICE, c - first);
        float *row[3] = { rows, rows + (bands + 1) * n, rows + 2 * (bands + 1) * n };              // with a band of zeros before the first
        for (int r = 0; r < 3; r++) memset(row[r], 0, (size_t)n * sizeof(float));
        for (int t = 2 * from - 1; t < 2 * to; t++) {
            float *next = row[0];
            row[0] = row[1], row[1] = row[2], row[2] = next;
            next += n;
            if (t < 0 || t >= times) memset(next, 0, (size_t)(bands * n) * sizeof *next);
            else if (split) {
                const int wide = 2 * bands + 4;
                const float *x = split + 2 * (t - 2 * from + 1) * wide;
                filter_one(next, e->net.sub0 + first, c, n, (const float *[]){ x, x + wide, x + 2 * wide }, bands);
            } else {
                const float *x = e->quarter + (size_t)t * (size_t)(bands * c) + first;
                for (int b = 0; b < bands; b++) memcpy(next + b * n, x + b * c, (size_t)n * sizeof *next);
            }
            if (t > 2 * from && t % 2)                         // the three rows for one row of the result
                filter_each(deep_ + (t / 2 - from) * small * c + first, (size_t)c, taps + first, c, n, (const float *const *)row, small);
        }
    }
    struct input x = { .frames = points, .step = (size_t)(point->way == FLOATS ? c : point->wide), .f = deep_, .q = (int8_t *)in };
    x.scale = in + points * c / 2;                             // 16 channels are 32 columns there
    x.zero = (int32_t *)(void *)(x.scale + points);
    x.sum = x.zero + points;
    if (point->way != FLOATS)
        for (int i = 0; i < points; i++) feed(point, &x, i, deep_ + i * c);
    multiply(point, &x, out, (size_t)c, 0, c, h->room);
    positive(out, points * c);
}

static void work_halve(struct ears *e, struct hand *h, int from, int to)
{
    const struct network *n = &e->net;
    const int half = n->mels / 2, wide = n->mels + 4;
    float *split = h->room + e->hand_room - e->in.step - (size_t)(ROWS_OF_SOUND * wide);
    for (int t = from; t < to; t += LOT) {
        const int end = least(t + LOT, to), first = 4 * t - 3;
        for (int i = first; i < 4 * end; i++) {                // the even bands, zeros, the odd bands
            float *row = split + (i - first) * wide;
            memset(row, 0, (size_t)wide * sizeof *row);
            for (int b = 0; i >= 0 && i < e->tens && b < half; b++) {
                row[b] = e->tenth[i * n->mels + 2 * b];
                row[half + 4 + b] = e->tenth[i * n->mels + 2 * b + 1];
            }
        }
        halve(e, h, n->sub1, &n->sub2, halved(e->tens), half, t, end, split, e->quarter + (size_t)t * (size_t)(half / 2 * n->channels));
    }
}

static void work_halve_again(struct ears *e, struct hand *h, int from, int to)
{
    const struct network *n = &e->net;
    float *row = h->room + e->hand_room - e->in.step;
    for (int t = from; t < to; t++) {
        halve(e, h, n->sub3, &n->sub4, halved(halved(e->tens)), n->mels / 4, t, t + 1, NULL, row);
        feed(&n->sub_out, &e->in, t, row);
    }
}

// ---- the distances between frames, as the attention sees them: they stay the same for all phrases

static void work_sines(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    const int d = e->net.width;
    for (int r = e->placed + from; r < e->placed + to; r++)
        for (int i = 0; i < d; i += 2) {
            const float a = (float)r * expf((float)i * (float)-(9.210340371976184 / d));               // ln(10000)
            e->sines[r * d + i] = sinf(a);
            e->sines[r * d + i + 1] = cosf(a);
        }
}

static void work_place(struct ears *e, struct hand *h, int from, int to)
{                                                              // first forward, then backward: only the sines change their sign
    const int d = e->net.width;
    for (int t = from; t < to; t++) {
        const float *s = e->sines + (e->placed + t) * d;
        for (int i = 0; i < d; i += 2) h->room[i] = e->back ? -s[i] : s[i], h->room[i + 1] = s[i + 1];
        feed(&e->layer[e->part].att.pos, &e->in, t, h->room);
    }
}

// Row n of the table belongs to the distance (looking frame - seen frame) of e->middle - n: so the rows go up with the seen frames
static void work_place_pack(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    const int d = e->net.width;
    float *places = e->layer[e->part].places;
    for (int t = from; t < to; t++) {
        const int n = e->back ? e->middle + e->placed + t : e->middle - e->placed - t;
        for (int i = 0; i < d; i++) places[(size_t)(n / BAND * BAND) * (size_t)d + (size_t)(i * BAND + n % BAND)] = frame_y(e, t)[i];
    }
}

// ---- a layer: each part gets the frames with its own norm and adds something to them

static void work_ff1(struct ears *e, struct hand *h, int from, int to)
{
    const struct layer *l = e->layer + e->part;
    for (int t = from; t < to; t++) {
        float *x = frame_x(e, t);
        if (e->part) {                                         // the end of the layer before
            add(x, frame_y(e, t), e->net.width);
            norm(x, x, l[-1].norm, e->net.width);
        }
        norm(h->room, x, l->ff1.norm, e->net.width);
        feed(&l->ff1.in, &e->in, t, h->room);
    }
}

static void begin(struct ears *e, struct hand *h, int from, int to, const float *gain, const struct matrix *m, int matrices)
{
    for (int t = from; t < to; t++) {
        float *x = frame_x(e, t);
        add(x, frame_y(e, t), e->net.width);
        norm(h->room, x, gain, e->net.width);
        for (int i = 0; i < matrices; i++)
            if (!i || m[i].way != m[i - 1].way) feed(m + i, &e->in, t, h->room);
    }
}

static void work_att(struct ears *e, struct hand *h, int from, int to)
{
    const struct layer *l = e->layer + e->part;
    begin(e, h, from, to, l->att.norm, &l->att.q, 3);
}

static void work_conv(struct ears *e, struct hand *h, int from, int to)
{
    const struct layer *l = e->layer + e->part;
    begin(e, h, from, to, l->conv.norm, &l->conv.in, 1);
}

static void work_ff2(struct ears *e, struct hand *h, int from, int to)
{
    const struct layer *l = e->layer + e->part;
    begin(e, h, from, to, l->ff2.norm, &l->ff2.in, 1);
}

static void bend(struct ears *e, struct hand *h, int from, int to, const struct matrix *m)
{
    (void)h;
    for (int t = from; t < to; t++) feed(m, &e->in, t, frame_y(e, t));
}

static void work_ff1_bend(struct ears *e, struct hand *h, int from, int to) { bend(e, h, from, to, &e->layer[e->part].ff1.out); }
static void work_ff2_bend(struct ears *e, struct hand *h, int from, int to) { bend(e, h, from, to, &e->layer[e->part].ff2.out); }

static void work_mix(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    for (int t = from; t < to; t++) feed(&e->layer[e->part].att.out, &e->in, t, e->z + (size_t)t * (size_t)e->net.width);
}

static void work_gate(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    for (int t = from; t < to; t++) gate(frame_y(e, t), frame_y(e, t), frame_y(e, t) + e->net.width, e->net.width, e->roughly);
}

static void work_deep(struct ears *e, struct hand *h, int from, int to)
{
    const struct conv *c = e->step == CTC_DEEP ? &e->net.ctc[e->part] : &e->layer[e->part].conv;
    for (int t = from; t < to; t++) {
        deep(h->room, c->deep, e->net.taps, e->y, e->y_step, t, e->frames, e->net.width);
        silu(h->room, h->room, e->net.width, e->roughly);
        feed(&c->out, &e->in, t, h->room);
    }
}

// The attention. Each unit has one head and LOOK frames, which look at all others: how well does what I ask for (q) go with what the other
// one has (k) and with how far away it is? That decides how much of its v comes over
static void work_look(struct ears *e, struct hand *h, int from, int to)
{
    const struct layer *l = e->layer + e->part;
    const int frames = e->frames, wide = (int)up((size_t)frames, ALONE), d = e->net.width, units = (frames + LOOK - 1) / LOOK;
    const int far_step = wide + 2 * BAND;
    float *k = h->room, *v = k + wide * HEAD, *near = v + wide * HEAD, *far = near + 4 * wide, *q = far + 4 * far_step;

    for (int unit = from, head = -1; unit < to; unit++) {
        if (unit / units != head) {                            // k and v of this head, in the order that band() likes
            head = unit / units;
            memset(k, 0, (size_t)(2 * wide * HEAD) * sizeof *k);
            for (int j = 0; j < frames; j++) {
                const float *from_k = frame_y(e, j) + d + head * HEAD, *from_v = from_k + d;
                for (int c = 0; c < HEAD; c++) {
                    k[j / BAND * BAND * HEAD + c * BAND + j % BAND] = from_k[c];
                    v[c / BAND * BAND * wide + j * BAND + c % BAND] = from_v[c];
                }
            }
        }
        const float *u = l->att.uv + head * HEAD;
        for (int i = unit % units * LOOK; i < least(unit % units * LOOK + LOOK, frames); i += 4) {
            const int n = least(4, frames - i);
            for (int a = 0; a < n; a++)
                for (int c = 0; c < HEAD; c++) {
                    const float x = frame_y(e, i + a)[head * HEAD + c];
                    q[a * HEAD + c] = x + u[c];
                    q[(a + 4) * HEAD + c] = x + u[d + c];
                }
            memset(near, 0, (size_t)(4 * wide + 4 * far_step) * sizeof *near);
            for (int j = 0; j < wide; j += BAND) band(k + j * HEAD, q, HEAD, HEAD, near + j, (size_t)wide, n);
            const int first = (e->middle - i - n + 1) / BAND * BAND, last = e->middle + frames - 1 - i;
            const float *places = l->places + (size_t)(head * HEAD * BAND);
            for (int j = first; j <= last; j += BAND)
                band(places + (size_t)j * (size_t)d, q + 4 * HEAD, HEAD, HEAD, far + (j - first), (size_t)far_step, n);
            for (int a = 0; a < n; a++) {
                float *score = near + a * wide;
                add(score, far + a * far_step + (e->middle - i - a - first), wide);
                for (int j = frames; j < wide; j++) score[j] = -1e30f;
                if (e->net.left >= 0)
                    for (int j = 0; j < least(i + a - e->net.left, frames); j++) score[j] = -1e30f;
                if (e->net.right >= 0)
                    for (int j = i + a + e->net.right + 1; j < frames; j++) score[j] = -1e30f;
                soften(score, wide);
            }
            float *z = e->z + (size_t)i * (size_t)d + head * HEAD;
            for (int a = 0; a < n; a++) memset(z + a * d, 0, HEAD * sizeof *z);
            for (int c = 0; c < HEAD; c += BAND) band(v + c * wide, near, (size_t)wide, wide, z + c, (size_t)d, n);
        }
    }
}

// ---- from frames to text

static void work_last(struct ears *e, struct hand *h, int from, int to)
{
    const struct network *n = &e->net;
    const struct matrix *m = !e->ctc ? &n->join_enc : n->blocks ? &n->ctc[0].in : &n->score;
    (void)h;
    for (int t = from; t < to; t++) {
        float *x = frame_x(e, t);
        add(x, frame_y(e, t), n->width);
        norm(x, x, e->layer[n->layers - 1].norm, n->width);
        feed(m, &e->in, t, x);
    }
}

static void work_next(struct ears *e, struct hand *h, int from, int to)
{
    const struct network *n = &e->net;
    (void)h;
    for (int t = from; t < to; t++) {
        add(frame_x(e, t), frame_y(e, t), n->width);
        feed(e->part + 1 < n->blocks ? &n->ctc[e->part + 1].in : &n->score, &e->in, t, frame_x(e, t));
    }
}

static void work_best(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    for (int t = from; t < to; t++) e->token[t] = (uint32_t)best(frame_y(e, t), e->net.tokens + 1);
}

// With a file of words: the few best tokens of each frame, written over its scores. Then one core follows several texts at the same time
struct guesses { struct guess best[WORDS_GUESSES]; int count; float nothing; };

static void see(struct ears *e, uint32_t token, float score)    // only one core at a time
{
    uint32_t bits;
    memcpy(&bits, &score, sizeof bits);
    e->seen = ((e->seen ^ token) * 16777619u ^ bits) * 16777619u;
}

uint32_t ears_seen(const struct ears *e) { return e->seen; }

static void work_guess(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    for (int t = from; t < to; t++) {
        struct guesses g = { .count = 0 };
        g.count = words_guess(frame_y(e, t), e->net.tokens, g.best, &g.nothing);
        memcpy(frame_y(e, t), &g, sizeof g);
    }
}

static void work_follow(struct ears *e, struct hand *h, int from, int to)
{
    (void)h;
    if (!e->at) words_hear(e->words);
    for (int t = from; t < to; t++) {
        struct guesses g;
        memcpy(&g, frame_y(e, e->at + t), sizeof g);
        for (int i = 0; i < g.count; i++) see(e, g.best[i].token, g.best[i].p);
        see(e, (uint32_t)e->net.tokens, g.nothing);
        words_frame(e->words, g.best, g.count, g.nothing);
    }
}

static void collapse(struct ears *e)                           // the same token in frames that follow each other counts once
{
    uint32_t before = (uint32_t)e->net.tokens;
    e->tokens = 0;
    for (int t = 0; t < e->frames; t++) {
        const uint32_t token = e->token[t];
        see(e, token, 0);                                      // others have written over its scores already
        if (token != before && token != (uint32_t)e->net.tokens) e->token[e->tokens++] = token;
        before = token;
    }
    __atomic_store_n(&e->known, e->tokens, __ATOMIC_RELEASE);
}

// The transducer remembers what it has written in an LSTM: "state" is what it was before the last token, "next" with it
static void work_cell(struct ears *e, struct hand *h, int from, int to)
{
    const struct network *n = &e->net;
    const int m = n->memory;
    float *in = e->gates, *forget = in + m, *new = forget + m, *out = new + m, *hidden = e->next, *cell = hidden + m;
    (void)from, (void)to;
    add(in, in + 4 * m, 4 * m);
    sigmoid(in, 2 * m);
    tangent(new, m);
    sigmoid(out, m);
    for (int i = 0; i < m; i++) hidden[i] = cell[i] = forget[i] * e->state[m + i] + in[i] * new[i];
    tangent(hidden, m);
    for (int i = 0; i < m; i++) hidden[i] *= out[i];
    struct input x = part_of(&e->in, 0, 1);
    feed(&n->join_pred, &x, 0, hidden);
    multiply(&n->join_pred, &x, cell + m, (size_t)n->join, 0, n->join, h->room);
}

static void remember(struct ears *e)                           // what the LSTM gets for the last token
{
    const struct network *n = &e->net;
    float *row = e->gates;
    struct input x = part_of(&e->in, 0, 2);
    matrix_row(&n->embed, e->last, row);
    feed(&n->pred_x, &x, 0, row);
    feed(&n->pred_h, &x, 1, e->state);
    e->tasks = 0;
    task(e, &n->pred_x, part_of(&e->in, 0, 1), e->gates, 0);
    task(e, &n->pred_h, part_of(&e->in, 1, 1), e->gates + 4 * n->memory, 0);
}

static void look_ahead(struct ears *e)                         // what the next frames and the text so far say together
{
    const struct network *n = &e->net;
    const float *ahead = e->next + 2 * n->memory;
    const int frames = least(TOGETHER, e->frames - e->at);
    float *sum = e->gates;
    struct input x = part_of(&e->in, 0, frames);
    for (int t = 0; t < frames; t++) {
        const float *heard = e->heard + (size_t)(e->at + t) * (size_t)n->join;
        memcpy(sum, heard, (size_t)n->join * sizeof *sum);
        add(sum, ahead, n->join);
        positive(sum, n->join);
        feed(&n->join_score, &x, t, sum);
    }
    e->tasks = 0;
    task(e, &n->join_score, x, e->y, e->y_step);
}

static bool decide(struct ears *e)                             // true: there is a new token, and with it everything looks different
{
    const struct network *n = &e->net;
    const int first = e->at, end = first + least(TOGETHER, e->frames - first);
    while (e->at < end) {
        const float *score = frame_y(e, e->at - first);
        const int token = best(score, n->tokens + 1);
        see(e, (uint32_t)token, score[token]);
        int step = n->steps ? best(score + n->tokens + 1, n->steps) : token == n->tokens;
        if (token == n->tokens) {                              // nothing (more) in this frame
            e->at += most(step, 1);
            e->here = 0;
            continue;
        }
        e->token[e->tokens++] = (uint32_t)token;
        __atomic_store_n(&e->known, e->tokens, __ATOMIC_RELEASE);                                      // others may read the text already
        e->last = token;
        memcpy(e->state, e->next, 2 * (size_t)n->memory * sizeof(float));
        if (++e->here >= n->most && !step) step = 1;           // never stay for ever
        if (step) e->at += step, e->here = 0;
        return true;
    }
    return false;
}

// ---- one step after the other

static void work_nothing(struct ears *e, struct hand *h, int from, int to) { (void)e, (void)h, (void)from, (void)to; }

// For ears_help. The ticket has three numbers: the step, how many pieces it has, and the next one that nobody has taken
static void offer(struct ears *e, uint64_t step, int pieces)
{
    __atomic_store_n(&e->left, pieces, __ATOMIC_RELAXED);
    __atomic_store_n(&e->ticket, step << 40 | (uint64_t)pieces << 20, __ATOMIC_RELEASE);
}

static void tell(struct ears *e, float progress) { __atomic_store(&e->progress, &progress, __ATOMIC_RELEASE); }

// A first step with nothing in it, after which somebody begins the real one. Not before now: other cores may be asking already
static void start(struct ears *e)
{
    __atomic_store_n(&e->stop, false, __ATOMIC_RELAXED);
    cut(e, work_nothing, 1, 1, 0);
    offer(e, 0, 1);
}

void ears_stop(struct ears *e) { __atomic_store_n(&e->stop, true, __ATOMIC_RELAXED); }

void ears_prepare(struct ears *e)
{
    tell(e, 0);
    __atomic_store_n(&e->known, 0, __ATOMIC_RELEASE);
    e->samples = e->tens = e->tokens = e->part = 0;
    e->frames = sizes(&e->net, e->longest).frames;
    e->step = e->placed < e->frames ? SUB : READY;             // the table comes after this one
    e->done = 0, e->all = 1;
    start(e);
}

void ears_hear(struct ears *e, const int16_t *sound, int samples)
{
    const struct network *n = &e->net;
    const struct layer *l = e->layer;
    tell(e, 0);
    __atomic_store_n(&e->known, 0, __ATOMIC_RELEASE);
    e->seen = 2166136261u;
    e->sound = sound;
    e->samples = least(samples, e->longest);
    e->tens = e->samples / n->hop;
    e->frames = halved(halved(halved(e->tens)));
    e->tokens = e->at = e->here = e->part = e->pieces = 0;
    e->last = n->tokens;
    memset(e->state, 0, 2 * (size_t)n->memory * sizeof *e->state);
    e->ctc = n->ways == CTC || (e->quick && n->ways & CTC);
    e->step = samples > 0 && e->tens >= 8 ? BEGIN : READY;     // less than 80 ms is no phrase
    if (e->step == BEGIN) e->guard = mel_guard(n, sound, e->samples);

    // everything that will come, for ears_done
    const int quarters = halved(halved(e->tens));
    const double front = 1.4 * clocks(&n->sub2, quarters * n->mels / 4) + 1.4 * clocks(&n->sub4, e->frames * n->mels / 8)
                       + clocks(&n->sub_out, e->frames);
    const double layer = 2 * clocks(&l->ff1.in, e->frames) + 2 * clocks(&l->ff1.out, e->frames) + 4 * clocks(&l->att.q, e->frames)
                       + 3 * clocks(&l->conv.out, e->frames) + (0.9 * e->frames + 100) * n->width * e->frames;
    e->done = 0;
    e->all = 15e3 * e->tens + front + n->layers * layer;
    if (e->ctc) e->all += clocks(&n->score, e->frames) + (n->blocks ? n->blocks * 3 * clocks(&n->ctc[0].out, e->frames) : 0);
    else e->all += clocks(&n->join_enc, e->frames) + e->frames * (clocks(&n->join_score, 2) + clocks(&n->pred_x, 1));
    start(e);
}

float ears_done(const struct ears *e)
{
    float x;
    __atomic_load(&e->progress, &x, __ATOMIC_ACQUIRE);
    return x;
}

int ears_text(const struct ears *e, char *to, size_t size)
{
    return file_text(&e->net, e->token, __atomic_load_n(&e->known, __ATOMIC_ACQUIRE), to, size);
}

static void advance(struct ears *e)                            // which step comes after the one that is done
{
    const struct network *n = &e->net;
    switch (e->step) {
    case SUB: e->step = e->placed < e->frames ? SINES : FF1; break;
    case PLACE_PACK:                                           // both directions for each layer
        e->back = !e->back;
        if (!e->back) e->part++;
        e->step = PLACE;
        if (e->part == n->layers) e->part = 0, e->placed = e->frames, e->step = e->samples ? FF1 : READY;
        break;
    case FF2_OUT:
        e->step = FF1;
        if (++e->part == n->layers) e->part = 0, e->step = LAST;
        break;
    case LAST: e->step = !e->ctc ? HEAR : n->blocks ? CTC_IN : SCORE; break;
    case CTC_NEXT: e->step = ++e->part < n->blocks ? CTC_IN : SCORE; break;
    case BEST:
        if (!e->words) collapse(e);
        e->step = e->words ? FOLLOW : READY;
        break;
    case FOLLOW:
        e->at += FOLLOWED;
        if (e->at < e->frames) break;
        e->tokens = words_tokens(e->words, e->token, e->frames);
        __atomic_store_n(&e->known, e->tokens, __ATOMIC_RELEASE);
        e->step = READY;
        break;
    case AHEAD: e->step = decide(e) ? GATES : AHEAD; __attribute__((fallthrough));
    case HEAR:
        if (e->step == HEAR) e->step = GATES;
        if (e->at >= e->frames) e->step = READY;
        break;
    case READY: break;
    default: e->step++;
    }
}

static int next_step(struct ears *e)                           // begins it; how many pieces does it have?
{
    advance(e);
    const struct network *n = &e->net;
    const struct layer *l = e->layer + e->part;
    const int d = n->width, new = e->frames - e->placed;
    float *y = e->y;
    const size_t step = e->y_step;
    // clocks for a frame: of a norm and the way into whole numbers; of a curve
    const double gentle = 6 * d, curve = 9 * n->inner;

    switch (e->step) {
    case MEL: return cut(e, work_mel, e->tens, 1, 15e3 * e->tens);
    case LEVEL: return cut(e, work_level, n->mels, ALONE, 8.0 * e->tens * n->mels);
    case HALVE: return cut(e, work_halve, halved(halved(e->tens)), LOT, 1.4 * clocks(&n->sub2, 1) * halved(halved(e->tens)) * n->mels / 4);
    case HALVE_AGAIN: return cut_frames(e, work_halve_again, 1.4 * clocks(&n->sub4, n->mels / 8));
    case SUB: return cut_matrix(e, &n->sub_out, e->x, (size_t)d);
    case SINES:
        e->back = false;
        return cut(e, work_sines, new, 1, 60.0 * d * new);
    case PLACE: return cut(e, work_place, new, 1, gentle * new);
    case PLACE_ROWS:
        e->tasks = 0;
        task(e, &l->att.pos, part_of(&e->in, 0, new), y, step);
        return cut_rows(e);
    case PLACE_PACK: return cut(e, work_place_pack, new, new, 4.0 * d * new);

    case FF1: return cut_frames(e, work_ff1, 2 * gentle);
    case FF1_IN: return cut_curved(e, &l->ff1.in);
    case FF1_BEND: return cut_frames(e, work_ff1_bend, curve);
    case FF1_OUT: return cut_matrix(e, &l->ff1.out, y, step);
    case ATT: return cut_frames(e, work_att, gentle);
    case ATT_QKV:
        e->in.frames = e->frames;
        e->tasks = 0;
        task(e, &l->att.q, e->in, y, step);
        task(e, &l->att.k, e->in, y + d, step);
        task(e, &l->att.v, e->in, y + 2 * d, step);
        return cut_rows(e);
    case ATT_LOOK: return cut(e, work_look, n->heads * ((e->frames + LOOK - 1) / LOOK), 1, (0.9 * e->frames + 20) * d * e->frames);
    case ATT_MIX: return cut_frames(e, work_mix, gentle / 2);
    case ATT_OUT: return cut_matrix(e, &l->att.out, y, step);
    case CONV: return cut_frames(e, work_conv, gentle);
    case CONV_IN: return cut_matrix(e, &l->conv.in, y, step);
    case CTC_GATE:
    case CONV_GATE: return cut_frames(e, work_gate, gentle);
    case CTC_DEEP:
    case CONV_DEEP: return cut_frames(e, work_deep, 2 * gentle);
    case CONV_OUT: return cut_matrix(e, &l->conv.out, y, step);
    case FF2: return cut_frames(e, work_ff2, gentle);
    case FF2_IN: return cut_curved(e, &l->ff2.in);
    case FF2_BEND: return cut_frames(e, work_ff2_bend, curve);
    case FF2_OUT: return cut_matrix(e, &l->ff2.out, y, step);
    case LAST: return cut_frames(e, work_last, gentle);

    case CTC_IN: return cut_matrix(e, &n->ctc[e->part].in, y, step);
    case CTC_OUT: return cut_matrix(e, &n->ctc[e->part].out, y, step);
    case CTC_NEXT: return cut_frames(e, work_next, gentle);
    case SCORE: return cut_matrix(e, &n->score, y, step);
    case BEST: return cut_frames(e, e->words ? work_guess : work_best, (e->words ? 40.0 : 1.0) * n->tokens);
    case FOLLOW: return cut(e, work_follow, least(FOLLOWED, e->frames - e->at), FOLLOWED, 15e3 * FOLLOWED);

    case HEAR: return cut_matrix(e, &n->join_enc, e->heard, (size_t)n->join);
    case GATES:
        remember(e);
        return cut_rows(e);
    case CELL: return cut(e, work_cell, 1, 1, clocks(&n->join_pred, 1) + 40 * n->memory);
    case AHEAD:
        look_ahead(e);
        return cut_rows(e);
    default: return 0;
    }
}

static float progress(const struct ears *e) { return __builtin_fminf((float)(e->done / e->all), 0.99f); }

int ears_kind(const struct ears *e)                            // another core may just begin the next step: then it is that one, or this one
{
    switch (__atomic_load_n(&e->step, __ATOMIC_RELAXED)) {
    case MEL: case LEVEL: case HALVE: case HALVE_AGAIN: return 0;
    case SUB: case PLACE_ROWS: case FF1_IN: case FF1_OUT: case ATT_QKV: case ATT_OUT: case CONV_IN: case CONV_OUT: case FF2_IN: case FF2_OUT:
    case CTC_IN: case CTC_OUT: case SCORE: case HEAR: case GATES: case AHEAD: return 1;
    case ATT_LOOK: return 2;
    case CONV_DEEP: case CTC_DEEP: return 3;
    default: return 4;
    }
}

int ears_pieces(struct ears *e)
{
    const int pieces = next_step(e);
    tell(e, pieces ? progress(e) : 1);
    return pieces;
}

int ears_help(struct ears *e)
{
    const uint64_t seen = __atomic_load_n(&e->ticket, __ATOMIC_ACQUIRE);
    if ((seen & MANY) >= (seen >> 20 & MANY)) return 0;
    const uint64_t mine = __atomic_fetch_add(&e->ticket, 1, __ATOMIC_ACQ_REL);                          // may be of the next step already
    const int piece = (int)(mine & MANY);
    if (piece >= (int)(mine >> 20 & MANY)) return 0;           // somebody was faster
    if (!__atomic_load_n(&e->stop, __ATOMIC_RELAXED)) ears_piece(e, piece);
    if (__atomic_sub_fetch(&e->left, 1, __ATOMIC_ACQ_REL)) return 1;
    const int pieces = __atomic_load_n(&e->stop, __ATOMIC_RELAXED) ? 0 : next_step(e);                  // the last one of a step begins the next
    if (pieces) tell(e, progress(e));
    offer(e, (mine >> 40) + 1, pieces);
    if (!pieces) tell(e, 1);                                   // the very last thing: now somebody may begin another phrase
    return 1;
}

void ears_piece(struct ears *e, int piece)
{
    const int64_t units = (e->count + e->unit - 1) / e->unit;
    const int from = (int)(units * piece / e->pieces) * e->unit, to = least((int)(units * (piece + 1) / e->pieces) * e->unit, e->count);
    // a workplace that no other core has. There are enough of them, so this ends at once
    for (int i = 0;; i = (i + 1) % EARS_HANDS) {
        struct hand *h = e->hand + i;
        if (__atomic_exchange_n(&h->busy, 1, __ATOMIC_ACQUIRE)) continue;
        e->work(e, h, from, to);
        __atomic_store_n(&h->busy, 0, __ATOMIC_RELEASE);
        return;
    }
}
