// The Flow orb as a shader again: the porthole of flowengine-wgpu/src/shader.wgsl (Soul Brews Studio), after our plain C of it,
// ../../../bare-metal/flow-os-pi/test/flow-exact.h with box 0. Each number here has its place there.
// Written for the VC4 of a Pi 3: no angle where a product of coordinates does it (its sine and arcus cost many steps each), and no loop. What depends only on the time, and the
// swirl, which bends slowly from place to place, is worked out at the corners of a grid (shader.h) and drawn out between them.
precision highp float;
uniform float time, level, peak, bass, voice;                  // struct flow_look of Flow OS
uniform float power, smaller, reach;                           // the flames, only with FLAMES; 0.2: a fifth smaller, so there is room for them; how long a bar may be, 0.20 or less
uniform sampler2D spectrum;                                    // 256 by 1
uniform vec2 size;
varying vec2 u, p, slow, ray, five, two, one;                  // the place, the place in the swirl; the others are the same for all pixels
#if defined(VERTEX) && !defined(SKY)
varying vec2 at_sky;
#endif
varying vec4 same;                                             // two angles of the waves, breath, sway of the rim

const vec3 deep = vec3(0.02, 0.05, 0.15), ultra = vec3(0.08, 0.28, 0.68), cyan = vec3(0.32, 0.72, 1.0), gold = vec3(1.0, 0.82, 0.26);
const float rad = 0.40;

vec2 twice(vec2 a) { return vec2(a.x * a.x - a.y * a.y, 2.0 * a.x * a.y); }                // cosine and sine of the double angle
vec2 sum(vec2 a, vec2 b) { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }     // of two angles together

#ifdef VERTEX
attribute vec3 at;
vec2 both(float a) { return sin(vec2(a, a + 1.5708)); }
void main()
{
    float t = time, push = 0.14 * (0.26 + 0.50 * voice + 0.12 * level);
    u = p = 0.5 * at.xy * size / (min(size.x, size.y) * (1.0 - smaller));
    p += push * sin(vec2(2.2 * p.y + t * 0.55, 2.2 * p.x - t * 0.48 + 1.5708));
    p += push * sin(vec2(4.5 * p.y + t * 0.55 + 1.7, 4.5 * p.x - t * 0.48 + 2.6708));
    p += push * sin(vec2(6.8 * p.y + t * 0.55 + 3.4, 6.8 * p.x - t * 0.48 + 3.7708));
    slow = both(t * 0.2), ray = both(t * 0.3), five = both(t * 1.6), two = both(t * 0.7), one = both(t * 0.9);
    same = vec4(mod(t * 1.1, 6.2831853), mod(t * 0.15, 6.2831853), 0.5 + 0.5 * sin(t * 0.6), sin(t * 1.3));
#ifndef SKY
    at_sky = 0.5 + 0.5 * at.xy;
#endif
    gl_Position = vec4(at, 1.0);
}
#else
// All that is soft: the swirl, the star, its rays
vec3 soft()
{
    float rr = dot(u, u), r = sqrt(rr);
    float drive = max(level, bass), dc = drive / (0.6 + drive);
    float disc = 1.0 - smoothstep(rad - 0.02, rad + 0.08, r);

    // the sky: a field that swirls, and brush strokes that follow it
    float rw = length(p);
    vec2 a1 = p / max(rw, 1e-4), a2 = twice(a1), a6 = sum(twice(a2), a2);
    vec2 waves = sin(vec2(rw * 30.0 - same.x + 5.0 * (a2.y * slow.y + a2.x * slow.x), p.x * 20.0 + 9.0 * p.y + same.y));
    float tex = 0.5 + 0.3 * waves.x + 0.2 * waves.y, body = clamp(tex * 0.9 + 0.14, 0.0, 1.0), crest = tex * tex;
    crest *= crest;

    // the star and its rays
    vec3 glow = exp2(-1.4427 * rr * vec3(26.0 - 10.0 * dc, 90.0, 12.0));
    float breath = same.z, rays = (0.5 + 0.5 * (a6.y * ray.y + a6.x * ray.x)) * glow.z * (0.06 + 0.10 * breath + 0.20 * voice);
    vec3 col = mix(deep, ultra, body) + cyan * crest * (0.35 + 0.6 * level) + gold * smoothstep(0.78, 0.98, tex) * (0.22 + 0.7 * voice);
    col += mix(cyan, gold, 0.35 + 0.5 * dc) * glow.x * (0.30 + 0.9 * dc) + gold * (glow.y * (0.40 + 0.8 * dc) + rays);
    col += mix(vec3(1.0), gold, 0.5) * exp2(-1.4427 * 5.0 * rr) * peak * peak * 0.6;                    // the flush after a loud moment
    col *= 0.55 + 0.45 * (1.0 - smoothstep(0.05, rad, r));
    col = pow(col / (1.0 + col), vec3(0.85));
#ifdef FLAMES
    col += gold * 0.12 * power;
#endif
    col *= mix(0.15, 1.0, disc);
    return col;
}
#ifdef SKY
// First pass, into a smaller picture. The orb on the cores works this part out for every eighth pixel only
void main() { gl_FragColor = vec4(soft(), 1.0); }
#else
// Second pass: the soft part out of its picture, and what has edges
uniform sampler2D sky, tongues;                                // tongues: 1024 angles, how far a flame reaches (of 0.36) and how strong it is (of 1.4). shader.h
varying vec2 at_sky;
void main()
{
    float r = length(u);
    vec3 top = vec3(0.0);
    // the rim, and the bars that stand on it. Far from it there is nothing of them
#ifdef FLAMES
    float most = reach * (1.0 + 0.55 * power);
#else
    float most = reach;
#endif
    if (abs(r - (rad - 0.5 * most)) < 0.5 * most + 0.06) {
        float a0 = atan(u.y, u.x) / 6.2831853;
        vec2 e1 = u / r, e2 = twice(e1), e5 = sum(twice(e2), e1);
        float place = fract(a0 + 0.75), mag = texture2D(spectrum, vec2(clamp(place * place, 0.003, 0.997), 0.5)).r;
        mag *= mag;
        float off = abs(fract(a0 * 96.0) - 0.5) * 2.0, inner = rad - mag * most, gate = 0.18 + 1.05 * voice;
#ifdef FLAMES
        gate += 0.9 * power;
#endif
        float mask = 1.0 - smoothstep(0.28, 0.60, off), bar = step(inner, r) * step(r, rad) * mask, tip = (r - inner) * 42.0;
        float edge = (r - (rad + 0.006 * same.w)) * 55.0, ring = exp2(-1.4427 * edge * edge);
        float flowing = 0.70 + 0.30 * (e5.y * five.y - e5.x * five.x) * (0.6 + 0.4 * (e2.y * two.y + e2.x * two.x));
        float shine = 0.5 + 0.5 * (e1.y * one.y - e1.x * one.x);
        shine *= shine, shine *= shine, shine *= shine;
        vec3 bars = (mix(gold, cyan, mag) * bar * (0.40 + 0.8 * mag) + gold * exp2(-1.4427 * tip * tip) * mask * mag) * gate;
        top = bars / (1.0 + bars) + (gold * flowing * (0.40 + 0.10 * same.w + 0.55 * voice) + vec3(1.0, 0.94, 0.65) * shine * (0.5 + 0.6 * voice)) * ring;
#ifdef FLAMES
        top += vec3(1.0, 0.96, 0.7) * ring * 0.9 * power;       // the rim burns
#endif
    }
#ifdef FLAMES
    // flames lick out past the rim; a ring of light bursts out as they rise (RISING: only then)
    if (r > rad && r < rad + 0.36 * power) {
        vec2 lick = texture2D(tongues, vec2(atan(u.y, u.x) / 6.2831853, 0.5)).ra;
        float fr = (r - rad) / max(lick.x * 0.36 * power, 1e-3), flame = (1.0 - smoothstep(0.0, 1.0, fr)) * lick.y * 1.4 * power;
        top += mix(vec3(1.0, 0.97, 0.75), vec3(1.0, 0.55, 0.12), min(fr, 1.0)) * flame;
    }
#ifdef RISING
    float db = (r - (rad + 0.28 * power)) * 28.0;
    top += vec3(1.0, 0.92, 0.6) * exp2(-1.4427 * db * db) * (1.0 - power) * power * 3.0;
#endif
#endif
    // in the middle of the swirl the direction turns within a few pixels: there the small picture is not enough
    vec3 under;
    if (dot(p, p) < 0.15 * 0.15) under = soft(); else under = texture2D(sky, at_sky).rgb;
    vec3 all = clamp(under + top, 0.0, 1.0);
#ifdef GREY
    all = vec3(dot(all, vec3(0.1504, 0.2930, 0.0566)));       // the microphones are off: grey, and darker, as hat/orb.c of claw-linux
#endif
    gl_FragColor = vec4(all, 1.0);
}
#endif
#endif
