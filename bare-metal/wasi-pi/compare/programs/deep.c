// Calls itself without an end: what happens when a stack is full
#include <stdio.h>
__attribute__((noinline)) static int deep(volatile int *p) { volatile int here = *p + 1; return deep(&here) + here; }
int main(void) { volatile int none = 0; puts("deep"); fflush(stdout); return deep(&none); }
