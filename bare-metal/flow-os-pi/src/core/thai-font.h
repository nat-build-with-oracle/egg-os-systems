// What tools/make-thai.py takes out of the fonts for thai.c. Lengths are thousandths of the letter size; x goes to the right, y goes up.
#ifndef THAI_FONT_H
#define THAI_FONT_H

#include <stdint.h>

// ---- outlines, as in a TrueType font: a point lies on the line, or it pulls at a curve between two others

struct thai_part { uint16_t contour; int16_t x, y; };          // a contour, and where its first point is
extern const int16_t thai_points[][2];                         // 2 * x, and 1 more if it only pulls; y. The first of a contour is 0, 0
extern const uint16_t thai_contours[];                         // where the points of each contour begin
extern const struct thai_part thai_parts[];
extern const uint16_t thai_shapes[];                           // where the parts of each shape begin. Shape 0 is empty
extern const int thai_widest, thai_highest;                    // no shape is larger

// ---- letters: all that has a place of its own in the line

struct thai_letter {
    uint16_t code, wide;
    uint16_t shape[3];                                         // plain; with a sign above it; with one below
    uint8_t after, before;                                     // its class as the left one of two letters, and as the right one
    uint8_t kind;                                              // signs above it: 0 as over ko kai, 1 narrow, as over po pla, 2: it has none
    int16_t above_x, above_y, below_x, below_y;                // and how much further they stand than there
};
extern const struct thai_letter thai_letters[];                // in the order of their codes
extern const int thai_count, thai_consonants;                  // how many letters; the first of the 46 consonants, which stand in a row
extern const int thai_unknown, thai_circle, thai_aa;           // a box; the circle that carries a sign which has no letter; sara aa

// ---- signs above and below. Their numbers: 1-7 mai han-akat, sara i, ii, ue, uee, maitaikhu, nikhahit; 8-13 mai ek, tho, tri,
// chattawa, thanthakhat, yamakkan. Below: 1 phinthu, 2 sara u, 3 sara uu

enum { SIGNS = 14, FIRST_TONE = 8 };
struct thai_sign { uint16_t shape; int16_t x, y; };
extern const struct thai_sign thai_above[2][SIGNS][SIGNS][2];  // for both kinds: what one or two signs look like, and where they stand
extern const struct thai_sign thai_below[4];

// ---- gaps: letters stand closer or further apart than their widths say. What is above them matters too

extern const uint8_t thai_after_signs[SIGNS][SIGNS], thai_before_signs[SIGNS][SIGNS];          // groups of signs that do the same
extern const uint8_t thai_after[46][9], thai_before[46][4];    // the classes of a consonant under each of these groups
extern const uint16_t thai_gap_rows[];                         // where the gaps of each class of left letters begin
extern const int16_t thai_gaps[][2];                           // the class of the right letter, and the gap; those that are not here are 0

// ---- words: the weights of tools/make-thai-words.c, each a character

enum { THAI_WORDS_ZERO = 80 };                                 // the character that weighs nothing
extern const char thai_words[512][129];
extern const int thai_words_all;                               // what every place gets

#endif
