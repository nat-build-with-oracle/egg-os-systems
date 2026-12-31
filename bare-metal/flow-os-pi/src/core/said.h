// What was said, as up to four engines wrote it down: their texts under each other over the lower part of the picture, each with the name
// of its engine and a note, for example how long it took. What most of the others wrote differently is golden; a golden bar stands where
// they have more words.
//
// A page gets ready in small steps on one core, while an older one is still on the screen:
//      said_begin(&page[next], memory[next], width, height, 64, 44, rows, n, seconds, same phrase ? &page[now] : NULL);
//      while (said_step(&page[next])) { something else }      // up to 160 steps, 1 to 3 ms each on a Pi (worked out, not measured)
//      now = next, between two pictures; and said_draw(&page[now], ...) on any core, for each picture
#ifndef SAID_H
#define SAID_H

#include <stdbool.h>
#include "thai.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { SAID_ROWS = 4, SAID_LETTERS = 500, SAID_LINES = 12, SAID_NAME = 24 };

enum said_state { SAID_WAITS, SAID_DONE, SAID_FAILED };

struct said_row {                                              // one engine. Texts are UTF-8, NULL is an empty one
    const char *name, *note;                                   // "Pi", "2.9 s"
    const char *text;                                          // SAID_WAITS: what there is already. SAID_FAILED: what went wrong
    enum said_state state;
    int part;                                                  // SAID_WAITS: how much of the work is done, 0 to 1000; below 0: nobody knows
};

struct said {
    struct plate plate;
    int w, h, top, bottom;                                     // the screen, and how many rows of it at the top and bottom belong to others
    int em, left, column, width;                               // size of the letters; where the block begins, how wide its names are, and
    int rows, others, step, expect;                            // the lines (0: no text yet). In pixels, but width and expect in 1/1000 em
    bool above;                                                // the names stand above the texts
    uint8_t *work;
    struct said_text {
        enum said_state state;
        int part, n, names, notes;
        int lines, width, begin[SAID_LINES + 1], y;            // width of its lines; y: base line of the first one, on the screen
        uint8_t same[SAID_LETTERS], more[SAID_LETTERS + 1];    // how many others wrote the same letter, and how many have more before it
        struct thai text[SAID_LETTERS + 1], name[SAID_NAME + 1], note[SAID_NAME + 1];
    } row[SAID_ROWS];
};

size_t said_size(int w, int h);                                // bytes of memory for one page; it has to begin at a multiple of 4
// The strings are not needed any more afterwards. top, bottom: rows of the screen to keep free. seconds: how long the phrase was, so that
// rows which wait for their text get the room that they will need; 0: not known. before: the page that is on the screen, if it shows
// the same phrase: then a text that stands there stays where it is while others come in, unless there is not enough room for them
void said_begin(struct said *s, void *memory, int w, int h, int top, int bottom, const struct said_row *row, int rows, float seconds,
                const struct said *before);
bool said_step(struct said *s);                                // does a small part of the work. false: the page is ready
// Moves the bar of a row that waits for its text, on a page that is ready. Takes no time, but nobody may draw the page meanwhile
void said_part(struct said *s, int row, int part);
// Any core: the rows y0 to y1 - 1 of the picture, "to" points at row y0. strength: 0 to 256
void said_draw(const struct said *s, uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int strength);

#ifdef __cplusplus
}
#endif
#endif
