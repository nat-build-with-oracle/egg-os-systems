// Any bytes as texts of engines: a page gets ready and is drawn, whatever they are. The sanitizers watch
#include "../src/core/said.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static struct said page, before;
    if (size < 8) return 0;
    const int w = 64 + data[0] / 3, h = 64 + data[1] / 3, rows = data[2] % 5, strength = data[3] * 257 / 255;
    char *copy = malloc(size), *text[9];
    memcpy(copy, data + 8, size - 8);
    copy[size - 8] = 0;
    // Texts, names and notes, one after the other, with a 1 between them
    int n = 0;
    for (char *k = copy; n < 9; k = strchr(k, 1) + 1) {
        text[n++] = k;
        if (!strchr(k, 1)) break;
    }
    struct said_row row[4];
    for (int i = 0; i < 4; i++) {
        row[i] = (struct said_row){ i + 4 < n ? text[i + 4] : "GPU", i + 5 < n ? text[i + 5] : NULL, i < n ? text[i] : NULL,
                                    (enum said_state)(data[4] >> 2 * i & 3) % 3, data[5] * 5 - 60 };
        for (char *k = i < n ? text[i] : NULL; k && *k; k++) if (*k == 1) *k = 0;
    }

    // First by hand
    struct thai *t = malloc(sizeof *t * (1u + data[6]));
    int *begin = malloc(sizeof *begin * 21), letters = thai_read(t, 1 + data[6], copy, size - 8), width = (data[7] - 20) * 200;
    int lines = thai_lines(t, letters, width, begin, 20);
    assert(letters <= data[6] && lines <= 20 && begin[lines] <= letters);
    for (int i = 0; i < lines; i++) {
        assert(begin[i] < begin[i + 1]);
        assert(begin[i + 1] == begin[i] + 1 || thai_width(t, begin[i], begin[i + 1]) <= width);
    }
    struct plate p = { data[1] - 128, data[0] - 128, 1 + data[2] / 4, 1 + data[3] / 4, { 0xffffff, 1, 2, 3 }, NULL };
    p.px = calloc((size_t)(p.w * p.h), sizeof *p.px);
    void *work = malloc(thai_work(data[4]));
    thai_ink(&p, work, data[4], (data[5] - 128) * 200, data[6] * 50, t, 0, letters);
    free(work);
    const int top = data[2] % 40 - 5, some_rows = data[3] % 40;
    work = malloc(thai_halo_work(p.w, some_rows, data[7]));
    thai_halo(&p, work, data[7], data[5] * 3 - 200, top, top + some_rows);
    thai_shade(&p, top, data[6] * 2 - 100);
    free(work);
    uint32_t some[64] = { 0 };
    thai_draw(&p, some, 32, 8, data[3] - 128, data[3] - 120, strength);
    free(p.px);
    free(begin);
    free(t);
    if (data[2] >= 64) {
        free(copy);
        return 0;
    }

    // Then as pages, the second one after the first; first only the places on a large screen
    void *memory = malloc(said_size(w, h));
    for (int k = 0; k < 3; k++) {
        const int wide = 400 + data[0] * 7, high = 400 + data[1] * 7;
        said_begin(&page, memory, wide, high, 64, 44, row, rows, (float)data[6] / 4, k ? &before : NULL);
        assert(page.left >= 0 && page.left + page.column < wide && page.em >= 8);
        for (int i = 0; i < page.rows; i++) {
            const struct said_text *r = &page.row[i];
            assert(r->lines >= 1 && r->lines <= SAID_LINES && r->y > 0 && r->y < high && !r->begin[0] && r->begin[SAID_LINES] <= r->n);
            for (int l = 0; l < SAID_LINES; l++) assert(r->begin[l] <= r->begin[l + 1]);
            assert(!i || r->y > page.row[i - 1].y);
        }
        before = page;
        for (int i = 0; i < rows; i++) if (data[4] >> (i + k) & 1) row[i].state = SAID_DONE, row[i].note = "13.8 s";
        if (k) row[data[5] % 4].text = "ครับ";
    }
    for (int k = 0; k < 2; k++) {
        int steps = 0;
        said_begin(&page, memory, w, h, data[5] % 40, data[7] % 40, row, rows, (float)data[6] / 4, k ? &before : NULL);
        while (said_step(&page)) assert(++steps < 1000);
        said_part(&page, data[5] % 6 - 1, data[6] * 6 - 100);
        before = page;
        row[data[4] >> 6].state = SAID_DONE;
    }
    uint32_t *px = malloc((size_t)(w * 8) * 4);
    for (int y = 0; y < h; y += 8) {
        memset(px, 0x40, (size_t)(w * 8) * 4);
        said_draw(&page, px, (size_t)w * 4, w, y, y + 8 < h ? y + 8 : h, strength);
    }
    free(px);
    free(memory);
    free(copy);
    return 0;
}
