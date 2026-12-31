// Which words follow each other: a language model in a file of its own (words.bin, tools/ears/FORMAT.md) helps the quick way of
// the speech model (CTC), which takes each moment for itself. Instead of the best token of each frame it follows the best few texts
// at the same time and asks for each new token how likely it is after the three before it. Beside the network that costs nothing.
//
//     words_hear(w);
//     for each frame, one after the other, on one core:
//         n = words_guess(scores, tokens, best, &nothing);    // this may be done by any core before that
//         words_frame(w, best, n, nothing);
//     words_tokens(w, to, most);
#ifndef EARS_WORDS_H
#define EARS_WORDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct words;
struct guess { uint32_t token; float p; };                     // p: the natural logarithm of a probability
enum { WORDS_GUESSES = 8, WORDS_WIDTH = 8 };                   // tokens of a frame that are looked at, texts that are followed: enough

// Bytes of memory for phrases of up to so many frames, following so many texts (1 to 64). 0: this is no good file. The file must lie
// at a multiple of 64 and be there until the end. Reads all of it once
size_t words_size(const void *file, size_t n, int frames, int width);
struct words *words_start(void *memory, const void *file, size_t n, int frames, int width);        // memory: at a multiple of 64
// Is it made for the tokens of this model? starts and letters: the tensors "words" and "letters" of the model's file
bool words_fit(const struct words *w, int tokens, const uint32_t *starts, const uint8_t *letters);

void words_hear(struct words *w);                              // a new phrase
// The best tokens of a frame out of its scores: tokens + 1 of them, the last one means "nothing". Returns how many there are
int words_guess(const float *score, int tokens, struct guess to[WORDS_GUESSES], float *nothing);
// The next frame. More of them than words_size was told are left out
void words_frame(struct words *w, const struct guess *best, int n, float nothing);
int words_tokens(const struct words *w, uint32_t *to, int most);                       // of the best text so far; returns how many

#ifdef __cplusplus
}
#endif
#endif
