// The button of the HAT: says each time that it goes down or up, and ends when somebody holds it for two seconds
#include "pi.h"
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }

int main(void)
{
    uint32_t last = pi_button();
    double since = now();
    puts("Press the button. Hold it for two seconds, and this ends");
    for (;; usleep(10000)) {                                   // while it sleeps the processor rests
        const uint32_t is = pi_button();
        if (is != last) {
            if (is & 1) printf("down, for the %uth time\n", is >> 1);
            else printf("up, after %.2f s\n", now() - since);
            last = is, since = now();
        }
        if (is & 1 && now() - since > 2) return puts("held for two seconds"), 0;
    }
}
