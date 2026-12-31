// The memory of one program: its files, and all that the engine needs for it. It comes out of one piece. When the program has ended, however that was, the piece
// gets begun anew as a whole, and nobody has to look for what was left in it
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
struct heap;
struct heap *heap_begin(void *at, size_t n);                   // NULL: that is too small
void *heap_get(struct heap *h, size_t n);                      // 16 bytes aligned, with anything in it. NULL: there is not so much left
void *heap_change(struct heap *h, void *p, size_t n);          // like realloc
void heap_free(struct heap *h, void *p);
size_t heap_used(const struct heap *h);
size_t heap_most(const struct heap *h);                        // that was in use at one moment
bool heap_right(const struct heap *h);                         // for tests: walks through all of it
#ifdef __cplusplus
}
#endif
