// Runs the words of a fragment program of the VideoCore IV, 16 pixels at a time, and holds them against the rules of Broadcom's guide (VideoCoreIV-AG100-R, p. 26-38)
// and of Mesa's vc4_qpu_validate.c. It knows no time. What our programs do not use is not here, and says so. vc4.h includes this and has the memory
#ifndef QPU_H
#define QPU_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef union { float f; uint32_t u; int32_t i; } V;
struct prog { uint64_t code[1024]; int n; uint32_t numbers; int varyings; };       // numbers: the address of its stream, as the chip sees it
static bool rough;                                             // 1/x, 1/sqrt, 2^x and log2 with 12 bits only: the guide does not say how exact the chip is
static uint64_t ran[2], batches[2];                            // words executed in each pass, and for how many times 16 pixels
static unsigned char seen[2][1024]; static int pass;           // which words were executed, in which pass

// from vc4.h
_Noreturn static void wrong(const char *form, ...) __attribute__((format(printf, 1, 2)));
static uint32_t number_at(uint32_t at);
static void texel_at(uint32_t p0, uint32_t p1, float s, float t, V *out);

_Noreturn static void bad(const char *what, int pc) { wrong("instruction %d: %s", pc, what); }
static float sfu(int which, float x)
{
    float y = which == 52 ? 1 / x : which == 53 ? 1 / sqrtf(x) : which == 54 ? exp2f(x) : log2f(x);
    if (rough && isfinite(y) && y != 0) { int e; const float m = frexpf(y, &e); y = ldexpf(floorf(m * 4096) / 4096, e); }
    return y;
}
static uint32_t to8(float f) { return !(f > 0) ? 0 : f >= 1 ? 255 : (uint32_t)(f * 255 + .5f); }
static uint32_t each8(int op, uint32_t a, uint32_t b)          // table 13
{
    uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) {
        const int x = a >> s & 255, y = b >> s & 255, r = op == 3 ? (x * y + 127) / 255 : op == 4 ? (x < y ? x : y) : op == 5 ? (x > y ? x : y) : op == 6 ? (x + y > 255 ? 255 : x + y) : x > y ? x - y : 0;
        o |= (uint32_t)r << s;
    }
    return o;
}
#define EACH for (int e = 0; e < 16; e++)

// vary[k][e]: a varying at a pixel. at_x, at_y: whole pixels. out: what goes into the tile
static void run(const struct prog *p, const int at_x[16], const int at_y[16], const float vary[][16], uint32_t out[16])
{
    V A[32][16], B[32][16], r[6][16], late[16], ts[16], tt[16], fifo[4][16];
    memset(A, 0, sizeof A), memset(B, 0, sizeof B), memset(r, 0, sizeof r), memset(late, 0, sizeof late), memset(ts, 0, sizeof ts), memset(tt, 0, sizeof tt), memset(fifo, 0, sizeof fifo);
    EACH A[15][e].f = 1;                                       // W, p. 51
    bool Z[16] = { 0 }, N[16] = { 0 }, wrote = false;
    int pc = 0, ready = 0, varied = 0, end = -1, jump = 0, jumping = 0, looking = 0, lastA = -1, lastB = -1, steps = 0, texels = 0, words = 0;
    uint32_t next = p->numbers, texture[2] = { 0 };
    batches[pass]++;
    for (;;) {
        if (pc < 0 || pc >= p->n) bad("the program counter is outside", pc);
        if (++steps > 5000) bad("no end", pc);
        const uint64_t w = p->code[pc]; const uint32_t h = (uint32_t)(w >> 32), l = (uint32_t)w;
        const int sig = h >> 28, unpack = h >> 25 & 7, pm = h >> 24 & 1, pack = h >> 20 & 15, cond[2] = { h >> 17 & 7, h >> 14 & 7 }, sf = h >> 13 & 1, ws = h >> 12 & 1, to_reg[2] = { h >> 6 & 63, h & 63 };
        const bool tail = end >= 0 || sig == 3;                // the last three
        int nowA = -1, nowB = -1, near = 0;                    // near: things that share one way out (last rule of p. 37)
        ran[pass]++, seen[pass][pc] = 1;
        if (sig == 15) {                                       // p. 34
            if ((h >> 18 & 3) != 2 || to_reg[0] != 39 || to_reg[1] != 39) bad("a branch of a kind that is not here", pc);
            if (jumping || tail) bad("a branch beside a branch or the end", pc);
            if (l & 7) bad("a branch into the middle of a word", pc);
            const int c = h >> 20 & 15; bool all = true, any = false;
            if (c > 7 && c != 15) bad("a branch on C", pc);
            EACH { const bool x = c == 15 || ((c & 4 ? N[e] : Z[e]) != (c & 1)); all &= x, any |= x; }
            if (c == 15 || c & 2 ? any : all) jump = pc + 4 + (int32_t)l / 8, jumping = 4;
        } else {
            V av[16], bv[16], did[2][16]; const int op = l >> 24 & 31, opm = l >> 29;
            if (sig == 14) { if (unpack) bad("a load for each element", pc); EACH did[0][e].u = did[1][e].u = l; }
            else {
                const int ra = l >> 18 & 63, rb = sig == 13 ? 39 : (int)(l >> 12 & 63), small = l >> 12 & 63, m[4] = { l >> 9 & 7, l >> 6 & 7, l >> 3 & 7, l & 7 };
                if ((ra < 32 && ra == lastA) || (rb < 32 && rb == lastB)) bad("reads a register that was just written", pc);
                if (tail && (ra == 14 || rb == 14 || ra == 32 || rb == 32 || ra == 35 || rb == 35)) bad("the last three may not read this", pc);
                V u = { 0 }; const float *from = NULL;
                if (ra == 32 || rb == 32) { if (steps < ready) bad("a number too soon after its address", pc); u.u = number_at(next), next += 4; }
                if (ra == 35 || rb == 35) { if (ra == rb) bad("two varyings", pc); if (varied >= p->varyings) bad("a varying that is not there", pc); from = vary[varied++]; }
                if (sig == 13 && small >= 48) bad("a rotation", pc);
                EACH {
                    if (ra < 32) av[e] = A[ra][e]; else if (ra == 32) av[e] = u; else if (ra == 35) av[e].f = from[e] - from[0]; else if (ra == 41) av[e].i = at_x[e]; else if (ra == 39) av[e].u = 0; else bad("reads this from A", pc);
                    if (sig == 13) { if (small < 16) bv[e].i = small; else if (small < 32) bv[e].i = small - 32; else bv[e].f = small < 40 ? ldexpf(1, small - 32) : ldexpf(1, small - 48); }
                    else if (rb < 32) bv[e] = B[rb][e]; else if (rb == 32) bv[e] = u; else if (rb == 35) bv[e].f = from[e] - from[0]; else if (rb == 41) bv[e].i = at_y[e]; else if (rb == 39) bv[e].u = 0; else bad("reads this from B", pc);
                }
                if (looking && ((op && (m[0] == 4 || m[1] == 4)) || (opm && (m[2] == 4 || m[3] == 4)))) bad("reads r4 before its function is done", pc);
                if (unpack && unpack < 4) bad("an unpacking that is not here", pc);
                EACH {
                    V in[4];
                    for (int k = 0; k < 4; k++) {
                        in[k] = m[k] == 6 ? av[e] : m[k] == 7 ? bv[e] : r[m[k]][e];
                        if (unpack && m[k] == (pm ? 4 : 6)) in[k].f = (float)(in[k].u >> (8 * (unpack - 4)) & 255) / 255;
                    }
                    const V a = in[0], b = in[1], c = in[2], d = in[3]; V o = { 0 }, q = { 0 };
                    switch (op) {                              // table 12
                    case 0: break;
                    case 1: o.f = a.f + b.f; break; case 2: o.f = a.f - b.f; break; case 3: o.f = fminf(a.f, b.f); break; case 4: o.f = fmaxf(a.f, b.f); break;
                    case 5: o.f = fminf(fabsf(a.f), fabsf(b.f)); break; case 6: o.f = fmaxf(fabsf(a.f), fabsf(b.f)); break;
                    case 7: o.i = fabsf(a.f) < 2e9f ? (int32_t)a.f : 0; break; case 8: o.f = (float)a.i; break;
                    case 12: o.u = a.u + b.u; break; case 13: o.u = a.u - b.u; break; case 14: o.u = a.u >> (b.u & 31); break; case 15: o.i = a.i >> (b.u & 31); break; case 17: o.u = a.u << (b.u & 31); break;
                    case 18: o.i = a.i < b.i ? a.i : b.i; break; case 19: o.i = a.i > b.i ? a.i : b.i; break;
                    case 20: o.u = a.u & b.u; break; case 21: o.u = a.u | b.u; break; case 22: o.u = a.u ^ b.u; break; case 23: o.u = ~a.u; break;
                    default: bad("an addition that is not here", pc);
                    }
                    if (opm == 1) q.f = c.f * d.f; else if (opm == 2) q.u = (c.u & 0xffffff) * (d.u & 0xffffff); else if (opm) q.u = each8(opm, c.u, d.u);
                    did[0][e] = o, did[1][e] = q;
                }
                if (from) EACH r[5][e].f = from[0];
                if (sig == 10) { near++; if (!texels) bad("no texel is on its way", pc); if (looking) bad("r4 from two sides", pc); memcpy(r[4], fifo[0], sizeof *fifo), memmove(fifo, fifo + 1, 3 * sizeof *fifo), texels--; }
                else if (sig != 1 && sig != 3 && sig != 5 && sig != 13) bad("a signal that is not here", pc);
            }
            if (cond[0] > 5 || cond[1] > 5) bad("a condition on C", pc);
            bool does[2][16];                                  // with the flags from before
            for (int k = 0; k < 2; k++) EACH { const int c = cond[k]; does[k][e] = c == 1 || (c == 2 && Z[e]) || (c == 3 && !Z[e]) || (c == 4 && N[e]) || (c == 5 && !N[e]); }
            if (sf) { const bool add = (sig == 14 || op) && cond[0]; EACH { const V x = did[!add][e]; Z[e] = !x.u, N[e] = x.u >> 31; } }      // so -0.0 is not zero (the guide does not say it)
            for (int k = 0; k < 2; k++) {
                const int to = to_reg[k]; const V *v = did[k]; const bool intoB = k ? !ws : ws, colour = pack && pm && k;
                if (!cond[k] || to == 39) continue;
                if (tail && to < 32 && (sig == 3 || to == 14)) bad("the end may not write a register", pc);
                if (pack && ((pm && k && (pack < 4 || pack > 7)) || (!pm && to < 32 && !intoB))) bad("a packing that is not here", pc);
                if (to < 32 || (to >= 32 && to < 36)) {
                    V *t = to >= 32 ? r[to - 32] : intoB ? B[to] : A[to]; const int s = 8 * (pack - 4);
                    EACH if (does[k][e]) { if (colour) t[e].u = (t[e].u & ~(255u << s)) | to8(v[e].f) << s; else t[e] = v[e]; }
                    if (to < 32) { if (intoB) nowB = to; else nowA = to; }
                    continue;
                }
                if (cond[k] != 1 && to != 57 && to != 56 && (to < 52 || to > 55)) bad("this on condition", pc);
                if (to == 40) next = v[0].u, ready = steps + 3;                    // two words in between
                else if (to >= 52 && to <= 55) { near++; if (looking) bad("a function before the last one is done", pc); EACH late[e].f = sfu(to, v[e].f); looking = 3; }
                else if (to == 57 || to == 56) {                                   // t, and s last: p. 40
                    near++; if (words > 1) bad("too much for a texture", pc);
                    if (steps < ready) bad("a number too soon after its address", pc);
                    texture[words++] = number_at(next), next += 4; memcpy(to == 57 ? tt : ts, v, sizeof ts);
                    if (to == 56) { if (words != 2) bad("a texture without t", pc); if (texels == 4) bad("more than four texels on their way", pc); EACH texel_at(texture[0], texture[1], ts[e].f, tt[e].f, &fifo[texels][e]); texels++, words = 0; }
                }
                else if (to == 46) { near++; if (steps < 3) bad("the tile in the first two words (HW-2796)", pc); if (wrote) bad("a second colour", pc); EACH out[e] = v[e].u; wrote = true; }
                else bad("writes there", pc);
            }
            if (near > 1) bad("two things on one way out", pc);
            if (sig == 5 && !wrote) bad("lets others at the tile before its own pixels are there", pc);
            if (sig == 3) { if (end >= 0 || jumping) bad("a second end", pc); end = 3; }
        }
        lastA = nowA, lastB = nowB;
        if (looking && !--looking) memcpy(r[4], late, sizeof late);
        if (end >= 0 && !--end) { if (!wrote) bad("no pixel", pc); if (varied != p->varyings) bad("not all varyings read", pc); if (texels || words) bad("a texel is left over", pc); return; }
        if (jumping && !--jumping) pc = jump; else pc++;
    }
}
#endif
