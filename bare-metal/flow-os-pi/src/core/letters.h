// Text over the picture. The letters are those of JetBrains Mono (OFL), made by tools/make-letters.py: printable ASCII and a few signs.
#ifndef LETTERS_H
#define LETTERS_H

#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct letters { int w, h; const unsigned char *px; };         // cell size; coverage 0..255, one glyph after the other, from ' ' on
extern const struct letters letters_small, letters_large;      // cells of about 9x18 and 14x28 pixels

// Both draw only into the rows y0..y1-1 of the picture, so that each core can do its own rows. "to" points at row y0, as flow_over
// gives it. x and y are places in the whole picture; what lies outside of it or of these rows is left out.
// colour 0xRRGGBB, strength 0..255. A newline begins the next line at x.
void letters_draw(uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, const struct letters *l, int x, int y, const char *text,
                  uint32_t colour, int strength);
void letters_shade(uint32_t *to, size_t pitch_bytes, int width, int y0, int y1, int x, int y, int w, int h, int keep);
                                                               // darkens a box: keep/256 of the light stays
#ifdef __cplusplus
}
#endif
#endif
