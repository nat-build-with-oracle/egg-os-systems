// A twin, made by hand, of the-oracle-voice/Flow/FlowCore.metal (flowCore) and of what FlowStack.swift puts under it, for a computer
// without Metal. The names and the order of the lines are those of the original. As the Mac app has it (VoiceBoxView.swift):
// warmth 1, core 0.68, so scale 0.68, reach 0.32, sharp 1; the window's colour is VoiceBoxView.ground.
// Different on purpose: the layer is as wide as the screen, not a square; and the glow, which is a little larger than its circle when it
// breathes, is not cut off at the circle's edge. Guessed: SwiftUI's gradient to .clear keeps its hue.
const TAU: f32 = 6.28318530718;
const RAD: f32 = 0.40;

struct Uniforms {
    time: f32, level: f32, peak: f32, bass: f32, res: vec2<f32>, voice: f32, flip: f32, box: f32, power: f32, rest: f32, breath: f32
};
@group(0) @binding(0) var<uniform> U: Uniforms;
@group(0) @binding(1) var spec_tex: texture_2d<f32>;
@group(0) @binding(2) var spec_samp: sampler;

@vertex fn vs_main(@builtin(vertex_index) vid: u32) -> @builtin(position) vec4<f32> {
    return vec4<f32>(f32(i32(vid & 1u) * 4 - 1), f32(i32(vid >> 1u) * 4 - 1), 0.0, 1.0);
}

fn sstep(e0: f32, e1: f32, x: f32) -> f32 {
    let t = clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// AudioAnalyzer.swift: 128 values, each the larger of two bins
fn spec(i: i32) -> f32 { return max(textureLoad(spec_tex, vec2<i32>(2 * i, 0), 0).r, textureLoad(spec_tex, vec2<i32>(2 * i + 1, 0), 0).r); }

fn specAt(count: i32, x: f32) -> f32 {
    let f = clamp(x, 0.003, 0.997) * f32(count - 1);
    let i = i32(floor(f));
    return mix(spec(i), spec(min(i + 1, count - 1)), f - f32(i));
}

fn flowCore(position: vec2<f32>, size: vec2<f32>, t: f32, level: f32, peakIn: f32, bass: f32, voice: f32, flip: f32, warmth: f32,
            scale: f32, reach: f32, sharp: f32, power: f32, count: i32) -> vec4<f32> {
    let frag = vec2<f32>(position.x, size.y - position.y);
    let uv = (frag - 0.5 * size) / (min(size.x, size.y) * max(scale, 0.05));
    let r = length(uv);

    let lv = clamp(level, 0.0, 1.0);
    let drive = max(lv, bass);
    let dc = drive / (0.6 + drive);

    let deep  = vec3<f32>(0.02, 0.05, 0.15);
    let ultra = vec3<f32>(0.08, 0.28, 0.68);
    let cyan  = vec3<f32>(0.32, 0.72, 1.0);
    let gold  = mix(vec3<f32>(0.62, 0.82, 1.0), vec3<f32>(1.0, 0.82, 0.26), clamp(warmth, 0.0, 1.0));

    var p = uv;
    let turb = 0.26 + 0.50 * voice + 0.12 * lv;
    for (var k = 0; k < 3; k++) {
        let fk = 2.2 + f32(k) * 2.3;
        p += turb * 0.14 * vec2<f32>(sin(fk * p.y + t * 0.55 + f32(k) * 1.7),
                                     cos(fk * p.x - t * 0.48 + f32(k) * 1.1));
    }
    let rw = length(p);
    let sang = atan2(p.y, p.x);

    let stroke = 0.5 + 0.5 * sin(rw * 30.0 - t * 1.1 + 5.0 * sin(sang * 2.0 + t * 0.2));
    let paint  = 0.5 + 0.5 * sin(p.x * 20.0 + 9.0 * p.y + t * 0.15);
    let tex = mix(stroke, paint, 0.4);

    var col = deep;
    col = mix(col, ultra, clamp(tex * 0.9 + 0.14, 0.0, 1.0));
    let crest = tex * tex * tex * tex;
    col += cyan * crest * (0.35 + 0.6 * lv);
    col += gold * sstep(0.78, 0.98, tex) * (0.22 + 0.7 * voice);

    let breath = 0.5 + 0.5 * sin(t * 0.6);
    let core = exp(-r * r * (26.0 - 10.0 * dc));
    col += mix(cyan, gold, 0.35 + 0.5 * dc) * core * (0.30 + 0.9 * dc);
    col += gold * exp(-r * r * 90.0) * (0.40 + 0.8 * dc);
    let rays = 0.5 + 0.5 * sin(sang * 6.0 + t * 0.3);
    col += gold * rays * exp(-r * r * 12.0) * (0.06 + 0.10 * breath + 0.20 * voice);

    let a0 = atan2(uv.y, uv.x);
    let aa = fract(a0 / TAU + 0.75);
    var mag = specAt(count, aa * aa);
    mag = mag * mag;
    let slot = fract((a0 / TAU) * 96.0);
    let pw = clamp(power, 0.0, 1.0);
    let barLen = reach * (1.0 + 0.55 * pw);
    let inner = RAD - mag * barLen; let outb = RAD + mag * barLen;
    let along = clamp(abs(r - RAD) / max(mag * barLen, 1e-4), 0.0, 1.0);
    let taper = mix(1.0, pow(1.0 - along, 0.9), clamp(sharp, 0.0, 1.0));
    let barMask = sstep(0.60 * taper + 0.002, 0.28 * taper, abs(slot - 0.5) * 2.0);
    let inA = step(inner, r) * step(r, RAD); let outA = step(RAD, r) * step(r, outb);
    let inbar = mix(inA, outA, flip) * barMask;
    let tipR = mix(inner, outb, flip);
    let barGate = 0.18 + 1.05 * voice + 0.9 * pw;
    var fbar = mix(gold, cyan, mag) * inbar * (0.40 + 0.8 * mag) * barGate;
    let dtip = (r - tipR) * 42.0;
    fbar += gold * exp(-dtip * dtip) * barMask * mag * barGate;
    let halo = sstep(1.0, 0.0, abs(slot - 0.5) * 2.0) * step(RAD, r) * step(r, outb) * (1.0 - along);
    fbar += gold * halo * mag * barGate * 0.35 * clamp(sharp, 0.0, 1.0);

    let hold = peakIn * peakIn;
    col += mix(vec3<f32>(1.0), gold, 0.5) * exp(-r * r * 5.0) * hold * 0.6;

    col *= 0.55 + 0.45 * sstep(RAD, 0.05, r);
    col = col / (1.0 + col);
    col = pow(col, vec3<f32>(0.85));

    let disc = 1.0 - sstep(RAD - 0.02, RAD + 0.08, r);
    var top = fbar / (1.0 + fbar);

    let breathR = RAD + 0.006 * sin(t * 1.3);
    let drim = (r - breathR) * 55.0;
    let ring = exp(-drim * drim);
    let flow = 0.70 + 0.30 * sin(a0 * 5.0 - t * 1.6) * (0.6 + 0.4 * sin(a0 * 2.0 + t * 0.7));
    let rimI = 0.40 + 0.10 * sin(t * 1.3) + 0.55 * voice;
    top += gold * ring * flow * rimI;
    let glint = pow(max(0.5 + 0.5 * sin(a0 - t * 0.9), 0.0), 8.0);
    top += vec3<f32>(1.0, 0.94, 0.65) * ring * glint * (0.5 + 0.6 * voice);

    if (pw > 0.001) {
        let up = 0.5 + 0.5 * uv.y / max(r, 1e-3);
        let n = 0.5 + 0.5 * sin(a0 * 7.0 + t * 9.0) * sin(a0 * 13.0 - t * 6.5 + 1.3);
        let n2 = 0.5 + 0.5 * sin(a0 * 23.0 - t * 14.0);
        let flameLen = (0.07 + 0.17 * n + 0.05 * n2) * (0.55 + 0.65 * up) * pw;
        let fr = (r - RAD) / max(flameLen, 1e-3);
        let flame = step(0.0, fr) * (1.0 - sstep(0.0, 1.0, fr));
        let hot = mix(vec3<f32>(1.0, 0.97, 0.75), vec3<f32>(1.0, 0.55, 0.12), clamp(fr, 0.0, 1.0));
        top += hot * flame * (0.9 + 0.5 * n2) * pw;
        top += vec3<f32>(1.0, 0.96, 0.7) * ring * 0.9 * pw;
        col += gold * 0.12 * pw;
        let burstR = RAD + 0.28 * pw;
        let db = (r - burstR) * 28.0;
        top += vec3<f32>(1.0, 0.92, 0.6) * exp(-db * db) * (1.0 - pw) * pw * 3.0;
    }

    let rgb = clamp(col * disc + top, vec3<f32>(0.0), vec3<f32>(1.0));
    let a = clamp(max(disc, max(top.r, max(top.g, top.b)) * 1.4), 0.0, 1.0);
    return vec4<f32>(rgb * a, a);
}

@fragment fn fs_main(@builtin(position) pos: vec4<f32>) -> @location(0) vec4<f32> {
    let gold = vec3<f32>(1.0, 0.82, 0.26);
    let core = 0.68; let warmth = 1.0; let reachScale = 1.0;
    var shown = vec3<f32>(0.035, 0.055, 0.09);
    let s = min(U.res.x, U.res.y);
    let point = s / 340.0;                                     // the porthole's frame on the Mac is 340 points wide
    let d = distance(pos.xy, 0.5 * U.res);
    let lv = min(max(max(U.level, U.voice * 0.4), 0.0), 1.0);
    let ph = fract(U.time * 0.45);
    // Circle().fill(RadialGradient([gold.opacity(0.08 + 0.32 * lv + 0.14 * breath), .clear], startRadius: s * 0.3 * core,
    //                              endRadius: s * (0.5 + 0.03 * breath)))
    let end = s * (0.5 + 0.03 * U.breath);
    let fade = 1.0 - clamp((d - s * 0.3 * core) / (end - s * 0.3 * core), 0.0, 1.0);
    shown = mix(shown, gold, (0.08 + 0.32 * lv + 0.14 * U.breath) * fade);
    // Circle().stroke(gold.opacity(resting ? 0 : (1 - ph) * (0.08 + 0.5 * lv)), lineWidth: 1 + 3 * lv * (1 - ph))
    //         .frame(s * (0.8 * core + (1 - 0.8 * core) * ph))
    let line = (1.0 + 3.0 * lv * (1.0 - ph)) * point;
    let radius = 0.5 * s * (0.8 * core + (1.0 - 0.8 * core) * ph);
    let cover = clamp(0.5 * line + 0.5 - abs(d - radius), 0.0, 1.0);
    shown = mix(shown, gold, (1.0 - U.rest) * (1.0 - ph) * (0.08 + 0.5 * lv) * cover);
    var reach = 0.20; var sharp = 0.0;
    if (core < 1.0) { reach = 0.32 * reachScale; sharp = 1.0; }
    let layer = flowCore(pos.xy, U.res, U.time, U.level, U.peak, U.bass, U.voice, U.flip, warmth, core, reach, sharp, U.power, 128);
    return vec4<f32>(layer.rgb + shown * (1.0 - layer.a), 1.0);
}
