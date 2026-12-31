// What the board does for the WASI layer, on this computer
#define _GNU_SOURCE
#include "../src/wasi.h"
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

bool outside_quiet;                                            // for calls that mean nothing. Time and chance are then the same in each run, too: what is found has to come again
static bool ended;
static uint64_t steps;

static uint64_t clock_of(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
uint64_t outside_now(void) { return outside_quiet ? steps += 12345 : clock_of(CLOCK_MONOTONIC); }
uint64_t outside_date(void) { return outside_quiet ? steps += 12345 : clock_of(CLOCK_REALTIME); }
uint64_t outside_tick(void) { return 1; }
void outside_random(void *to, size_t n)
{
    if (outside_quiet) { for (size_t i = 0; i < n; i++) ((uint8_t *)to)[i] = (uint8_t)((steps += 12345) >> 7); return; }
    for (size_t i = 0; i < n; i += 256) if (getrandom((char *)to + i, n - i < 256 ? n - i : 256, 0) < 0) abort();
}

void outside_write(int stream, const char *from, size_t n)
{
    if (outside_quiet) { for (volatile size_t i = 0; i < n; i++) (void)*(const volatile char *)(from + i); return; }
    fwrite(from, 1, n, stream == 1 ? stdout : stderr);
}

int64_t outside_waiting(void)
{
    struct pollfd p = { .fd = 0, .events = POLLIN };
    int n = 0;
    if (ended) return -1;
    if (poll(&p, 1, 0) <= 0) return 0;
    if (ioctl(0, FIONREAD, &n) || !n) { ended = true; return -1; }
    return n;
}

size_t outside_read(char *to, size_t n)
{
    const int64_t there = outside_waiting();
    if (there <= 0) return 0;
    const ssize_t got = read(0, to, n < (size_t)there ? n : (size_t)there);
    return got > 0 ? (size_t)got : 0;
}

void outside_wait(uint64_t until)
{
    const uint64_t now = outside_now();
    if (until <= now || outside_quiet) return;
    const uint64_t left = until - now, most = 1000000000u;
    const struct timespec t = { (time_t)((left < most ? left : most) / 1000000000u), (long)((left < most ? left : most) % 1000000000u) };
    struct pollfd p = { .fd = 0, .events = POLLIN };
    ppoll(&p, ended ? 0 : 1, &t, NULL);
}
