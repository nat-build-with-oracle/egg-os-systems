// heap.h by malloc, so that the address sanitizer sees each piece by itself
#include "../src/heap.h"
#include <stdlib.h>
#include <string.h>
struct heap { size_t left; };
struct before { size_t n, pad; };
struct heap *heap_begin(void *at, size_t n) { static struct heap h; (void)at; h.left = n; return &h; }
void *heap_get(struct heap *h, size_t n)
{
    struct before *b = n + sizeof *b <= h->left && n < h->left ? malloc(sizeof *b + n) : NULL;
    if (!b) return NULL;
    b->n = n, h->left -= n;
    return memset(b + 1, 0xa5, n);
}
void heap_free(struct heap *h, void *p) { if (p) { struct before *b = (struct before *)p - 1; h->left += b->n; free(b); } }
void *heap_change(struct heap *h, void *p, size_t n)
{
    void *q = heap_get(h, n);
    if (!q || !p) return q;
    const size_t old = ((struct before *)p - 1)->n;
    memcpy(q, p, old < n ? old : n);
    heap_free(h, p);
    return q;
}
size_t heap_used(const struct heap *h) { (void)h; return 0; }
size_t heap_most(const struct heap *h) { (void)h; return 0; }
bool heap_right(const struct heap *h) { (void)h; return true; }
