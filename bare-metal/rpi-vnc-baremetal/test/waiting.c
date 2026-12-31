// The words of the waiting screen in every situation. Most titles and sentences are those of the Linux version (src/view.c there), word
// for word. How they look: test/desk.c.
#define _GNU_SOURCE
#include "../src/core/core.h"
#include <stdio.h>
#include <string.h>

#ifdef WIFI                                                    // for a Pi without a network port. NET: what every case needs
#define UP .wifi = WIFI_JOINED
#define NET .wifi = "cafe", .wifi_password = "do not say this"
#else
#define UP .port = true, .cable = true
#define NET .wifi = false
#endif
#define ONLINE UP, .address = "192.0.2.10"

static char said[3000];                                        // the same words for the log
static int failed;

static char *words(const struct waiting *w)                    // one line behind the other. A blank one becomes "|"
{
    static char to[3000];
    *to = 0;
    for (int i = 0; i < w->count; i++) {
        if (i) strcat(to, " ");
        strcat(to, *w->lines[i] ? w->lines[i] : "|");
    }
    return to;
}

// ---- the words for each situation

static const struct one {
    const char *what;
    struct settings s;
    struct situation now;
    const char *title, *words;
    int step, trouble;
} all[] = {
    { "a mistake in the file", { NET, .error = "vnc.txt, line 43: there is no setting \"prot\"" }, { UP, .seconds = 2 },
      "The settings file has a mistake", "vnc.txt, line 43: there is no setting \"prot\" | "
      "Put the SD card into a computer, correct vnc.txt, and start again", 1, STUCK },
    { "no file", { NET, .error = "There is no vnc.txt on the SD card" }, { ONLINE, .seconds = 60 },
      "The settings file is missing", "There is no vnc.txt on the SD card | "
      "Put the SD card into a computer, copy vnc.txt to it, and start again", 2, STUCK },
    { "a mistake that the rest of the program found", { NET, .error = "There is no keyboard \"xx\"" }, { ONLINE },
      "The settings file has a mistake", "There is no keyboard \"xx\" | "
      "Put the SD card into a computer, correct vnc.txt, and start again", 2, STUCK },
#ifdef WIFI
    { "a mistake counts more than all the rest", { NET, .error = "vnc.txt: x", .start = true }, { .wifi = WIFI_NO_CHIP },
      "The settings file has a mistake", "vnc.txt: x | Put the SD card into a computer, correct vnc.txt, and start again", 0, STUCK },
    { "nothing filled in", { .port = 5900 }, { .wifi = WIFI_STARTS }, "The Wi-Fi is not set up yet",
      "Put the SD card into a computer and open vnc.txt. Fill in wifi, wifi_password and wifi_country, save, and start again", 0, STUCK },
    { "Wi-Fi starts", { NET }, { .wifi = WIFI_STARTS }, "Starting the Wi-Fi", "cafe", 0, NO_TROUBLE },
    { "no files for the chip", { NET }, { .wifi = WIFI_NO_FILES }, "The files for the Wi-Fi are missing",
      "cafe The folder \"firmware\" on the SD card cannot be read Write the image to the card again", 0, STUCK },
    { "no chip", { NET }, { .wifi = WIFI_NO_CHIP }, "The Wi-Fi chip does not answer",
      "cafe It is a part of this Pi. If this message stays, take the power away for some seconds, and start again "
      "If that does not help, write the image to the card again", 0, AGAIN },
    { "looks for it", { NET }, { .wifi = WIFI_LOOKS }, "Looking for the Wi-Fi network", "cafe", 0, NO_TROUBLE },
    { "not there", { NET }, { .wifi = WIFI_NOT_THERE }, "The Wi-Fi network is not there",
      "cafe Is it switched on, and near enough? Its name in vnc.txt has to be exact, with capital and small letters "
      "This version looks at 2.4 GHz only", 0, AGAIN },
    { "no WPA2", { NET }, { .wifi = WIFI_NOT_WPA2 }, "This Wi-Fi network has no WPA2",
      "cafe This version joins only networks with a WPA2 password", 0, AGAIN },
    { "joins", { NET }, { .wifi = WIFI_JOINS }, "Joining the Wi-Fi network", "cafe", 0, NO_TROUBLE },
    { "wrong password", { NET }, { .wifi = WIFI_REFUSED, .address = "192.0.2.10" }, "The Wi-Fi network refuses this Pi",
      "cafe The usual reason is a wrong password. Put the SD card into a computer, correct wifi_password in vnc.txt, and start again", 0, AGAIN },
#else
    { "a mistake counts more than all the rest", { .error = "vnc.txt: x", .wifi = true, .start = true }, { .port = false },
      "The settings file has a mistake", "vnc.txt: x | Put the SD card into a computer, correct vnc.txt, and start again", 0, STUCK },
    { "no network port", { .port = 5900 }, { .seconds = 9 },
      "No wired network", "This Pi has no Ethernet port that works", 0, STUCK },
    { "no network port, but Wi-Fi in vnc.txt", { .wifi = true }, { .seconds = 10 },
      "No wired network", "This Pi has no Ethernet port that works, and this version has no Wi-Fi", 0, STUCK },
    { "no cable", { .port = 5900 }, { .port = true, .seconds = 59 },
      "No network cable", "Plug a cable into the Ethernet port", 0, STUCK },
    { "no cable, but Wi-Fi in vnc.txt", { .wifi = true }, { .port = true, .seconds = 61 },
      "No network cable", "This version has no Wi-Fi: plug in a network cable", 0, STUCK },
    { "the cable was pulled out", { .port = 5900 },
      { .port = true, .address = "192.0.2.10", .server = "mac.local:5900", .reason = "old", .seconds = 3599 },
      "No network cable", "Plug a cable into the Ethernet port", 0, STUCK },
#endif
    { "no address yet", { NET }, { UP, .seconds = 3600 },
      "Waiting for a network address", "The network has not given this Pi an address yet", 1, NO_TROUBLE },
    { "looking for a server", { NET, .server = "find" }, { UP, .address = "198.51.100.200", .seconds = 7 },
      "Looking for a screen to show", "Asking the network for VNC servers", 2, NO_TROUBLE },
    { "none of that name", { NET, .server = "find b" },
      { ONLINE, .reason = "There is \"Anna\xe2\x80\x99s Mac\", but not \"b\"", .seconds = 7 },
      "Looking for a screen to show", "There is \"Anna\xe2\x80\x99s Mac\", but not \"b\"", 2, AGAIN },
    { "trying one", { NET, .port = 5900 }, { ONLINE, .server = "192.0.2.20:5900", .seconds = 1 },
      "Waiting for the remote screen", "192.0.2.20:5900 Connecting", 2, NO_TROUBLE },
    { "it does not answer", { NET, .port = 5900 },
      { ONLINE, .server = "Anna\xe2\x80\x99s Mac (192.0.2.20:5900)",
        .reason = "The computer is there, but no VNC server runs on it" },
      "Waiting for the remote screen",
      "Anna\xe2\x80\x99s Mac (192.0.2.20:5900) The computer is there, but no VNC server runs on it", 2, AGAIN },
    { "logged in", { NET, .port = 5900 }, { ONLINE, .server = "mac.local:5901", .reason = "old", .connected = true, .seconds = 3 },
      "Connected", "mac.local:5901 Its first picture is on the way", 3, NO_TROUBLE },
    { "the picture is there, but the desktop stays", { NET, .desktop = true }, { ONLINE, .server = "mac.local:5901", .connected = true, .complete = true },
      "Connected", "mac.local:5901 Its picture is ready", 4, NO_TROUBLE },
    { "start in vnc.txt", { NET, .start = true }, { ONLINE, .server = "mac.local:5900" },
      "Waiting for the remote screen", "mac.local:5900 Connecting \"start\" in vnc.txt does nothing in this version", 2, NO_TROUBLE },
    { "dns in vnc.txt, but no fixed address", { NET, .idle_dns = true }, { ONLINE, .server = "mac.local:5900" },
      "Waiting for the remote screen", "mac.local:5900 Connecting \"dns\" in vnc.txt needs a fixed address", 2, NO_TROUBLE },
};

static void each_situation(void)
{
    for (const struct one *o = all; o < all + sizeof all / sizeof *all; o++) {
        struct waiting w;
        waiting_words(&w, &o->s, &o->now, said, sizeof said);
        bool good = !strcmp(w.title, o->title) && !strcmp(words(&w), o->words) && w.step == o->step && (int)w.trouble == o->trouble;
        if (good) printf("ok %s: \"%s\"\n", o->what, o->title);
        else printf("FAILED %s: got \"%s: %s\" %d %d, wanted \"%s: %s\" %d %d\n", o->what, w.title, words(&w), w.step, w.trouble,
                    o->title, o->words, o->step, o->trouble);
        failed |= !good;
    }
}

#ifdef WIFI
static void every_situation(void)                              // nobody without a network port has to read about a cable, or a password
{
    int bad = 0;
    for (int bits = 0; bits < 512; bits++) {
        struct settings s = { .start = bits & 1 };
        struct situation now = { .wifi = bits / 2 % (WIFI_JOINED + 1), .connected = bits & 32, .complete = bits & 256 };
        if (bits & 128) strcpy(s.wifi, "cafe"), strcpy(s.wifi_password, "do not say this");
        if (bits & 64) strcpy(now.address, "198.51.100.254");
        struct waiting w;
        waiting_words(&w, &s, &now, said, sizeof said);
        const char *got = words(&w);
        if (!w.title || !*w.title || w.count < 1 || w.count > WAITING_LINES || strcasestr(said, "cable") || strcasestr(said, "ethernet") ||
            strcasestr(said, "wired") || strstr(said, "do not say") || (*s.wifi && now.wifi == WIFI_JOINED) != (w.step > 0) ||
            (w.step == 4) != (*s.wifi && now.wifi == WIFI_JOINED && *now.address && now.connected && now.complete))
            if (bad++ < 5) printf("FAILED situation %d: \"%s: %s\"\n", bits, w.title, got);
    }
    if (!bad) printf("ok 512 situations: never a word about a cable, and never the password\n");
    failed |= bad > 0;
}
#else
static void every_situation(void)                              // what holds for all of them
{
    static const char *const errors[] = { "", "vnc.txt, line 2: stats is yes or no", "There is no vnc.txt on the SD card" };
    int bad = 0;
    for (int bits = 0; bits < 256 * 3 * 2 * 2; bits++) {
        struct settings s = { .wifi = bits & 1, .start = bits & 2, .idle_dns = bits / (256 * 3) & 1 };
        struct situation now = { .port = bits & 4, .cable = bits & 8, .connected = bits & 16, .complete = bits >= 256 * 3 * 2, .seconds = bits };
        strcpy(s.error, errors[bits / 256 % 3]);
        if (bits & 32) strcpy(now.address, "198.51.100.254");
        if (bits & 64) strcpy(now.server, "a computer with quite a long name (198.51.100.253:5900)");
        if (bits & 128) strcpy(now.reason, "It wants a password that is not the one in vnc.txt, and says no more about it");
        struct waiting w;
        waiting_words(&w, &s, &now, said, sizeof said);
        const char *wrong = NULL, *got = words(&w);
        if (!w.title || !*w.title || w.count < 1 || w.count > WAITING_LINES || w.step < 0 || w.step > 4) wrong = "a strange shape";
        else if ((s.wifi && !*s.error && (!now.port || !now.cable)) != !!strstr(got, "version has no Wi-Fi")) wrong = "Wi-Fi";
        else if ((s.start && !*s.error) != !!strstr(got, "\"start\"")) wrong = "start";
        else if ((s.idle_dns && !*s.error) != !!strstr(got, "\"dns\"")) wrong = "dns";
        else if ((w.step == 4) != (now.port && now.cable && *now.address && now.connected && now.complete)) wrong = "step";
        else if ((*s.error || !now.port || !now.cable) != (w.trouble == STUCK)) wrong = "trouble";
        char log[3000];                                        // the title and all lines but the empty ones
        snprintf(log, sizeof log, "%s:", w.title);
        for (int i = 0; i < w.count; i++)
            if (*w.lines[i]) snprintf(log + strlen(log), sizeof log - strlen(log), " %s", w.lines[i]);
        if (!wrong && strcmp(said, log)) wrong = "other words for the log";
        if (wrong && bad++ < 5) printf("FAILED situation %d: got %s in \"%s\"\n", bits, wrong, got);
    }
    if (!bad) printf("ok 3072 situations: a title, some lines, a word about Wi-Fi, start and dns, the same words in the log\n");
    failed |= bad > 0;
}
#endif

int main(void)
{
    each_situation();
    every_situation();
    static const struct settings s = { NET };
    static const struct situation now = { ONLINE, .server = "192.0.2.20:5900" };
    struct waiting w;
    char little[30];
    waiting_words(&w, &s, &now, little, sizeof little);
    const bool cut = !strcmp(little, "Waiting for the remote screen");
    printf("%s little room for the words of the log: \"%s\"\n", cut ? "ok" : "FAILED", little);
    return failed | !cut;
}
