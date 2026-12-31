// The Flow orb: the "Starry Night porthole" of flowengine and the voice box of the-oracle-voice, both from Soul Brews Studio (their
// licences: LICENCES.md), without a GPU.
#ifndef FLOW_H
#define FLOW_H

#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// After so many seconds, 800 * pi, every wave of the picture is where it was at 0, and the ripple of the voice box has just faded out.
// That is the moment to let the time begin again: after a full hour, say, the whole picture would jump.
#define FLOW_AGAIN 2513.2741228718345

struct flow_look {                                             // everything that can change from one frame to the next
    float time;                                                // seconds, from 0 to FLOW_AGAIN
    float level, peak, bass, voice;                            // 0..1
    float flip;                                                // 0: bars hang inward, as flowengine begins; 1: outward, as in the app
    float box;                                                 // 0: flowengine's porthole. 1: the "voice box" of the Swift app
    float power;                                               // 0..1: held key, flames (Swift app: "Super Saiyan")
    const unsigned char *spectrum;                             // 256 bins; needed until the last piece of the frame is done
    float rest, breath;                                        // 0..1, of the voice box while nobody speaks, see sound_rest: how far its
                                                               // ripple is gone, and how much larger its glow is
};

struct flow;
enum { FLOW_STEPS = 3 };                                       // a frame is made in this many steps, one after the other
enum { FLOW_HANDS = 8 };                                       // so many cores at most may be in flow_piece at the same time

size_t flow_size(int width, int height);                       // bytes of memory for flow_start
struct flow *flow_start(void *memory, int width, int height);  // 16-byte aligned; the tables get filled, which may take a second
void flow_quality(struct flow *f, int cell);                   // the soft parts are calculated for each cell-th pixel: 1 (all) 2 4 8. More
                                                               // counts as 8: it would be coarser, but not faster. Not in the middle of
                                                               // a frame
void flow_dither(struct flow *f, int on);                      // from the start on: dots hide the steps in the dark parts; for tests: 0

// Called by the piece that has just finished the rows y0..y1-1 in normal, fast memory, before it copies them to the screen: the
// place to draw text. "rows" points at row y0.
void flow_over(struct flow *f, void (*over)(void *context, uint32_t *rows, size_t pitch_bytes, int width, int y0, int y1),
               void *context);

// Pixels are 0x00RRGGBB. Each is written once per frame, and "to" is never read.
void flow_frame(struct flow *f, const struct flow_look *look, uint32_t *to, size_t pitch_bytes);   // one core: prepares
int flow_pieces(const struct flow *f, int step);               // pieces of work in this step
void flow_piece(struct flow *f, int step, int piece);          // any core, any order, each piece once; but one step after the other
void flow_one(struct flow *f, const struct flow_look *look, uint32_t *to, size_t pitch_bytes);     // all of it on this core

#ifdef __cplusplus
}
#endif
#endif
