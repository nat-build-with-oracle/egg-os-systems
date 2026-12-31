// Takes memory until there is no more, and lives with that
#include <stdio.h>
#include <stdlib.h>
int main(void)
{
    static char *volatile all[4096];
    int n = 0;
    while (n < 4096 && (all[n] = malloc(1 << 20))) { for (int i = 0; i < 1 << 20; i += 4096) ((volatile char *)all[n])[i] = (char)n; n++; }
    printf("hungry: %d MB, then no more\n", n);
}
