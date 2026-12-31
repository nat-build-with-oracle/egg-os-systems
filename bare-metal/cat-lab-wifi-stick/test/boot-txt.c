// The card of net-boot-pi instead of ours (src/core/boot-txt.c): its three lines for the Wi-Fi arrive as they are written there, and nothing else does.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WIFI                                                   // then there are no such settings. all.sh tries it once more with them
int main(void) { return 0; }
#else
static int failed;
#define CHECK(good, ...) do { if (!(good)) { failed++; printf("FAILED  "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct settings read_it(const char *from, size_t n)
{
    char *t = malloc(n ? n : 1);                               // exactly as large as it has to be: the sanitizer sees who goes over the edge
    memcpy(t, from, n);
    const size_t left = boot_txt(t, n);
    CHECK(left <= n, "%zu bytes became %zu", n, left);
    struct settings s;
    settings_read(&s, t, left);
    free(t);
    return s;
}

int main(void)
{
    static const char card[] = "# net-boot-pi: a line with # says nothing.\r\n\r\nserver = 192.0.2.10:7000\r\nsystem = egg\r\nkey =\r\nusb = fast\r\n"
        "# Whoever has this card can read the password\r\n  wifi_name = My #1 = net \r\nwifi_password = pass#word=1 2 \r\nwifi_country = th\r\n";
    struct settings s = read_it(card, sizeof card - 1);
    CHECK(!*s.error, "a good boot.txt: %s", s.error);
    CHECK(!strcmp(s.wifi, "My #1 = net") && !strcmp(s.wifi_password, "pass#word=1 2") && !strcmp(s.wifi_country, "TH"), "it says \"%s\", \"%s\", \"%s\"",
          s.wifi, s.wifi_password, s.wifi_country);
    CHECK(s.desktop && !strcmp(s.server, "find"), "the server of net-boot-pi is not one for VNC: \"%s\"", s.server);

    static const char *const others[] = { "", "\n", "wifi_", "wifi_name", "wifi_name\n", "wifi_name =", "wifi_name = x", "server = 1.2.3.4\nwifi_name =\nwifi_password =\nwifi_country = TH\n" };
    for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
        s = read_it(others[i], strlen(others[i]));
        CHECK(!*s.wifi, "\"%s\" has a network \"%s\"", others[i], s.wifi);
    }
    srand(1);
    for (int i = 0; i < 20000; i++) {                          // damaged ones
        char t[sizeof card];
        size_t n = (size_t)rand() % sizeof card;
        memcpy(t, card, n);
        for (int k = rand() % 6; k && n; k--) t[(size_t)rand() % n] = "\n\r wifi_name=\0\xff"[rand() % 16];
        read_it(t, n);
    }
    if (!failed) printf("ok      boot.txt of net-boot-pi: its Wi-Fi arrives as it is written, 20000 damaged ones do no harm\n");
    return failed != 0;
}
#endif
