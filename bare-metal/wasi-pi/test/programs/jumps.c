// setjmp and longjmp, as Lua or libpng use them
// with: -mllvm -wasm-enable-sjlj -mllvm -wasm-use-legacy-eh=false -lsetjmp
#include <setjmp.h>
#include <stdio.h>
static jmp_buf back;
static void down(int n) { if (n == 5) longjmp(back, 3); down(n + 1); }
int main(void) { for (volatile int i = 0; i < 3; i++) { const int r = setjmp(back); if (!r) { down(0); puts("never"); } else printf("round %d: back with %d\n", i, r); } }
