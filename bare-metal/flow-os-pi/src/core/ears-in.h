// What the files of the speech engine share with each other, and with its tests.
#ifndef EARS_IN_H
#define EARS_IN_H

#include "ears.h"
#include <stdbool.h>

#define TIGHT static inline __attribute__((always_inline))
enum { LINE = 64 };                                            // bytes of a cache line: whatever is large begins at a multiple of it
enum { HEAD = 64 };                                            // columns of one head of the attention
enum { BAND = 8 };                                             // rows that a loop with floats does at once
enum { PART = 512 };                                           // columns of such a band that fit into the first cache

// The kernel is built with -ffreestanding: there sqrtf and its relatives are only names to the compiler, and each of them becomes a call.
// So where it matters they are called __builtin_...: that is one instruction everywhere
TIGHT int least(int a, int b) { return a < b ? a : b; }
TIGHT int most(int a, int b) { return a > b ? a : b; }
TIGHT size_t up(size_t n, size_t to) { return (n + to - 1) / to * to; }

// ---- ears-file.c: the model file

enum format { F32, F16, BF16, I8, I4, BYTES, U32 };

struct matrix {                                                // y = weights * x + offset
    const uint8_t *values;                                     // NULL: this model has no such matrix
    const float *scale, *offset;                               // offset: NULL if there are none
    int32_t *sums;                                             // for whole numbers, see ears-math.c: two for each row
    int rows, cols, wide;                                      // wide: columns with what was added to them
    int format, pack, deep, group;                             // how the file has them: FORMAT.md
    enum { FLOATS, WHOLE, HALVES } way;                        // of the multiplication
};

struct ff { const float *norm; struct matrix in, out; };
struct conv { const float *norm, *deep; struct matrix in, out; };
struct layer {
    struct ff ff1, ff2;
    struct { const float *norm, *uv; struct matrix q, k, v, pos, out; } att;
    struct conv conv;
    const float *norm;
    float *places;                                             // att.pos times the sines of all distances
};
enum { BLOCKS = 4, CTC = 1, TRANSDUCER = 2 };

struct network {
    int hop, fft, mels, channels, width, heads, layers, inner, taps, left, right, tokens, ways, blocks, memory, join, steps, most;
    float emphasis, guard, spread;
    const uint32_t *words;
    const uint8_t *letters;
    const float *window, *bands, *sub0, *sub1, *sub3;
    struct matrix sub2, sub4, sub_out;
    struct conv ctc[BLOCKS];
    struct matrix score;                                       // of the CTC way
    struct matrix embed, pred_x, pred_h, join_enc, join_pred, join_score;
};

// Checks everything but the checksum, and fills in the numbers and the places of the tensors. layer: NULL, or room for all of them
bool file_read(const void *file, size_t n, struct network *net, struct layer *layer);
bool file_whole(const void *file, size_t n);                   // the checksum is right
int file_text(const struct network *net, const uint32_t *token, int n, char *to, size_t size);

// ---- ears-math.c: everything that takes time

struct input {                                                 // the frames that a matrix gets, in the form that its loops like
    int frames;
    size_t step;                                               // from one frame to the next, in numbers
    float *f;
    int8_t *q;                                                 // whole numbers: real = (q - zero) * scale
    float *scale;
    int32_t *zero, *sum;                                       // sum: of the products of each frame with itself, see HALVES
};

size_t matrix_sums(const struct matrix *m);                    // bytes that matrix_look needs
void matrix_look(struct matrix *m, int32_t *sums);             // decides how to multiply
void matrix_row(const struct matrix *m, int row, float *to);   // one row as floats
void feed(const struct matrix *m, const struct input *to, int frame, const float *x);              // x: m->cols numbers
// y[frame * step + row] for the rows from..to-1 of all frames; from: a multiple of 8. room: BAND * PART floats
void multiply(const struct matrix *m, const struct input *x, float *y, size_t step, int from, int to, float *room);
// y[t][0..7] += the sum over c of w[c][0..7] * x[t][c], for 1 to 4 frames; cols: a multiple of 4
void band(const float *w, const float *x, size_t x_step, int cols, float *y, size_t y_step, int frames);

void add(float *x, const float *y, int n);                     // these take n in multiples of 16. Only this y may lie anywhere
void norm(float *to, const float *x, const float *gain, int n);                                    // gain: n gains, n offsets
void silu(float *to, const float *x, int n, bool roughly);     // roughly: 1 in 50,000 off, for what will be rounded to 8 bits
void gate(float *to, const float *a, const float *b, int n, bool roughly);                         // a * sigmoid(b)
void deep(float *to, const float *taps, int count, const float *x, size_t step, int t, int frames, int n);
void soften(float *x, int n);                                  // softmax
void sigmoid(float *x, int n);
void tangent(float *x, int n);                                 // tanh
int best(const float *x, int n);                               // the number of the largest; the first of equal ones
// The filters of 3 x 3 points that take every second row and band: for each of the 9 places a tap for all channels, then the offsets. They
// make n channels (a multiple of 16) beginning with the one that "taps" shows. bands: of the result
void filter_one(float *to, const float *taps, int channels, int n, const float *const row[3], int bands);   // to[bands][n], 0 at least
// The same for n pictures that lie side by side: row[1 + 2 * bands][n]
void filter_each(float *to, size_t step, const float *taps, int channels, int n, const float *const row[3], int bands);
void positive(float *x, int n);                                // 0 instead of anything below it

// ---- ears-mel.c: from sound to 80 numbers for each 10 ms

struct mel {
    float turn[512][2];                                        // the unit circle in 512 steps
    int16_t from[128], to[128];                                // where each filter is not zero
};
void mel_start(struct mel *m, const struct network *net);
float mel_guard(const struct network *net, const int16_t *sound, int samples);
void mel_frame(const struct mel *m, const struct network *net, float guard, const int16_t *sound, int samples, int t, float *to,
               float *room);
void mel_level(float *mel, int frames, int mels, float spread, int from, int to);                  // the bands from..to-1 of all frames

// ---- ears.c

enum {                                                         // the steps, in the order in which they come; advance() has the turns
    BEGIN, MEL, LEVEL, HALVE, HALVE_AGAIN, SUB,
    SINES, PLACE, PLACE_ROWS, PLACE_PACK,                      // only for a phrase that is longer than all before
    FF1, FF1_IN, FF1_BEND, FF1_OUT, ATT, ATT_QKV, ATT_LOOK, ATT_MIX, ATT_OUT, CONV, CONV_IN, CONV_GATE, CONV_DEEP, CONV_OUT,
    FF2, FF2_IN, FF2_BEND, FF2_OUT, LAST,
    CTC_IN, CTC_GATE, CTC_DEEP, CTC_OUT, CTC_NEXT, SCORE, BEST, FOLLOW,
    HEAR, GATES, CELL, AHEAD, READY
};

struct hand { uint32_t busy; float *room; };                   // the workplace of one core
struct task { const struct matrix *m; struct input x; float *y; size_t step; bool curve; };            // y[frame * step + row] = m * x

struct ears {
    struct network net;
    struct layer *layer;
    struct mel *mel;
    struct hand hand[EARS_HANDS];
    size_t hand_room;                                          // floats
    int longest, middle;                                       // samples of a phrase; the row of "places" for the distance 0
    bool quick, roughly;                                       // roughly: the weights are whole numbers, so the curves need not be exact

    const int16_t *sound;
    int samples, tens, frames;                                 // tens: of 10 ms, frames: of 80 ms
    float guard;                                               // from mel_guard, for this phrase
    float *tenth, *quarter;                                    // tens x mels; the picture after two of the three halvings
    float *x, *y, *z;                                          // the frames; what a matrix has made of them; what the attention has
    size_t y_step;
    struct input in;                                           // what the next matrix gets
    float *sines;
    int placed;                                                // so many distances have their "places" already
    bool back, ctc;                                            // back: distances to later frames. ctc: this phrase goes the quick way

    float *heard, *state, *next, *gates;                       // of the transducer
    int at, here, last;                                        // the frame it is at, tokens that this frame gave, the last token
    struct words *words;                                       // for the quick way, or NULL
    uint32_t *token;
    int tokens, known;                                         // known: so many may be read by anybody

    // the step that is being done
    int step, part, pieces, count, unit;                       // part: which layer, or block of the CTC way
    void (*work)(struct ears *e, struct hand *h, int from, int to);
    struct task task[3];
    int tasks;
    double done, all;                                          // clocks, about
    float progress;                                            // for others: the same as part of 1
    uint64_t ticket;                                           // of ears_help
    int32_t left;                                              // pieces that are not done
    bool stop;                                                 // nobody wants the text any more
    uint32_t seen;                                             // see ears_seen
};

#endif
