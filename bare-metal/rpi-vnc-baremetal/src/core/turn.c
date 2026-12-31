// A monitor that stands on its side or upside down: the picture on it is turned to the right by 90, 180 or 270 degrees. We draw it
// upright in ordinary memory. Only what goes from there to the monitor passes here, and what comes back from a finger on its glass.
#include "core.h"

struct rect turn_rect(struct rect r, int turn, int w, int h)
{
    switch (turn) {
    case 90: return (struct rect){ h - r.y - r.h, r.x, r.h, r.w };
    case 180: return (struct rect){ w - r.x - r.w, h - r.y - r.h, r.w, r.h };
    case 270: return (struct rect){ r.y, w - r.x - r.w, r.h, r.w };
    default: return r;
    }
}

const uint32_t *turn_row(const struct canvas *picture, int turn, int x, int y, int *step)
{
    const int w = picture->w, h = picture->h;
    switch (turn) {
    case 90: *step = -w; return picture->px + (size_t)(h - 1 - x) * w + y;
    case 180: *step = -1; return picture->px + (size_t)(h - 1 - y) * w + w - 1 - x;
    case 270: *step = w; return picture->px + (size_t)x * w + w - 1 - y;
    default: *step = 1; return picture->px + (size_t)y * w + x;
    }
}

void turn_place(int turn, int *x, int *max_x, int *y, int *max_y)
{
    const int from_x = *x, from_y = *y, end_x = *max_x, end_y = *max_y;
    if (turn == 90) *x = from_y, *max_x = end_y, *y = end_x - from_x, *max_y = end_x;
    if (turn == 180) *x = end_x - from_x, *y = end_y - from_y;
    if (turn == 270) *x = end_y - from_y, *max_x = end_y, *y = from_x, *max_y = end_x;
}

// More of them would only cost time: this is a picture from the network, and the monitor makes it larger again
void turn_fit(int *w, int *h)
{
    const int most_w = *h > *w ? 1080 : 1920, most_h = *h > *w ? 1920 : 1080;
    if (*w * most_h >= *h * most_w && *w > most_w) *h = *h * most_w / *w, *w = most_w;
    else if (*h > most_h) *w = *w * most_h / *h & ~1, *h = most_h;
}
