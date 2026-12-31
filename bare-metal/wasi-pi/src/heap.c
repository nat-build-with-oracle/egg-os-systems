// Two-level segregated fit: a list of free blocks for each sixteenth of a power of two, and a bit for each list that has one. So looking for a block never takes long.
// After M. Masmano, I. Ripoll, A. Crespo, J. Real: TLSF: a new dynamic memory allocator for real-time systems (2004)
#include "heap.h"
#include <stdint.h>
#include <string.h>

enum { HEAD = 16, LEAST = 16, PARTS = 16, LEVELS = 26 };       // blocks below 256 bytes: level 0, a list for each size. Up to 4 GB

struct block {
    struct block *below;                                       // its neighbour in the memory. NULL: it is the first one
    size_t size;                                               // of what is behind these two lines, a multiple of 16. Bit 0: it is free
    struct block *next, *last;                                 // of the same list. Only in a free one: the others have their contents here
};
_Static_assert(offsetof(struct block, next) == HEAD, "the contents begin behind 16 bytes");

struct heap {
    struct block *first, *end;                                 // end: behind the last one, size 0, never free
    size_t used, most;
    uint32_t levels;                                           // bits: this level has a block
    uint16_t parts[LEVELS];                                    // bits: this list has one
    struct block *list[LEVELS][PARTS];
};

static size_t size(const struct block *b) { return b->size & ~(size_t)1; }
static bool is_free(const struct block *b) { return b->size & 1; }
static struct block *above(const struct block *b) { return (struct block *)((char *)b + HEAD + size(b)); }

static void where(size_t n, unsigned *level, unsigned *part)
{
    if (n < 256) { *level = 0, *part = (unsigned)(n / 16); return; }
    const unsigned top = 63 - (unsigned)__builtin_clzll(n);
    *level = top - 7, *part = (unsigned)(n >> (top - 4)) & 15;
}

static void put(struct heap *h, struct block *b)               // into its list
{
    unsigned level, part;
    where(size(b), &level, &part);
    b->size |= 1;
    b->last = NULL, b->next = h->list[level][part];
    if (b->next) b->next->last = b;
    h->list[level][part] = b;
    h->parts[level] |= (uint16_t)(1u << part);
    h->levels |= 1u << level;
}

static void take(struct heap *h, struct block *b)              // out of its list
{
    unsigned level, part;
    where(size(b), &level, &part);
    if (b->next) b->next->last = b->last;
    if (b->last) b->last->next = b->next;
    else if (!(h->list[level][part] = b->next) && !(h->parts[level] &= (uint16_t)~(1u << part))) h->levels &= ~(1u << level);
    b->size &= ~(size_t)1;
}

static void cut(struct heap *h, struct block *b, size_t n)     // what it does not need becomes a free block
{
    if (size(b) < n + HEAD + LEAST) return;
    struct block *rest = (struct block *)((char *)b + HEAD + n), *top = above(b);
    rest->below = b, rest->size = size(b) - n - HEAD;
    b->size = n;
    if (is_free(top)) take(h, top), rest->size += HEAD + size(top);
    above(rest)->below = rest;
    put(h, rest);
}

static struct block *find(struct heap *h, size_t n)
{
    unsigned level, part;
    size_t up = n;                                             // every block in the list of this size is large enough
    if (n >= 256) up += ((size_t)1 << (63 - __builtin_clzll(n) - 4)) - 1;
    where(up, &level, &part);
    if (level < LEVELS) {
        uint32_t bits = h->parts[level] & (0xffffu << part);
        if (!bits) {
            const uint32_t levels = level + 1 < LEVELS ? h->levels & (~0u << (level + 1)) : 0;
            if (levels) level = (unsigned)__builtin_ctz(levels), bits = h->parts[level];
        }
        if (bits) return h->list[level][__builtin_ctz(bits)];
    }
    where(n, &level, &part);                                   // and in the list below there may be one that is just large enough
    struct block *b = level < LEVELS ? h->list[level][part] : NULL;
    while (b && size(b) < n) b = b->next;
    return b;
}

struct heap *heap_begin(void *at, size_t n)
{
    const uintptr_t from = ((uintptr_t)at + 15) & ~(uintptr_t)15, to = ((uintptr_t)at + n) & ~(uintptr_t)15;
    const size_t mine = (sizeof(struct heap) + 15) & ~(size_t)15;
    if (to < from || to - from < mine + 2 * HEAD + LEAST) return NULL;
    struct heap *h = (struct heap *)from;
    memset(h, 0, sizeof *h);
    h->first = (struct block *)(from + mine), h->end = (struct block *)(to - HEAD);
    h->first->below = NULL, h->first->size = (size_t)((char *)h->end - (char *)h->first) - HEAD;
    h->end->below = h->first, h->end->size = 0;
    put(h, h->first);
    return h;
}

static size_t round_up(size_t n) { return n > SIZE_MAX / 2 ? 0 : n < LEAST ? LEAST : (n + 15) & ~(size_t)15; }

static void count(struct heap *h, size_t more, size_t less)
{
    h->used += more - less;
    if (h->used > h->most) h->most = h->used;
}

void *heap_get(struct heap *h, size_t n)
{
    if (!(n = round_up(n))) return NULL;
    struct block *b = find(h, n);
    if (!b) return NULL;
    take(h, b);
    cut(h, b, n);
    count(h, size(b) + HEAD, 0);
    return (char *)b + HEAD;
}

void heap_free(struct heap *h, void *p)
{
    if (!p) return;
    struct block *b = (struct block *)((char *)p - HEAD), *top = above(b);
    count(h, 0, size(b) + HEAD);
    if (is_free(top)) take(h, top), b->size += HEAD + size(top);
    if (b->below && is_free(b->below)) {
        struct block *low = b->below;
        take(h, low);
        low->size += HEAD + size(b);
        b = low;
    }
    above(b)->below = b;
    put(h, b);
}

void *heap_change(struct heap *h, void *p, size_t n)
{
    if (!p) return heap_get(h, n);
    if (!(n = round_up(n))) return NULL;
    struct block *b = (struct block *)((char *)p - HEAD), *top = above(b);
    const size_t old = size(b);
    if (n > old && is_free(top) && old + HEAD + size(top) >= n) {
        take(h, top);
        b->size += HEAD + size(top);
        above(b)->below = b;
    }
    if (n <= size(b)) {
        cut(h, b, n);
        count(h, size(b), old);
        return p;
    }
    void *q = heap_get(h, n);
    if (!q) return NULL;
    memcpy(q, p, old);
    heap_free(h, p);
    return q;
}

size_t heap_used(const struct heap *h) { return h->used; }
size_t heap_most(const struct heap *h) { return h->most; }

bool heap_right(const struct heap *h)
{
    size_t used = 0, frees = 0, listed = 0;
    const struct block *below = NULL, *b = h->first;
    for (; b < h->end; below = b, b = above(b)) {
        if (b->below != below || size(b) % 16 || size(b) < LEAST || (below && is_free(below) && is_free(b))) return false;
        if (is_free(b)) frees++;
        else used += size(b) + HEAD;
    }
    if (b != h->end || b->below != below || b->size || used != h->used) return false;
    for (unsigned i = 0; i < LEVELS; i++) {
        if (!(h->levels >> i & 1) != !h->parts[i]) return false;
        for (unsigned j = 0; j < PARTS; j++) {
            if (!(h->parts[i] >> j & 1) != !h->list[i][j]) return false;
            for (const struct block *f = h->list[i][j], *last = NULL; f; last = f, f = f->next, listed++) {
                unsigned level, part;
                where(size(f), &level, &part);
                if (!is_free(f) || f->last != last || level != i || part != j) return false;
            }
        }
    }
    return listed == frees;
}
