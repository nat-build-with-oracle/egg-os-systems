// What a program for the monitor does: 20 pictures of 320 x 240, every pixel computed
#include <stdint.h>
#include <stdio.h>
enum { W = 320, H = 240, FRAMES = 20 };
static uint32_t picture[W * H];
static uint8_t wave[256];
int main(void)
{
    uint32_t sum = 1;
    for (int i = 0; i < 256; i++) { const int x = i < 128 ? i : 255 - i; wave[i] = (uint8_t)(x * x / 64); }
    for (int t = 0; t < FRAMES; t++) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const unsigned a = wave[(x + 3 * t) & 255], b = wave[(y + 5 * t) & 255], c = wave[((x + y) / 2 + 7 * t) & 255], r = a + b, g = b + c, l = a + c;
                picture[y * W + x] = (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (l > 255 ? 255 : l);
            }
        for (int i = 0; i < W * H; i += 97) sum = sum * 31 + picture[i];
    }
    printf("frame %08x\n", (unsigned)sum);
}
