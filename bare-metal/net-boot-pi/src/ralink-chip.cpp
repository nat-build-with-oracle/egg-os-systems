// ../../flow-os-pi/src/pi/ralink.cpp as it is. What it says to the serial port is kept for the monitor, too: on a real board nobody sees that port
#include "wifi.h"
#include "pi.h"
#include <string.h>

char wifi_trouble[100];

static void note(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void note(const char *format, ...)
{
    char line[200];
    va_list a;
    va_start(a, format);
    text_list(line, sizeof line, format, a);
    va_end(a);
    say("%s", line);
    if (!*wifi_trouble) text(wifi_trouble, sizeof wifi_trouble, "%s", line + (strncmp(line, "wifi stick: ", 12) ? 0 : 12));       // the first is the cause
}
#define OwnUSBDevice wifi_stick                                // main.cpp looks at each unknown device first
#define say note
#include "ralink-patched.cpp"
