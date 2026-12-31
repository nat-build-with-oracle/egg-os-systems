// How often the large orb is drawn. 60 pictures a second keep three cores busy for nine tenths of the time: 74 degrees on the real board, with nobody in
// the room (29 December 2026). So after a minute in which nothing happens there are 30, and 60 again with the next picture as soon as something does.
// A Pi that is too hot stays at 30 whatever happens, until it has cooled down.
#pragma once

enum { REST_AFTER = 60, REST_HOT = 80, REST_COOL = 75 };       // s; more degrees than that; and fewer than that
struct idle { float still; bool hot; };                        // all 0 at the start

// dt: s since the last picture. happens: somebody speaks, a key, the mouse, the button, an order, an answer. degrees: 0 if nobody knows.
// -> every other picture is enough
static inline bool rest_now(struct idle *r, float dt, bool happens, int degrees)
{
    r->still = happens ? 0 : r->still < REST_AFTER ? r->still + dt : r->still;
    if (degrees > REST_HOT) r->hot = true;
    else if (degrees && degrees < REST_COOL) r->hot = false;
    return r->hot || r->still >= REST_AFTER;
}
