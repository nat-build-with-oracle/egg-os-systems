// What goes on in the Wi-Fi. wpa_supplicant joins the network by itself; this asks it four times a second how far it is, and never waits
// for its answer.
#include "linux.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SUPPLICANT "/var/run/wpa_supplicant/" PORT

static char wanted[4 * 32 + 1];                                // the name of the network as wpa_supplicant writes it
static bool on;                                                // somebody has filled it in
static uint32_t began;
static int line = -1;                                          // to wpa_supplicant
static enum { NOTHING, ASKS, JOINS, JOINED } work;             // what it does
static bool refused, seen, wpa2;                               // the network does not take us; it is in the air; and has WPA2
static int mhz;

bool wifi_country(const char *two_letters)                     // the kernel's own list. If it cannot be read, there is no doubt
{
    static char all[32768];
    size_t n;
    if (!read_file("/lib/firmware/regulatory.db", all, sizeof all, &n) || n < 8 || memcmp(all, "RGDB", 4)) return true;
    for (size_t at = 8; at + 4 <= n && all[at]; at += 4)       // two letters, and where its rules are
        if (all[at] == two_letters[0] && all[at + 1] == two_letters[1]) return true;
    return false;
}

void wifi_start(const struct settings *s)
{
    began = now();
    on = *s->wifi;
    int n = 0;
    for (const char *c = s->wifi; *c; c++) {
        if (*c == '"' || *c == '\\') n += text(wanted + n, sizeof wanted - n, "\\%c", *c);
        else if (*c >= ' ' && *c < 127) n += text(wanted + n, sizeof wanted - n, "%c", *c);
        else n += text(wanted + n, sizeof wanted - n, "\\x%02x", (uint8_t)*c);
    }
}

static void hang_up(void)
{
    if (line >= 0) close(line);
    line = -1;
    work = NOTHING;
}

static void ask(const char *what) { if (send(line, what, strlen(what), MSG_DONTWAIT | MSG_NOSIGNAL) < 0) hang_up(); }

static void call(void)
{
    struct sockaddr_un there = { }, me = { };
    there.sun_family = me.sun_family = AF_UNIX;
    strcpy(there.sun_path, SUPPLICANT);
    line = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (bind(line, (struct sockaddr *)&me, sizeof me.sun_family) || connect(line, (struct sockaddr *)&there, sizeof there)) hang_up();
    else ask("ATTACH");                                        // it tells us by itself what happens
}

static void networks(const char *list)                         // each line: address, MHz, dBm, what it can, and the name, with tabs between them
{
    seen = wpa2 = false;
    for (const char *l = strchr(list, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
        const char *part[5] = { l + 1 };
        for (int i = 1; i < 5; i++) {
            const char *tab = part[i - 1] ? strpbrk(part[i - 1], "\t\n") : NULL;
            part[i] = tab && *tab == '\t' ? tab + 1 : NULL;
        }
        if (!part[4] || strcspn(part[4], "\n") != strlen(wanted) || strncmp(part[4], wanted, strlen(wanted))) continue;
        seen = true;
        const char *psk = strstr(part[3], "[WPA2-PSK");
        wpa2 |= psk && psk < part[4];
    }
    if (!seen) refused = false;                                // it has gone
}

static void hear(const char *s)
{
    if (*s == '<') {                                           // it has happened just now
        const char *times = strstr(s, "CTRL-EVENT-SSID-TEMP-DISABLED") ? strstr(s, "auth_failures=") : NULL;
        if (times && (strstr(s, "reason=WRONG_KEY") || atoi(times + 14) >= 3)) refused = true;         // once may only mean that it went away
    } else if (!strncmp(s, "bssid /", 7)) {
        networks(s);
    } else if (const char *state = strstr(s, "wpa_state=")) {
        const char *hz = strstr(s, "\nfreq=");
        state += 10;
        mhz = hz ? atoi(hz + 6) : 0;
        if (!strncmp(state, "COMPLETED", 9)) work = JOINED;
        else if (!strncmp(state, "ASSOC", 5) || !strncmp(state, "AUTH", 4) || !strncmp(state, "4WAY", 4) || !strncmp(state, "GROUP", 5)) work = JOINS;
        else work = ASKS;
    }
}

enum wifi wifi_state(void)
{
    static enum wifi state = WIFI_STARTS;
    static uint32_t asked, looked, since;                      // since: it looks for the network
    static char answer[16384];
    if (!on) return state;
    if (now() - asked > 250) {
        asked = now();
        if (line < 0) call();
        if (line >= 0) ask("STATUS");
        if (line >= 0 && work == ASKS && now() - looked > 2000) looked = now(), ask("SCAN_RESULTS");
    }
    for (ssize_t n; line >= 0 && (n = recv(line, answer, sizeof answer - 1, 0)) >= 0;) answer[n] = 0, hear(answer);
    if (work == NOTHING) return state = now() - began < 25000 ? WIFI_STARTS : WIFI_NO_CHIP;
    if (work == JOINED) {
        if (state != WIFI_JOINED) say("Wi-Fi: joined, %d MHz", mhz);
        refused = false, since = 0;
        return state = WIFI_JOINED;
    }
    if (refused) return state = WIFI_REFUSED;
    if (work == JOINS) return since = 0, state = WIFI_JOINS;
    if (!since) since = (now() - 1) | 1;                      // not 0, and not in the future
    if (state != WIFI_NOT_THERE && state != WIFI_NOT_WPA2 && now() - since < 12000) return state = WIFI_LOOKS;
    if (wpa2) return state = WIFI_LOOKS;                       // it is there now, or was a moment ago: it gets joined next, or forgotten
    return state = seen ? WIFI_NOT_WPA2 : WIFI_NOT_THERE;
}
