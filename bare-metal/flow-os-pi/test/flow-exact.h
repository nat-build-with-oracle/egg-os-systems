// The picture as the two originals define it, one pixel at a time, as slow as it gets: what flow.c is measured against.
// box 0: flowengine-wgpu/src/shader.wgsl. box 1: FlowCore.metal as FlowStack.swift uses it on the Mac (core 0.68, so reach 0.32 and
// sharp 1), on the colour of its window. Between them each number is mixed. Line by line after the originals, so read it beside them.
#ifndef FLOW_EXACT_H
#define FLOW_EXACT_H

#include "../src/core/flow.h"
#include <math.h>

static float fe_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static float fe_mix(float a, float b, float f) { return a + (b - a) * f; }
static float fe_max(float a, float b) { return a > b ? a : b; }
static float fe_fract(float x) { return x - floorf(x); }
static float fe_step(float edge, float x) { return x >= edge ? 1.0f : 0.0f; }
static float fe_smooth(float e0, float e1, float x)
{
    float t = fe_clamp((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

// flowengine: a texture of 256 bytes, linear filter. The app: 128 values, each the larger of two neighbours, read as an array.
static float fe_spectrum(const unsigned char *s, float x, float box)
{
    float at = fe_clamp(x, 0.003f, 0.997f) * 256 - 0.5f;
    int i = (int)floorf(at);
    float f = at - (float)i;
    float a = s[i < 0 ? 0 : i], b = s[i + 1 > 255 ? 255 : i + 1];
    float engine = fe_mix(a, b, f) / 255;

    at = fe_clamp(x, 0.003f, 0.997f) * 127;
    i = (int)floorf(at);
    f = at - (float)i;
    int j = i + 1 > 127 ? 127 : i + 1;
    a = s[2 * i] > s[2 * i + 1] ? s[2 * i] : s[2 * i + 1];
    b = s[2 * j] > s[2 * j + 1] ? s[2 * j] : s[2 * j + 1];
    return fe_mix(engine, fe_mix(a, b, f) / 255, box);
}

static void flow_exact(const struct flow_look *k, int width, int height, int px, int py, float out[3])
{
    static const float tau = 6.28318530718f, rad = 0.40f;
    static const float deep[3] = { 0.02f, 0.05f, 0.15f }, ultra[3] = { 0.08f, 0.28f, 0.68f };
    static const float cyan[3] = { 0.32f, 0.72f, 1.0f }, gold[3] = { 1.0f, 0.82f, 0.26f };
    static const float ground[3] = { 0.035f, 0.055f, 0.09f };
    float t = k->time, voice = k->voice, box = k->box, flip = k->flip, pw = fe_clamp(k->power, 0, 1);
    float scale = fe_mix(1, 0.68f, box), reach = fe_mix(0.20f, 0.32f, box), sharp = box;
    float side = (float)(width < height ? width : height);
    float ux = ((float)px + 0.5f - 0.5f * (float)width) / (side * scale);
    float uy = (0.5f * (float)height - ((float)py + 0.5f)) / (side * scale);
    float r = sqrtf(ux * ux + uy * uy);
    float lv = fe_clamp(k->level, 0, 1), drive = fe_max(lv, k->bass), dc = drive / (0.6f + drive);
    float col[3], fbar[3], top[3];

    // the sky: a field that swirls, and brush strokes that follow it
    float x = ux, y = uy, turb = 0.26f + 0.50f * voice + 0.12f * lv;
    for (int i = 0; i < 3; i++) {
        float n = (float)i, fk = 2.2f + n * 2.3f;
        float dx = sinf(fk * y + t * 0.55f + n * 1.7f), dy = cosf(fk * x - t * 0.48f + n * 1.1f);
        x += turb * 0.14f * dx;
        y += turb * 0.14f * dy;
    }
    float rw = sqrtf(x * x + y * y), sang = atan2f(y, x);
    float stroke = 0.5f + 0.5f * sinf(rw * 30 - t * 1.1f + 5 * sinf(sang * 2 + t * 0.2f));
    float paint = 0.5f + 0.5f * sinf(x * 20 + 9 * y + t * 0.15f);
    float tex = fe_mix(stroke, paint, 0.4f), body = fe_clamp(tex * 0.9f + 0.14f, 0, 1), crest = tex * tex * tex * tex;

    // the star, its rays, and the flush after a loud moment
    float breath = 0.5f + 0.5f * sinf(t * 0.6f), core = expf(-r * r * (26 - 10 * dc)), spot = expf(-r * r * 90);
    float rays = (0.5f + 0.5f * sinf(sang * 6 + t * 0.3f)) * expf(-r * r * 12) * (0.06f + 0.10f * breath + 0.20f * voice);
    float bloom = expf(-r * r * 5) * k->peak * k->peak * 0.6f;

    // the ring of bars; each value of the spectrum has its own angle
    float a0 = atan2f(uy, ux), aa = fe_fract(a0 / tau + 0.75f), mag = fe_spectrum(k->spectrum, aa * aa, box);
    mag *= mag;
    float off = fabsf(fe_fract(a0 / tau * 96) - 0.5f) * 2, length = reach * (1 + 0.55f * pw);
    float inner = rad - mag * length, outer = rad + mag * length;
    float along = fe_clamp(fabsf(r - rad) / fe_max(mag * length, 1e-4f), 0, 1);
    float taper = fe_mix(1, powf(1 - along, 0.9f), sharp);
    float mask = fe_smooth(0.60f * taper + 0.002f * sharp, 0.28f * taper, off);
    float in = fe_step(inner, r) * fe_step(r, rad), over = fe_step(rad, r) * fe_step(r, outer);
    float bar = fe_mix(in, over, flip) * mask, gate = 0.18f + 1.05f * voice + 0.9f * pw;
    float dtip = (r - fe_mix(inner, outer, flip)) * 42, tip = expf(-dtip * dtip) * mask * mag * gate;
    float halo = fe_smooth(1, 0, off) * over * (1 - along) * mag * gate * 0.35f * sharp;

    float shade = 0.55f + 0.45f * fe_smooth(rad, 0.05f, r), disc = 1 - fe_smooth(rad - 0.02f, rad + 0.08f, r);
    float drim = (r - (rad + 0.006f * sinf(t * 1.3f))) * 55, ring = expf(-drim * drim);
    float flowing = 0.70f + 0.30f * sinf(a0 * 5 - t * 1.6f) * (0.6f + 0.4f * sinf(a0 * 2 + t * 0.7f));
    float rim = ring * flowing * (0.40f + 0.10f * sinf(t * 1.3f) + 0.55f * voice);
    float glint = ring * powf(fe_max(0.5f + 0.5f * sinf(a0 - t * 0.9f), 0), 8) * (0.5f + 0.6f * voice);

    for (int c = 0; c < 3; c++) {
        static const float white_gold[3] = { 1.0f, 0.94f, 0.65f };
        col[c] = fe_mix(deep[c], ultra[c], body) + cyan[c] * crest * (0.35f + 0.6f * lv);
        col[c] += gold[c] * fe_smooth(0.78f, 0.98f, tex) * (0.22f + 0.7f * voice);
        col[c] += fe_mix(cyan[c], gold[c], 0.35f + 0.5f * dc) * core * (0.30f + 0.9f * dc) + gold[c] * spot * (0.40f + 0.8f * dc);
        col[c] += gold[c] * rays + fe_mix(1, gold[c], 0.5f) * bloom;
        col[c] *= shade;
        col[c] = powf(col[c] / (1 + col[c]), 0.85f);
        fbar[c] = fe_mix(gold[c], cyan[c], mag) * bar * (0.40f + 0.8f * mag) * gate + gold[c] * (tip + halo);
        top[c] = fbar[c] / (1 + fbar[c]) + gold[c] * rim + white_gold[c] * glint;
    }

    // held: flames lick out past the rim, which burns; a ring of light bursts out as it powers up
    if (pw > 0.001f) {
        static const float hot[3] = { 1.0f, 0.97f, 0.75f }, ember[3] = { 1.0f, 0.55f, 0.12f };
        static const float burn[3] = { 1.0f, 0.96f, 0.7f }, burst[3] = { 1.0f, 0.92f, 0.6f };
        float up = 0.5f + 0.5f * uy / fe_max(r, 1e-3f);
        float n = 0.5f + 0.5f * sinf(a0 * 7 + t * 9) * sinf(a0 * 13 - t * 6.5f + 1.3f), n2 = 0.5f + 0.5f * sinf(a0 * 23 - t * 14);
        float fr = (r - rad) / fe_max((0.07f + 0.17f * n + 0.05f * n2) * (0.55f + 0.65f * up) * pw, 1e-3f);
        float flame = fe_step(0, fr) * (1 - fe_smooth(0, 1, fr)) * (0.9f + 0.5f * n2) * pw;
        float db = (r - (rad + 0.28f * pw)) * 28, shock = expf(-db * db) * (1 - pw) * pw * 3;
        for (int c = 0; c < 3; c++) {
            col[c] += gold[c] * 0.12f * pw;
            top[c] += fe_mix(hot[c], ember[c], fe_clamp(fr, 0, 1)) * flame + burn[c] * ring * 0.9f * pw + burst[c] * shock;
        }
    }

    // around the voice box: a gold aura, and a ripple that leaves the rim; the porthole lies over both
    float swell = fe_clamp(fe_max(k->level, voice * 0.4f), 0, 1), phase = fe_fract(t * 0.45f), far = r * scale;
    float air = fe_clamp(k->breath, 0, 1), end = 0.5f + 0.03f * air;
    float aura = (0.08f + 0.32f * swell + 0.14f * air) * fe_clamp((end - far) / (end - 0.3f * scale), 0, 1);
    float line = (1 + 3 * swell * (1 - phase)) * side / 340, away = fabsf(far - 0.5f * fe_mix(0.8f * scale, 1, phase)) * side;
    float ripple = (1 - fe_clamp(k->rest, 0, 1)) * (1 - phase) * (0.08f + 0.5f * swell) * fe_clamp(0.5f * line + 0.5f - away, 0, 1);
    float solid = fe_clamp(fe_max(disc, fe_max(top[0], fe_max(top[1], top[2])) * 1.4f), 0, 1);
    for (int c = 0; c < 3; c++) {
        float engine = fe_clamp(col[c] * fe_mix(0.15f, 1, disc) + top[c], 0, 1);
        float under = fe_mix(fe_mix(ground[c], gold[c], aura), gold[c], ripple);
        float app = fe_mix(under, fe_clamp(col[c] * disc + top[c], 0, 1), solid);
        out[c] = fe_mix(engine, app, box);
    }
}

static uint32_t flow_exact_colour(const struct flow_look *k, int width, int height, int px, int py)
{
    float c[3];
    flow_exact(k, width, height, px, py, c);
    return (uint32_t)(c[0] * 255 + 0.5f) << 16 | (uint32_t)(c[1] * 255 + 0.5f) << 8 | (uint32_t)(c[2] * 255 + 0.5f);
}
#endif
