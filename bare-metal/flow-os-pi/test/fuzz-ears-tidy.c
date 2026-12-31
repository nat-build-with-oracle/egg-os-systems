// Any bytes as a text: src/core/ears-tidy.c may never make it longer, nor cut a character of a text that was right. Seeds:
// "ears-tidy DIRECTORY", of test/ears-tidy.c.
#include "../src/core/ears-tidy.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static bool utf8(const char *s)
{
    for (; *s; s++) {
        const uint8_t c = (uint8_t)*s;
        int more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : -1;
        if (more < 0) return false;
        for (; more; more--) if (((uint8_t)*++s & 0xc0) != 0x80) return false;
    }
    return true;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char *text = malloc(size + 1);                             // exactly so long: the sanitizer sees each step beyond it
    memcpy(text, data, size);
    text[size] = 0;
    const size_t before = strlen(text);
    const bool right = utf8(text);
    const size_t n = ears_tidy(text);
    MUST(n <= before && n == strlen(text));
    MUST(!right || utf8(text));
    free(text);
    return 0;
}
