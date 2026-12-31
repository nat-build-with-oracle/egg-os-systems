// How the orb moves (Nat at the real board, 29 December 2026): a sound that hits is no jolt, and what has risen sinks slowly and softly. Each line, and
// the light and the swirl inside, hang on a spring that does not swing past its aim. It keeps its speed when the aim changes, so nothing has a corner.
// The numbers come from flow.txt or the shell command "feel": rise and fall in ms until nine tenths of the way are done.
#pragma once
#include <math.h>

struct spring { float at, speed; };
struct calm { struct spring line[256], light[4]; };            // all 0 at the start

struct pull { float hard, rest, dt; };                         // the same for all of a picture: one exponential function is enough
static inline struct pull pulls(float ms, float dt)
{
    const float hard = 3.89f / (ms / 1000);                    // (1 + 3.89) * exp(-3.89) = 0.1
    return (struct pull){ hard, expf(-hard * dt), dt };
}

// The formula is exact, so 30 pictures a second move as 60 do
static inline float spring_to(struct spring *s, float aim, const struct pull *up, const struct pull *down)
{
    const struct pull *p = aim > s->at ? up : down;
    const float far = s->at - aim, push = s->speed + p->hard * far;
    s->at = aim + (far + push * p->dt) * p->rest;
    s->speed = (s->speed - p->hard * push * p->dt) * p->rest;
    return s->at;
}

// spectrum: 256 lines from 0 to 255, light: four numbers from 0 to 1, both changed in place. dt: s since the last time
static inline void calm_moves(struct calm *c, unsigned char *spectrum, float *const light[4], float dt, int rise, int fall)
{
    if (!(dt > 0)) dt = 0;
    const struct pull up = pulls((float)rise, dt), down = pulls((float)fall, dt);
    for (int i = 0; i < 256; i++) {                            // flow.c draws a line as long as the square
        const float aim = (float)(spectrum[i] * spectrum[i]) / (255 * 255), at = spring_to(&c->line[i], aim, &up, &down);
        spectrum[i] = (unsigned char)(255 * sqrtf(at < 0 ? 0 : at > 1 ? 1 : at) + 0.5f);
    }
    for (int i = 0; i < 4; i++) {
        const float at = spring_to(&c->light[i], *light[i], &up, &down);
        *light[i] = at < 0 ? 0 : at > 1 ? 1 : at;
    }
}
