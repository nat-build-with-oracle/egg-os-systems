// So many lines, with their numbers: does any of them get lost?
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) { for (int i = 1, n = atoi(argv[argc - 1]); i <= n; i++) printf("line %d\n", i); }
