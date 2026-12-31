// Memory: 20000 words get made, sorted by the C library, copied and counted
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int order(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
int main(void)
{
    enum { N = 20000 };
    char **all = malloc(N * sizeof *all);
    uint32_t dice = 2463534242, sum = 0;
    size_t length = 0;
    for (int i = 0; i < N; i++) {
        char w[24];
        dice ^= dice << 13, dice ^= dice >> 17, dice ^= dice << 5;
        const int n = 3 + (int)(dice >> 8) % 12;
        for (int k = 0; k < n; k++) w[k] = (char)('a' + (dice >> (k + 3)) % 26);
        w[n] = 0;
        length += (size_t)n;
        all[i] = malloc((size_t)n + 1);
        memcpy(all[i], w, (size_t)n + 1);
    }
    qsort(all, N, sizeof *all, order);
    char *text = malloc(length + N + 1), *end = text;
    for (int i = 0; i < N; i++) { const size_t n = strlen(all[i]); memcpy(end, all[i], n); end += n; *end++ = ' '; free(all[i]); }
    *end = 0;
    for (int i = 0; i < 20; i++) { memmove(text + 1, text, length); sum = sum * 31 + (uint8_t)text[length / 2]; }
    for (const char *p = text; *p; p++) sum = sum * 33 + (uint8_t)*p;
    printf("words %zu %08x\n", length, (unsigned)sum);
}
