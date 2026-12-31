// Reads where it has no memory
#include <stdio.h>
int main(void) { puts("outside"); fflush(stdout); return *(volatile int *)0xfffffff0u; }
