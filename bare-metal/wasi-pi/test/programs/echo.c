// Says each line of its input again
#include <stdio.h>
#include <string.h>
int main(void)
{
    char line[200];
    while (fgets(line, sizeof line, stdin)) line[strcspn(line, "\n")] = 0, printf("<%s>\n", line), fflush(stdout);
    puts("that was all");
}
