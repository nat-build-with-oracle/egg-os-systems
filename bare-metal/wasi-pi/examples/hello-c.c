// An ordinary program: nothing in it knows of a Raspberry Pi. It runs here, in wasmtime, or anywhere else with WASI
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    printf("Hello from C");
    for (int i = 1; i < argc; i++) printf("%s%s", i > 1 ? " " : ", ", argv[i]);
    const time_t now = time(NULL);
    char date[40];
    strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", gmtime(&now));
    printf("\nIt is %s UTC\n", date);
    fprintf(stderr, "This line is an error, as a program sees it. Here it has another colour\n");
}
