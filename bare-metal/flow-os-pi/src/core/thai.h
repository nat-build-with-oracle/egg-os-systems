// Thai and English over the picture, at any size, with letters of their own widths, and the signs above and below them where they belong.
// The letters are outlines (thai-font.c). A text is made ready once, when it is new:
//      thai_read      bytes become letters, and each gets its place
//      thai_lines     where the lines begin
//      thai_ink       a line gets drawn on a plate, thai_halo makes the picture around the letters dark
// From then on thai_draw lays the plate over the rows of every picture, on any number of cores at the same time.
// said.h does all this for the texts of several engines.
#ifndef THAI_H
#define THAI_H

#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { THAI_EM = 1000, THAI_LARGEST = 160 };                   // lengths of a text: 1000 is the size of the letters, whatever that is on
                                                               // the screen; and the largest that thai_ink takes, in pixels
struct thai {                                                  // a letter with everything above and below it. Nothing may come between
    uint16_t letter;                                           // two of them with the same letter and signs look the same
    uint8_t above[2], below;                                   // its signs; 0: none
    uint8_t cut;                                               // how good a place this is to begin a line, see below
    uint8_t tone;                                              // which colour of the plate it gets, 0 to 3
    int32_t x;                                                 // where it stands, if all of the text is one line
};
enum { THAI_NEVER = 0, THAI_WORD = 82, THAI_SURE = 130, THAI_SPACE = 140 };        // cut. 82: as likely as not, a new word begins here

// Any bytes. Returns how many letters came out, less than max: behind the last one is another, which only says where the text ends
int thai_read(struct thai *to, int max, const char *text, size_t bytes);
unsigned thai_code(const struct thai *t);                      // the character of the letter, without its signs
int thai_width(const struct thai *t, int a, int b);            // of a line with the letters a to b - 1; spaces at its end do not count
// Finds lines that are not wider than "width", at most "max". They begin at begin[0], begin[1] and so on; one more number says where the
// last one ends: before n if there was not enough room. Returns how many
int thai_lines(const struct thai *t, int n, int width, int *begin, int max);

struct plate {                                                 // letters, ready to be laid over a picture
    int x, y, w, h;                                            // where on the screen
    uint32_t colour[4];                                        // 0xRRGGBB
    uint16_t *px;                                              // w * h. Bits 0-7: how much of the picture goes, in 1/256,
};                                                             // 8-13: how much of a letter is there, in 1/63, 14-15: which colour

// Draws the letters a to b - 1 on a plate, which has to be all 0 at first. x, y: where the line begins, on its base line, in 1/256 pixels
// from the corner of the plate. What does not fit is left out. work: thai_work(size) bytes that nobody else uses meanwhile
size_t thai_work(int size);
void thai_ink(struct plate *p, void *work, int size, int x, int y, const struct thai *t, int a, int b);

// When all letters are there: makes the picture dark under them and close around them, in the rows y0 to y1 - 1 of the plate. The rows can
// come in pieces, in any order, but not two at the same time. reach: pixels; strength: 0 to 256
size_t thai_halo_work(int w, int rows, int reach);
void thai_halo(struct plate *p, void *work, int reach, int strength, int y0, int y1);
void thai_shade(struct plate *p, int y, int keep);             // and keep/256 is left of the picture in row y, everywhere

// Like letters_draw: only the rows y0 to y1 - 1 of the picture, "to" points at row y0. strength: 0 to 256, to fade in and out
void thai_draw(const struct plate *p, uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int strength);

#ifdef __cplusplus
}
#endif
#endif
