// Sleeps for so many seconds: whoever sleeps does not hang
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int argc, char **argv) { sleep((unsigned)atoi(argv[argc - 1])); puts("slept"); }
