// The Flow orb of flow-os-pi/src/core/flow.c for the 3D part of a Pi 3, with the bars of claw-pi (patches/bars.patch). One rectangle for the whole picture, no grid.
// Three programs: with SKY the soft part, half as wide and high; without it all the rest over that, and with FLAMES the flames, too.
// What is the same for all pixels comes from the processor: the uniforms are struct orb3d_values, and orb3d_values() in src/orb3d.c fills them. After a change here: shader/make.sh
precision highp float;
uniform vec4 view;                 // place = pixel * xy + zw
uniform vec3 across, down; uniform float push;      // phases of the three swirls
uniform vec2 slow, ray, same;
uniform vec3 fall, c_crest, c_spark, c_glow, c_flush, c_add; uniform float c_spot, f_rays;
uniform vec2 five, two, one; uniform vec3 c_rim, c_shine; uniform vec4 bar4; uniform float soft_from, soft_by, colour;
uniform vec4 fire;                 // power, 1 / (.36 power), .4 + .28 power, 1.4 power. bar4: length, brightness, rim, the ring of light when flames begin
uniform sampler2D sky, tongues, spectrum;           // spectrum: 96 bars, one value each, turned by half
uniform vec4 texel;                 // the same for the sky picture. The half pixel is in zw: the chip counts whole ones
const vec3 deep = vec3(0.02, 0.05, 0.15), ultra = vec3(0.08, 0.28, 0.68), cyan = vec3(0.32, 0.72, 1.0), gold = vec3(1.0, 0.82, 0.26);
const float rad = 0.40;
vec2 twice(vec2 a) { return vec2(a.x * a.x - a.y * a.y, 2.0 * a.x * a.y); }
vec2 sum(vec2 a, vec2 b) { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
vec4 soft(vec2 u)
{
    vec2 p = u;
    p += push * sin(2.2 * p.yx + vec2(across.x, down.x));
    p += push * sin(4.5 * p.yx + vec2(across.y, down.y));
    p += push * sin(6.8 * p.yx + vec2(across.z, down.z));
    float rr = dot(u, u), r = sqrt(rr), rw = length(p);
    float disc = 1.0 - smoothstep(rad - 0.02, rad + 0.08, r);
    vec2 a1 = p / max(rw, 1e-4), a2 = twice(a1), a6 = sum(twice(a2), a2);
    vec2 waves = sin(vec2(rw * 30.0 - same.x + 5.0 * (a2.y * slow.y + a2.x * slow.x), p.x * 20.0 + 9.0 * p.y + same.y));
    float tex = 0.5 + 0.3 * waves.x + 0.2 * waves.y, body = clamp(tex * 0.9 + 0.14, 0.0, 1.0), crest = tex * tex;
    crest *= crest;
    vec3 glow = exp2(rr * fall);
    float rays = (0.5 + 0.5 * (a6.y * ray.y + a6.x * ray.x)) * glow.z * f_rays;
    vec3 col = mix(deep, ultra, body) + c_crest * crest + c_spark * smoothstep(0.78, 0.98, tex);
    col += c_glow * glow.x + gold * (glow.y * c_spot + rays);
    col += c_flush * exp2(-7.2135 * rr);
    col *= 0.55 + 0.45 * (1.0 - smoothstep(0.05, rad, r));
    col = pow(col / (1.0 + col), vec3(0.85)) + c_add;
    return vec4(col * mix(0.15, 1.0, disc), clamp(rw * 4.0, 0.0, 1.0));
}
#ifdef SKY
void main() { gl_FragColor = soft(gl_FragCoord.xy * view.xy + view.zw); }
#else
void main()
{
    vec4 under = texture2D(sky, gl_FragCoord.xy * texel.xy + texel.zw);
    vec2 u = gl_FragCoord.xy * view.xy + view.zw;
    float r = length(u);
    vec3 top = vec3(0.0);
    if (r > rad - bar4.x - 0.06) {
        float a0 = atan(u.y, u.x) / 6.2831853;
        if (r < rad + 0.06) {
        vec2 e1 = u / r, e2 = twice(e1), e5 = sum(twice(e2), e1);
        float mag = texture2D(spectrum, vec2(a0 + 0.5, 0.5)).r;
        mag *= mag;
        float off = abs(fract(a0 * 96.0) - 0.5) * 2.0, inner = rad - mag * bar4.x;
        float m = clamp(off * soft_by + soft_from, 0.0, 1.0), mask = m * m * (3.0 - 2.0 * m), bar = step(inner, r) * step(r, rad) * mask, tip = (r - inner) * 84.0;
        float edge = r * 55.0 - bar4.z, ring = exp2(-1.4427 * edge * edge);
        float flowing = 0.70 + 0.30 * (e5.y * five.y - e5.x * five.x) * (0.6 + 0.4 * (e2.y * two.y + e2.x * two.x));
        float shine = 0.5 + 0.5 * (e1.y * one.y - e1.x * one.x);
        shine *= shine, shine *= shine, shine *= shine;
        vec3 bars = (mix(gold, cyan, mag) * bar * (0.40 + 0.8 * mag) + gold * exp2(-1.4427 * tip * tip) * mask * mag) * bar4.y;
        top = bars / (1.0 + bars) + (c_rim * flowing + c_shine * shine) * ring;
#ifdef FLAMES
        top += vec3(0.9, 0.864, 0.63) * ring * fire.x;
#endif
        }
#ifdef FLAMES
        if (r > rad) {
        vec2 lick = texture2D(tongues, vec2(a0, 0.5)).ra;
        float fr = (r - rad) * fire.y / max(lick.x, 0.004), f = min(fr, 1.0), flame = (1.0 - f * f * (3.0 - 2.0 * f)) * lick.y * fire.w;
        top += mix(vec3(1.0, 0.97, 0.75), vec3(1.0, 0.55, 0.12), f) * flame;
        }
        float db = (r - fire.z) * 28.0;
        top += vec3(1.0, 0.92, 0.6) * exp2(-1.4427 * db * db) * bar4.w;
#endif
    }
    if (under.a < 0.6) under = soft(u);                // in the middle of the swirl the small picture is too coarse
    vec3 all = clamp(under.rgb + top, 0.0, 1.0);
    all = mix(vec3(dot(all, vec3(0.2109375, 0.40625, 0.0703125))), all, colour);
    gl_FragColor = vec4(all, 1.0);
}
#endif
