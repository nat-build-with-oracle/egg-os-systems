// Never ends. Somebody else has to stop it
#include <stdio.h>
int main(void) { puts("endless"); fflush(stdout); for (volatile unsigned i = 0;; i++) { } }
