// The words while there is no picture: what this Pi is waiting for, in plain English, and what somebody can do about it. desk.c draws them.
#include "core.h"
#include <string.h>

static void add(struct waiting *w, const char *s)
{
    if (w->count < WAITING_LINES) w->lines[w->count++] = s;
}

#ifdef WIFI
const char *wifi_title(const char *network, enum wifi now)
{
    static const char *const all[] = {
        [WIFI_STARTS] = "Starting the Wi-Fi", [WIFI_NO_FILES] = "The files for the Wi-Fi are missing",
        [WIFI_NO_CHIP] = "The Wi-Fi chip does not answer", [WIFI_LOOKS] = "Looking for the Wi-Fi network",
        [WIFI_NOT_THERE] = "The Wi-Fi network is not there", [WIFI_NOT_WPA2] = "This Wi-Fi network has no WPA2",
        [WIFI_JOINS] = "Joining the Wi-Fi network", [WIFI_REFUSED] = "The Wi-Fi network refuses this Pi",
        [WIFI_JOINED] = "In the Wi-Fi network",
    };
    return *network ? all[now] : "The Wi-Fi is not set up yet";
}

static bool no_wifi(struct waiting *w, const struct settings *s, const struct situation *now)
{
    static const struct { const char *line, *more; enum trouble trouble; } all[] = {
        [WIFI_STARTS] = { "", "", NO_TROUBLE },
        [WIFI_NO_FILES] = { "The folder \"firmware\" on the SD card cannot be read",
                            "Write the image to the card again", STUCK },
        [WIFI_NO_CHIP] = { "It is a part of this Pi. If this message stays, take the power away for some "
                           "seconds, and start again", "If that does not help, write the image to the card again", AGAIN },
        [WIFI_LOOKS] = { "", "", NO_TROUBLE },
        [WIFI_NOT_THERE] = { "Is it switched on, and near enough? Its name in vnc.txt has to be exact, "
                             "with capital and small letters", WIFI_REACH, AGAIN },
        [WIFI_NOT_WPA2] = { "This version joins only networks with a WPA2 password", "", AGAIN },
        [WIFI_JOINS] = { "", "", NO_TROUBLE },
        [WIFI_REFUSED] = { "The usual reason is a wrong password. Put the SD card into a computer, "
                           "correct wifi_password in vnc.txt, and start again", "", AGAIN },
    };
    w->title = wifi_title(s->wifi, now->wifi);
    if (!*s->wifi) {
        w->trouble = STUCK;
        add(w, "Put the SD card into a computer and open vnc.txt. Fill in wifi, wifi_password and wifi_country, save, and start again");
        return true;
    }
    if (now->wifi == WIFI_JOINED) return false;
    w->trouble = all[now->wifi].trouble;
    add(w, s->wifi);
    if (*all[now->wifi].line) add(w, all[now->wifi].line);
    if (*all[now->wifi].more) add(w, all[now->wifi].more);
    return true;
}
#endif

void waiting_words(struct waiting *w, const struct settings *s, const struct situation *now, char *said, size_t size)
{
#ifdef WIFI
    const bool cable = *s->wifi && now->wifi == WIFI_JOINED;
#else
    const bool cable = now->port && now->cable;
#endif
    *w = (struct waiting){ .step = !cable ? 0 : !*now->address ? 1 : !now->connected ? 2 : !now->complete ? 3 : 4 };
    if (*s->error) {
        const bool missing = !strncmp(s->error, "There is no vnc.txt", 19);    // see settings_read
        w->trouble = STUCK;
        w->title = missing ? "The settings file is missing" : "The settings file has a mistake";
        add(w, s->error);
        add(w, "");
        add(w, missing ? "Put the SD card into a computer, copy vnc.txt to it, and start again"
                       : "Put the SD card into a computer, correct vnc.txt, and start again");
#ifdef WIFI
    } else if (no_wifi(w, s, now)) {
#else
    } else if (!now->port) {
        w->trouble = STUCK;
        w->title = "No wired network";
        add(w, s->wifi ? "This Pi has no Ethernet port that works, and this version has no Wi-Fi"
                       : "This Pi has no Ethernet port that works");
    } else if (!now->cable) {
        w->trouble = STUCK;
        w->title = "No network cable";
        add(w, s->wifi ? "This version has no Wi-Fi: plug in a network cable" : NO_CABLE);
#endif
    } else if (!*now->address) {
        w->title = "Waiting for a network address";
        add(w, "The network has not given this Pi an address yet");
    } else if (now->connected) {
        w->title = "Connected";
        add(w, now->server);
        add(w, now->complete ? "Its picture is ready" : "Its first picture is on the way");
    } else {
        w->title = *now->server ? "Waiting for the remote screen" : "Looking for a screen to show";
        if (*now->server) add(w, now->server);
        add(w, *now->reason ? now->reason : *now->server ? "Connecting" : "Asking the network for VNC servers");
        w->trouble = *now->reason ? AGAIN : NO_TROUBLE;
    }
    if (s->idle_dns && !*s->error) add(w, "\"dns\" in vnc.txt needs a fixed address");
    if (s->start && !*s->error) add(w, "\"start\" in vnc.txt does nothing in this version");
    int n = text(said, size, "%s:", w->title);
    for (int i = 0; i < w->count; i++)
        if (*w->lines[i]) n += text(said + n, size - n, " %s", w->lines[i]);
}
