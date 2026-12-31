// Calls itself without an end, and needs nothing in its memory for that: so it is the stack of the engine that ends. It says how far it came
#include <stdio.h>
static volatile int enough;
__attribute__((noinline)) static void say(int n) { printf("%d\n", n); fflush(stdout); }
__attribute__((noinline)) static int calls(int n) { if (n % 10000 == 0) say(n); return enough ? n : calls(n + 1) * 3 + n; }
int main(void) { return calls(0); }
