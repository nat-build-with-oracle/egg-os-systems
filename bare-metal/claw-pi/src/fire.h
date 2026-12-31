// The flames of Flow OS around the orb while an order is on its way ("power", as with Ctrl held). They hang on what the order does, not on any sound.
// Then all of them: with less flow.c draws a bright circle around the orb, the burst, which also takes time, and that is only for the moment in which they rise or fall.
#pragma once

struct fire { float there; };                                  // 0 to 1

static inline float fire_moves(struct fire *f, bool burns, float dt)                   // -> how much of the flames, 0 to 1
{
    f->there += burns ? dt / 1.2f : -dt / 1.6f;
    f->there = f->there < 0 ? 0 : f->there > 1 ? 1 : f->there;
    return f->there * f->there * (3 - 2 * f->there);
}
