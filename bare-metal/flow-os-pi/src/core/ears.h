// Speech to text without any other computer: a network of the FastConformer kind hears a phrase and writes it down. The weights are in a
// file that tools/ears/convert.py makes (tools/ears/FORMAT.md). It is all one thread's work cut into small pieces, so that any
// number of cores can help, and a core never has to stay longer than about 2 ms.
//
//     ears_hear(e, sound, samples);
//     for (int n; (n = ears_pieces(e)); )
//         for (int i = 0; i < n; i++) ears_piece(e, i);       // several cores: each piece once, in any order, on any core
//     ears_text(e, to, size);
#ifndef EARS_H
#define EARS_H

#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct ears;
enum { EARS_RATE = 16000 };                                    // samples a second, one channel
enum { EARS_HANDS = 4 };                                       // so many cores at most may be in ears_piece at the same time

// Bytes of memory for phrases of up to so many samples. 0: this is no good model file, or not one for this engine. The file must lie at a
// multiple of 64. Reads all of it once, for the checksum
size_t ears_size(const void *model, size_t n, int samples);
// memory: at a multiple of 64. The file is what ears_size has seen; it is needed until the end
struct ears *ears_start(void *memory, const void *model, size_t n, int samples);

// A new phrase; the sound must stay until its text is ready. How loud it is does not matter: quiet voices are lifted by themselves
void ears_hear(struct ears *e, const int16_t *sound, int samples);
// The next step has so many pieces. 0: the text is ready. For one core, when all pieces of the step before are done
int ears_pieces(struct ears *e);
void ears_piece(struct ears *e, int piece);
// Or without anybody who leads: every core that has time calls this, until ears_done is 1. It does one piece, and whoever ends a step
// begins the next one. 0: just now there is nothing to do, others are busy with the last pieces of a step (or the text is ready)
int ears_help(struct ears *e);
// Nobody wants this text any more. For the core that has begun it; the others may be in the middle of a piece. They end that one and leave
// out all others, and then ears_done is 1. Before that no other phrase may begin. What ears_text says after it is of no use
void ears_stop(struct ears *e);
// Once after ears_start, in the place of ears_hear, and then the same way until ears_done is 1: what is the same for all phrases gets
// calculated now. Without it the first phrase does that, and each one that is longer than all before
void ears_prepare(struct ears *e);
// UTF-8, always whole characters and a 0 at the end; returns the length. Any core, at any time but during ears_hear: before the end it is
// what is known so far
int ears_text(const struct ears *e, char *to, size_t size);
// What kind of work its step is, for whoever counts: 0 sound into a picture, 1 matrices, 2 attention, 3 filters, 4 all the rest
int ears_kind(const struct ears *e);
// When ears_done is 1: a checksum over the best tokens of each moment and how sure the network was of them. For comparing two versions: the text alone
// hides about half of all small mistakes
uint32_t ears_seen(const struct ears *e);
float ears_done(const struct ears *e);                         // 0..1, about; 1 only when the text is ready. Any core may ask at any time

// Some models have two ways from what was heard to the text: a quick one that takes each moment for itself (CTC), and one that also
// remembers what it has written (a transducer). At first it is the second, if there is one. Not in the middle of a phrase
void ears_quick(struct ears *e, int on);
// The quick way hears each moment for itself, so it knows nothing of words. A file that says which tokens follow each other (ears-words.h)
// makes up for that, for next to no time. Bytes of memory for it; 0: this is no good file. Reads all of it once
size_t ears_words_size(const struct ears *e, const void *file, size_t n);
// From the next phrase on. memory (at a multiple of 64) and file must stay until the end. 0: it was made for another speech model, or is
// no good file; then nothing changes. With NULL as the file: without it again
int ears_words(struct ears *e, void *memory, const void *file, size_t n);

#ifdef __cplusplus
}
#endif
#endif
