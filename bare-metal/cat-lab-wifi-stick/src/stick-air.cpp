// flow-os-pi/src/pi/ralink-air.cpp as it is. Its "network" is one in the air, ours in pi.h is this Pi's own.
// What it says about the access point is kept for the monitor
#include "pi.h"
#include <string.h>
#include <circle/net/netqueue.h>
#include <circle/sched/task.h>
#include <wlan/bcm4343.h>

char stick_answer[60];

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    static const char start[] = "wifi stick: the access point ";
    char line[200];
    va_list a;
    va_start(a, fmt);
    text_list(line, sizeof line, fmt, a);
    va_end(a);
    say("%s", line);
    if (!strncmp(line, start, sizeof start - 1)) text(stick_answer, sizeof stick_answer, "%s", line + sizeof start - 1);
}
#define network heard_network
#define say note
#include "ralink-air.cpp"
