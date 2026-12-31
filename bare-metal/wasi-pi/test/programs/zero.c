// Divides by zero
#include <stdio.h>
int main(void) { volatile int a = 1, b = 0; puts("zero"); fflush(stdout); return a / b; }
