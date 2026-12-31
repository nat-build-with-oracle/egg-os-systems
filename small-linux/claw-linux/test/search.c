// search FILE: who has the first line of FILE in the memory? Only for the systems of ./prove, tools/with-authority.sh puts it there. Runs as root on the emulated Pi.
// A line for each process: its name, how often in its memory, how often in its environment and arguments, MB read, pages that could not be read
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { PAGE = 4096, PIECE = 256 };                             // pages at once
static char what[500], text[PAGE * PIECE + 500];
static size_t n;

static int count(const char *in, size_t size) { int k = 0; for (const char *p = in; (p = memmem(p, size - (size_t)(p - in), what, n)); p++) k++; return k; }

int main(int argc, char **argv)
{
    int f = argc == 2 ? open(argv[1], O_RDONLY) : -1;
    if (f < 0 || read(f, what, sizeof what - 1) < 8) return puts("no pattern"), 1;
    close(f), what[strcspn(what, "\r\n")] = 0, n = strlen(what);
    static uint64_t there[PIECE];
    DIR *d = opendir("/proc");
    for (struct dirent *e; (e = readdir(d));) {
        if (!isdigit((unsigned char)*e->d_name) || atoi(e->d_name) == getpid()) continue;
        char name[300], line[500], comm[40] = "?";
        snprintf(name, sizeof name, "/proc/%s/comm", e->d_name);
        if ((f = open(name, O_RDONLY)) >= 0) { const long g = read(f, comm, sizeof comm - 1); comm[g > 0 ? g - 1 : 0] = 0, close(f); }
        snprintf(name, sizeof name, "/proc/%s/maps", e->d_name);
        FILE *maps = fopen(name, "r");
        snprintf(name, sizeof name, "/proc/%s/mem", e->d_name);
        const int mem = open(name, O_RDONLY);
        snprintf(name, sizeof name, "/proc/%s/pagemap", e->d_name);
        const int map = open(name, O_RDONLY);
        long hits = 0, words = 0, pages = 0, lost = 0;
        while (maps && fgets(line, sizeof line, maps)) {
            unsigned long a, b;
            char can[8];
            if (sscanf(line, "%lx-%lx %7s", &a, &b, can) != 3 || strstr(line, "[vsyscall]") || strstr(line, "[vvar")) continue;
            size_t kept = 0;                                   // the end of the piece before: the pattern may lie over the edge
            for (unsigned long at = a / PAGE; at < b / PAGE;) {
                const long want = b / PAGE - at < PIECE ? (long)(b / PAGE - at) : PIECE, got = pread(map, there, (size_t)want * 8, (off_t)(at * 8)) / 8;
                if (got <= 0) { lost += want, at += (unsigned long)want, kept = 0; continue; }
                for (long i = 0; i < got;) {                   // bit 63: this page is there. The others have nothing in them that this process has ever touched
                    if (!(there[i] >> 63)) { i++, kept = 0; continue; }
                    long k = i;
                    while (k < got && there[k] >> 63) k++;
                    const long r = pread(mem, text + kept, (size_t)(k - i) * PAGE, (off_t)((at + (unsigned long)i) * PAGE));
                    if (r != (k - i) * PAGE) { lost += k - i, i = k, kept = 0; continue; }
                    const size_t size = kept + (size_t)r;
                    hits += count(text, size), pages += k - i;
                    kept = size < n - 1 ? size : n - 1;
                    memmove(text, text + size - kept, kept);
                    i = k;
                }
                at += (unsigned long)got;
            }
        }
        for (int i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "/proc/%s/%s", e->d_name, i ? "cmdline" : "environ");
            if ((f = open(name, O_RDONLY)) >= 0) { const long g = read(f, text, sizeof text); if (g > 0) words += count(text, (size_t)g); close(f); }
        }
        if (maps) fclose(maps);
        close(mem), close(map);
        if (pages || lost) printf("%s %ld %ld %ld %ld\n", comm[0] ? comm : "?", hits, words, pages / 256, lost);
    }
    return 0;
}
