// Any bytes as what the picture gets told: numbers that are none, any spectrum. No sum may run over, and nothing may be written where it
// does not belong. Seeds: "flow DIRECTORY", of test/flow.c.
#include "../src/core/flow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)
enum { SIZES = 8, UNTOUCHED = 0x5a5a5a5a };

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const int sizes[SIZES][2] = { { 64, 36 }, { 1, 1 }, { 33, 40 }, { 7, 3 }, { 100, 57 }, { 16, 9 }, { 200, 11 }, { 9, 90 } };
    static struct flow *flows[SIZES];                          // each begins once: their tables take the most time
    struct { uint8_t size, cell, dots, gap; float number[10]; uint8_t spectrum[256]; } in = { 0 };
    memcpy(&in, data, size < sizeof in ? size : sizeof in);

    const int which = in.size % SIZES, w = sizes[which][0], h = sizes[which][1], line = w + in.gap % 5;
    if (!flows[which]) flows[which] = flow_start(malloc(flow_size(w, h)), w, h);
    struct flow *f = flows[which];
    flow_quality(f, 1 << in.cell % 5);
    flow_dither(f, in.dots & 1);
    const float *n = in.number;
    const struct flow_look look = { n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], in.spectrum, n[8], n[9] };
    uint32_t *to = malloc((size_t)(line * h) * 4);
    memset(to, UNTOUCHED & 255, (size_t)(line * h) * 4);
    flow_one(f, &look, to, (size_t)line * 4);
    for (int i = 0; i < line * h; i++) MUST(i % line < w ? to[i] >> 24 == 0 : to[i] == UNTOUCHED);
    free(to);
    return 0;
}
