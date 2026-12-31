// SHA-256 of 1 MB, by net-boot-pi's code
#include <stdio.h>
#include <string.h>
#include "sha256.h"
int main(void)
{
    static uint8_t data[1 << 20], out[32];
    struct sha256 s;
    for (size_t i = 0; i < sizeof data; i++) data[i] = (uint8_t)(i * 7 + (i >> 8));
    sha256_begin(&s);
    sha256_more(&s, data, sizeof data);
    sha256_end(&s, out);
    printf("sha ");
    for (int i = 0; i < 32; i++) printf("%02x", out[i]);
    printf("\n");
}
