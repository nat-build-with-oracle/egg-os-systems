// For listen.cpp: a small speech model and its words, made from random numbers. ears-small.h is C and not C++
#include "../ears-small.h"
void *listen_model(int which, size_t *n, void **words, size_t *words_n);
void *listen_model(int which, size_t *n, void **words, size_t *words_n)
{
    static const struct packing how = { 0, 1, 1, 0, 0 };
    static const struct shape shapes[] = {
        { .mels = 24, .channels = 32, .width = 128, .layers = 2, .inner = 176, .taps = 9, .left = -1, .right = -1, .tokens = 20, .ways = 1, .blocks = 2 },
        { .mels = 8, .channels = 16, .width = 64, .layers = 1, .inner = 16, .taps = 3, .left = -1, .right = -1, .tokens = 240, .ways = 2, .memory = 16, .join = 16, .steps = 15, .most = 4 },
    };
    uint8_t *model = make_model(&shapes[which], how, 7, n);
    *words = which ? NULL : make_words(model, shapes[which].tokens, 4, words_n);       // the first one has words, and its text is there at the end. The other one's comes bit by bit
    return model;
}
