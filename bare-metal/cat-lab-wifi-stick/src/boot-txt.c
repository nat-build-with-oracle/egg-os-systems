// If net-boot-pi has loaded us, its card is in the Pi and not ours. There the Wi-Fi stands in boot.txt, under names of its own
#include "core.h"
#include <string.h>

size_t boot_txt(char *t, size_t n)                             // makes a vnc.txt of it, in the same place. What is not about the Wi-Fi becomes an empty line
{
    size_t to = 0;
    for (size_t at = 0, end; at < n; at = end + 1) {
        for (end = at; end < n && t[end] != '\n'; end++) { }
        size_t from = at;
        while (from < end && (t[from] == ' ' || t[from] == '\t')) from++;
        if (end - from > 5 && !memcmp(t + from, "wifi_", 5)) {
            if (end - from > 9 && !memcmp(t + from, "wifi_name", 9)) {         // here it is called "wifi"
                memcpy(t + to, "wifi", 4);
                to += 4, from += 9;
            }
            memmove(t + to, t + from, end - from);
            to += end - from;
        }
        if (end < n) t[to++] = '\n';
    }
    return to;
}
