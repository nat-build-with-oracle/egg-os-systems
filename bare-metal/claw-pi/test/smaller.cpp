// src/smaller.h: the quick way for the registers of an ARM against the plain one, on this computer. On another processor there is only the plain one. And known colours
#include "../src/smaller.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
int main()
{
    int bad = 0; auto tell = [&](bool good, const char *what) { printf("%s smaller: %s\n", good ? "ok  " : "BAD ", what); bad += !good; };
    unsigned seed = 1; auto some = [&] { seed = seed * 1664525 + 1013904223; return seed >> 8; };
    for (int factor = 1; factor <= 3; factor++) {
        bool same = true;
        for (int round = 0; round < 300; round++) {
            const int w = 16 * (1 + (int)(some() % 80)), rows = 1 + (int)(some() % (unsigned)factor); std::vector<uint32_t> in[3]; const uint32_t *from[3];
            for (int r = 0; r < 3; r++) { in[r].resize((size_t)(w * factor)); const bool edge = some() % 3 == 0; for (auto &p : in[r]) p = edge ? (some() & 1 ? 0xffffff : 0) ^ (some() & 1 ? 0xff00 : 0) : some(); from[r] = in[r].data(); }
            std::vector<uint8_t> a((size_t)(2 * w + 1), 77), b = a;                              // light, both colours, and one more that nobody may touch
            const bool colour = some() & 1; const auto n = (size_t)w;
            row_plain(from, rows, factor, w, a.data(), colour ? a.data() + n : NULL, a.data() + n + n / 2); row_smaller(from, rows, factor, w, b.data(), colour ? b.data() + n : NULL, b.data() + n + n / 2);
            same = same && a == b && b.back() == 77 && (colour || b[n] == 77);
        }
        char what[80]; snprintf(what, sizeof what, "%d pixel%s for one: the quick way gives what the plain one gives", factor, factor > 1 ? "s" : ""); tell(same, what);
    }
    const struct { uint32_t rgb; int y, u, v; } known[] = { { 0x000000, 16, 128, 128 }, { 0xffffff, 235, 128, 128 }, { 0xff0000, 82, 90, 240 }, { 0x00ff00, 145, 54, 34 }, { 0x0000ff, 41, 240, 110 }, { 0x808080, 126, 128, 128 } };
    bool right = true;
    for (auto &k : known) { std::vector<uint32_t> in(32, k.rgb); const uint32_t *from[2] = { in.data(), in.data() }; uint8_t y[16], u[8], v[8]; row_smaller(from, 2, 2, 16, y, u, v); right = right && abs(y[5] - k.y) <= 1 && abs(u[3] - k.u) <= 1 && abs(v[3] - k.v) <= 1; }
    tell(right, "black, white, red, green, blue and grey are those of BT.601");
    return bad != 0;
}
