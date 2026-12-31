// flow-os-pi/src/pi/ralink.cpp as it is. wifi.cpp looks at each unknown USB device first. And what the driver says to the
// serial port is kept for the monitor: on a real board nobody sees that port
#include "pi.h"
#include <string.h>

char stick_trouble[100];

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *fmt, ...)
{
    char line[200];
    va_list a;
    va_start(a, fmt);
    text_list(line, sizeof line, fmt, a);
    va_end(a);
    say("%s", line);
    if (strstr(line, ", ready after ")) *stick_trouble = 0;    // it works: what was before is past, and this is no trouble
    else if (!*stick_trouble) text(stick_trouble, sizeof stick_trouble, "%s", line + (strncmp(line, "wifi stick: ", 12) ? 0 : 12));     // the first is the cause
}
#define OwnUSBDevice own_stick
#define say note
#include "ralink.cpp"
