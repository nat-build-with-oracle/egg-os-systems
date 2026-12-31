// For adapter.cpp: src/pi/net.cpp as it is, and what it wants from the rest of our kernel
#include "../../src/pi/net.cpp"
#include <stdarg.h>
#include <stdio.h>

struct settings settings;
static char status[CONSOLE_COLUMNS];
void web_of(CNetSubSystem *net);
void told(const char *line);

void web_start(CNetSubSystem *net) { web_of(net); }
static bool remote_ready;
void remote_start(CNetSubSystem *) { for (int i = 0; i < 1000; i++) let_others(0); remote_ready = true; }      // it waits for random numbers
bool pi_remote(void) { return remote_ready; }
int remote_inside(char *, size_t) { return 0; }
struct mic mic(void) { return { }; }
struct air wifi_air(void) { return { }; }
void picture_status(const char *line) { text(status, sizeof status, "%s", line); }
void let_others(unsigned ms) { if (ms) CScheduler::Get()->MsSleep(ms); else CScheduler::Get()->Yield(); }
void say(const char *fmt, ...)
{
    char s[LOG_LENGTH];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    told(s);
}

void pi_start(void)
{
    text(settings.name, sizeof settings.name, "flow");
    net_start();
}
const char *pi_line(void) { return status; }
bool pi_link(const char **mac, const char **address)           // up?
{
    static struct link l;
    l = net_cable(), *mac = l.mac, *address = l.address;
    return l.up;
}
bool pi_net(void) { return cable_net(); }                      // for whoever wants to talk with another computer
