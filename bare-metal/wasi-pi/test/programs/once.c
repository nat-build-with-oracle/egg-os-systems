// Shows one picture, all of one colour, and ends at once
// with: -I/lab/examples
#include "pi.h"
#include <stdio.h>
static uint32_t picture[9 * 16];
int main(void) { for (int i = 0; i < 9 * 16; i++) picture[i] = 0xff8800; printf("pi_show says %u\n", pi_show(picture, 16, 9)); }
