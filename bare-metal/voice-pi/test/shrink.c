// The same sound in one piece and in many, on this computer. in: frames of 48000 Hz; out: samples of 16000
#include "shrink.h"
#include <stdio.h>
#include <stdlib.h>
int main(int n, char **a)
{
    static int16_t in[48000 * 30][2], out[16000 * 30];
    const int piece = n > 1 ? atoi(a[1]) : SHRINK_MOST, frames = (int)fread(in, 4, sizeof in / 4, stdin), samples = (frames + 2) / 3;
    shrink_start();
    for (int at = 0; at < samples; at += piece) shrink(out + at, samples - at < piece ? samples - at : piece, (const int16_t (*)[2])in, frames, at);
    fwrite(out, 2, (size_t)samples, stdout);
    return 0;
}
