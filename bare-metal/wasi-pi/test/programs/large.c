// Wants more memory from the start than a program gets
#include <stdio.h>
static volatile char all[100 << 20];                            // volatile: or the compiler sees that nobody needs it
int main(void) { all[99 << 20] = 1; printf("large: %d\n", all[99 << 20]); }
