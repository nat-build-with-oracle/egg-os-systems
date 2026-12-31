// flow.txt, as people write it. "settings DIRECTORY" writes the files as seeds for fuzz-settings.c.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
#define KEY "AAAAC3NzaC1lZDI1NTE5AAAAIJ3ef82UNcziPmkE3ukq66FM59Lq7G2j+2a1YdrfG2sh"
#define KEY_IS "9dde7fcd9435cce23e6904dee92aeba14ce7d2eaec6da3fb66b561dadf1b6b21"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define BEGIN "-----BEGIN OPENSSH PRIVATE " "KEY-----"         // in two pieces, so that nobody who looks for lost keys finds one here
#define SECRET "b3BlbnNzaC1rZXktdjEAAAAABG5vbmUAAAAEbm9uZQAAAAAAAAABAAAAMwAAAAtzc2gtZW"             // how the file with the secret half begins, for everybody

static const struct { const char *what, *file, *wanted; size_t n; } files[] = {                         // n: only if there is a 0 in it
    { "no file", NULL, "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "an empty file", "", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "everything", "wifi_name = Moon\nwifi_password=stars and sky\nwifi_country = TH\nname = orb-2\nscreen = 1920x1080\nfps = 30\n"
      "gain = 12\nlook = voice\nbars = out\ntext = off\n",
      "wifi [Moon] [stars and sky] [TH] name orb-2 1920x1080 30 fps 12 dB voice out off: " },
    { "with an editor of Windows", "\xef\xbb\xbfwifi_name = Moon\r\n# fps = 1\r\n\r\n   fps=25   \r\n",
      "wifi [Moon] [] [] name flow 1280x720 25 fps 0 dB porthole in on: " },
    { "with an editor of 1990", "wifi_name = Moon\rfps = 25\r", "wifi [Moon] [] [] name flow 1280x720 25 fps 0 dB porthole in on: " },
    { "a password without its =", "wifi_name = x\nwifi_password starry=night\n",
      "wifi [x] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 2: wifi_password sets something that this system does not know" },
    { "without a line end", "fps = 24", "wifi [] [] [] name flow 1280x720 24 fps 0 dB porthole in on: " },
    { "capitals and blanks", "\tWIFI_Name  =  A b  \nLook = VOICE\nwifi_country=th\nScreen = 800X600\n",
      "wifi [A b] [] [TH] name flow 800x600 60 fps 0 dB voice out on: " },
    { "in quotes, blanks belong to it", "wifi_name = \" two \"\nwifi_password = \"\"\"12345678\"\n",
      "wifi [ two ] [\"\"12345678] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "a name in Thai", "wifi_name = \xe0\xb8\x9a\xe0\xb9\x89\xe0\xb8\xb2\xe0\xb8\x99\n",
      "wifi [\xe0\xb8\x9a\xe0\xb9\x89\xe0\xb8\xb2\xe0\xb8\x99] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "a = in the password", "wifi_name = x\nwifi_password = a=b=c=d=e\n",
      "wifi [x] [a=b=c=d=e] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "the last one counts", "fps = 10\nfps = 20\n", "wifi [] [] [] name flow 1280x720 20 fps 0 dB porthole in on: " },
    { "left empty", "wifi_name =\nwifi_password =\nwifi_country =\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "a size that is not a multiple of 8", "screen = 1366x769\n", "wifi [] [] [] name flow 1360x768 60 fps 0 dB porthole in on: " },
    { "quiet", "gain = -20\n", "wifi [] [] [] name flow 1280x720 60 fps -20 dB porthole in on: " },
    { "UTF-16, as some editors write it", "\xff\xfe" "f\0p\0s\0=\0" "9\0",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt is not plain text: save it as UTF-8", 12 },
    // What is wrong. The first one is told; a value never, because it may be a password
    { "no =", "# x\nhello\nfps = x\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 2: has no \"=\"" },
    { "a short password", "wifi_name = x\nwifi_password = secret\n",
      "wifi [x] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 2: wifi_password needs a password of 8 to 63 characters" },
    { "a password and no name", "wifi_password = secret12\n",
      "wifi [] [secret12] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt has a wifi_password, but no wifi_name" },
    { "a long name", "wifi_name = 123456789012345678901234567890123\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: wifi_name is too long: a network has at most 32 characters" },
    { "too large", "screen = 3840x2160\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: screen needs a size from 640x400 to 1920x1200, for example 1280x720" },
    { "half a size", "screen = 1280\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: screen needs a size from 640x400 to 1920x1200, for example 1280x720" },
    { "too fast", "fps = 0\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: fps needs a number from 1 to 60" },
    { "a number that is too long", "fps = 4294967297\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: fps needs a number from 1 to 60" },
    { "too loud", "gain = 41\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: gain needs a number from -20 to 40 (dB)" },
    { "bars that point to the other side", "look = voice\nbars = in\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB voice in on: " },
    { "another look", "look = round\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: look is \"porthole\" or \"voice\"" },
    { "a name with a dot", "name = a.b\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: name takes letters, digits and \"-\", at most 30" },
    { "a name that ends with -", "name = a-\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: name takes letters, digits and \"-\", at most 30" },
    { "another keyboard", "keyboard = de\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; keyboard DE" },
    { "a keyboard that Circle has not", "keyboard = TH\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: keyboard is US, UK, DE, ES, FR, IT or DV (Dvorak)" },
    { "no keyboard", "keyboard =\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: keyboard is US, UK, DE, ES, FR, IT or DV (Dvorak)" },
    { "the HAT", "microphone = HAT\nspeech = off\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; microphone 2; speech off" },
    { "another microphone", "microphone = samson\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: microphone is \"auto\", \"usb\" or \"hat\"" },
    { "it speaks", "voice = jack\nvoice = Off\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; voice 0" },
    { "it speaks elsewhere", "voice = loud\nvoice = home\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: voice is \"off\", \"jack\", \"home\" or \"hat\"; voice 2" },
    { "it speaks at the HAT", "voice = hat\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; voice 3" },
    { "nobody comes in with ssh", "ssh_key =\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "a key for ssh, as ssh-keygen writes it", "ssh_key = ssh-ed25519 " KEY " me@laptop\r\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; ssh me@laptop " KEY_IS },
    { "four, with names of all kinds", "ssh_key=ssh-ed25519 " KEY "\nssh_key = \t ssh-ed25519 \t " KEY "  a b  \nssh_key = ssh-ed25519 " KEY " \xe0\xb8\x81\x1b[2J\n"
      "ssh_key = ssh-ed25519 " KEY " 1234567890123456789012345678901234567890",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; ssh key 1 " KEY_IS "; ssh a b " KEY_IS "; ssh ??[2J " KEY_IS "; ssh 1234567890123456789012345678901 " KEY_IS },
    { "a name in Thai: one sign for each letter, and none of them can be read", "ssh_key = ssh-ed25519 " KEY " \xe0\xb8\x93\xe0\xb8\xb1\xe0\xb8\x90@\xe0\xb8\x9a\xe0\xb9\x89\xe0\xb8\xb2\xe0\xb8\x99\n"
      "ssh_key = ssh-ed25519 " KEY " maew@\xe0\xb8\x9a\xe0\xb9\x89\xe0\xb8\xb2\xe0\xb8\x99\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; ssh key 1 " KEY_IS "; ssh maew@???? " KEY_IS },
    { "a fifth one", "ssh_key = ssh-ed25519 " KEY " a\nssh_key = ssh-ed25519 " KEY " b\nssh_key = ssh-ed25519 " KEY " c\nssh_key = ssh-ed25519 " KEY " d\nssh_key = ssh-ed25519 " KEY " e\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 5: ssh_key is one too many: there is room for 4; ssh a " KEY_IS "; ssh b " KEY_IS "; ssh c " KEY_IS "; ssh d " KEY_IS },
    { "a key of another kind", "ssh_key = ecdsa-sha2-nistp256 AAAAE2VjZHNhLXNoYTItbmlzdHAyNTYAAAAIbmlzdHAyNTYAAABBBD/rPJHzshrqllj3v4iOpYSfMrKWkmoVXRIsN/6kEVklLWPlTerAEojGNIol3A5sT34XUKIwxInqSjBTt6WjeM0= me\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: ssh_key needs a key that begins with ssh-ed25519. \"ssh-keygen -t ed25519\" makes one" },
    { "a file with the secret half", "ssh_key = " BEGIN "\n" SECRET "\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: ssh_key is the secret half of a key. Here goes the line in the file .ssh/id_ed25519.pub" },
    { "and its last line, which has a \"=\"", "QyNTUxOQAAACBvbWUAdw==\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: sets something that this system does not know" },
    { "nobody gets it", "send_to =\nspeech = on\n", "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: " },
    { "three computers", "send_to = mac http://192.168.7.20:8000\nsend_to=gpu \t HTTP://box.lab/\nsend_to = pi-5  http://a-b:65535/a?b=c&d\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: ; to mac [192.168.7.20] 8000 /v1/audio/transcriptions"
      "; to gpu [box.lab] 80 /v1/audio/transcriptions; to pi-5 [a-b] 65535 /a?b=c&d" },
    { "a fourth computer, and one that moved", "send_to = a http://a\nsend_to = b http://b\nsend_to = c http://c\nsend_to = b http://bb/x\nsend_to = d http://d\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 5: send_to is one too many: there is room for 3"
      "; to a [a] 80 /v1/audio/transcriptions; to b [bb] 80 /x; to c [c] 80 /v1/audio/transcriptions" },
    { "https", "send_to = mac https://mac/\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: send_to takes only http://, not https://" },
    { "a country in words", "wifi_country = Thailand\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: wifi_country needs two letters, for example TH" },
    { "half a country", "wifi_country = T@\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: flow.txt, line 1: wifi_country needs two letters, for example TH" },
    { "a setting of something else", "a_very_long_name_that_nobody_knows = secret\n",
      "wifi [] [] [] name flow 1280x720 60 fps 0 dB porthole in on: "
      "flow.txt, line 1: a_very_long_name_tha sets something that this system does not know" },
};

static const char *const no_address[] = {                      // each is refused, and nothing gets sent anywhere
    "mac", "http://mac", "mac mac", "mac http:", "mac http:/", "mac http://", "mac http:///x", "mac http://:80", "mac http://a:", "mac http://a:0", "mac http://a:65536",
    "mac http://a:80x", "mac http://a:-1", "mac http://a b", "mac http://a/ b", "mac http://a/\x7f", "mac http://a/\xe0\xb8\x81", "mac http://u@a", "mac http://u:p@a/", "mac http:x/a",
    "m.c http://a", "a-name-of-16-let http://a", "mac http://-a", "mac http://a_b", "mac ftp://a", "mac file:///a",
    "mac http://1234567890123456789012345678901234567890123456789012345678901234/",
    "mac http://a/12345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890",
};

static void check(bool right, const char *what)
{
    printf("%s %s\n", right ? "ok" : "FAILED", what);
    failed |= !right;
}

static void numbers(void)
{
    static const char *const wrong[] = { "", "x", "3x", " 3", "-", "+3", "10", "0", "4294967297", "99999999999999999999" };
    int v = 7;
    bool any = false;
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; i++) any |= number_read(wrong[i], 1, 9, &v);
    check(!any && v == 7, "what is no number, or too low or high, changes nothing");
    check(number_read("9", 1, 9, &v) && v == 9, "the highest number");
    check(number_read("-9", -9, 9, &v) && v == -9, "the lowest number, below 0");
}

static void addresses(void)
{
    for (size_t i = 0; i < sizeof no_address / sizeof *no_address; i++) {
        char file[300];
        struct settings s;
        int n = snprintf(file, sizeof file, "send_to = %s\n", no_address[i]);
        settings_read(&s, file, (size_t)n);
        if (*s.send_to[0].name || strncmp(s.error, "flow.txt, line 1: send_to ", 26)) printf("%s: [%s] [%s]\n", no_address[i], s.send_to[0].host, s.error), failed = 1;
    }
    check(!failed, "what is no name with an address is refused, and nothing gets sent anywhere");
}

static void ssh_keys(void)
{
    static const char good[] = KEY;
    struct settings s;
    char file[300];
    int taken = 0;
    for (size_t i = 0; i < sizeof good - 1; i++)               // too short, a character too much, one that is none, another kind in the digits
        for (int way = 0; way < 4; way++) {
            const int digit = i < 25 ? 'A' + (good[i] == 'A') : '-';
            int n = way == 0 ? snprintf(file, sizeof file, "ssh_key = ssh-ed25519 %.*s", (int)i, good) :
                    way == 1 ? snprintf(file, sizeof file, "ssh_key = ssh-ed25519 %.*sA%s", (int)i, good, good + i) :
                    way == 2 ? snprintf(file, sizeof file, "ssh_key = ssh-ed25519 %.*s=%s", (int)i, good, good + i + 1) :
                               snprintf(file, sizeof file, "ssh_key = ssh-ed25519 %.*s%c%s", (int)i, good, digit, good + i + 1);
            settings_read(&s, file, (size_t)n);
            taken += s.ssh_keys || strncmp(s.error, "flow.txt, line 1: ssh_key is broken", 35);
        }
    check(!taken, "a broken key for ssh lets nobody in");
}

static struct settings of(const char *file) { struct settings s; memset(&s, 0xa5, sizeof s); settings_read(&s, file, strlen(file)); return s; }

static void who_may_update(void)                               // update_key, the one line that lets somebody bring a new system
{
    #define OTHER "AAAAC3NzaC1lZDI1NTE5AAAAIBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB"
    #define ALSO(c) "ssh_key = ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" c "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA x\n"
    struct settings s = of("ssh_key = ssh-ed25519 " KEY " me\n");
    check(s.ssh_keys == 1 && !s.ssh_key[0].update && !*s.error, "who has a line ssh_key may not update");
    s = of("update_key = ssh-ed25519 " KEY " me\n");
    check(s.ssh_keys == 1 && s.ssh_key[0].update && !strcmp(s.ssh_key[0].name, "me"), "who has the line update_key may, and gets the shell");
    s = of("update_key =\nssh_key =\n");
    check(!s.ssh_keys && !*s.error, "two empty lines: nobody, and nothing is wrong");
    s = of("ssh_key = ssh-ed25519 " KEY " me\nupdate_key = ssh-ed25519 " KEY " me\n");
    struct settings t = of("update_key = ssh-ed25519 " KEY " me\nssh_key = ssh-ed25519 " KEY " me\n");
    check(s.ssh_keys == 1 && s.ssh_key[0].update && t.ssh_keys == 1 && t.ssh_key[0].update && !*s.error && !*t.error, "one key in both lines, in any order: it is there once, and may update");
    s = of("update_key = ssh-ed25519 " KEY " me\nupdate_key = ssh-ed25519 " OTHER " you\n");
    check(s.ssh_keys == 1 && !strcmp(s.ssh_key[0].name, "me") && strstr(s.error, "line 2: update_key is one too many: there is room for 1"), "a second update_key is refused");
    s = of(ALSO("B") ALSO("C") ALSO("D") ALSO("E") "update_key = ssh-ed25519 " KEY " me\n" ALSO("F"));
    int may = 0;
    for (int i = 0; i < s.ssh_keys; i++) may += s.ssh_key[i].update;
    check(s.ssh_keys == 5 && may == 1 && s.ssh_key[4].update && strstr(s.error, "line 6: ssh_key is one too many: there is room for 4"), "four for the shell and one more to update, and a fifth is refused");
    static struct settings all;                                // here the sanitizer sees whoever writes behind its end
    const char *seven = "update_key = ssh-ed25519 " KEY " me\n" ALSO("B") "update_key = ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIBAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA you@b-laptop\n"
                        ALSO("C") ALSO("D") ALSO("E") "ssh_key = ssh-ed25519 " OTHER " a-name-that-is-long-enough\n";
    settings_read(&all, seven, strlen(seven));
    check(all.ssh_keys == 5 && all.ssh_key[0].update && !all.ssh_key[1].update && strstr(all.error, "line 3: update_key is one too many: there is room for 1"),
          "a second update_key that is there as an ssh_key already is refused as well, and no key gets written behind the last place");
    s = of("update_key = -----BEGIN OPENSSH PRIVATE KEY-----\n");
    check(!s.ssh_keys && strstr(s.error, "update_key is the secret half"), "the secret half of a key is no update_key");
}

static void usb_speed(void)
{
    struct settings full = of("usb = full\n"), fast = of("usb = fast\n"), none = of("name = x\n"), wrong = of("usb = 480\n");
    check(!full.usb_fast && fast.usb_fast && !none.usb_fast && !*full.error && !*fast.error, "usb: full, fast, and full if nobody says anything");
    check(!wrong.usb_fast && strstr(wrong.error, "usb is \"full\" or \"fast\""), "anything else is an error, and leaves it at full");
}

static void on_the_screen(void)
{
    static const struct { const char *line, *shown; } lines[] = {      // NULL: all of it
        { "wifi_password = starry-night-7", "wifi_password" }, { "  \tWIFI_Password=starry-night-7", "  \tWIFI_Password" },
        { "\xef\xbb\xbfwifi_password = starry-night-7", "\xef\xbb\xbfwifi_password" }, { "\fwifi_password = starry-night-7", "\fwifi_password" },
        { "#wifi_password = starry-night-7", "#wifi_password" }, { "## wifi_password = starry-night-7", "## wifi_password" },
        { "wifi_pasword = starry-night-7", "wifi_pasword" }, { "wifi-password = starry-night-7", "wifi-password" },
        { "wfi_passwort = starry-night-7", "wfi_passwort" }, { "wifi password = starry-night-7", "wifi" }, { "psk=\"starry-night-7\"", "psk" },
        { "wifi_password starry-night-7", "wifi_password" }, { "wifi_password: starry=night=7", "wifi_password" }, { "Password starry-night-7", "Password" },
        { "# \xe0\xb8\xa3\xe0\xb8\xab\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x9c\xe0\xb9\x88\xe0\xb8\xb2\xe0\xb8\x99: starry-night-7",
          "# \xe0\xb8\xa3\xe0\xb8\xab\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x9c\xe0\xb9\x88\xe0\xb8\xb2\xe0\xb8\x99" },
        { "wifi_name = Moon wifi_password = starry-night-7", "wifi_name = Moon wifi_password" }, { "- wifi_password: starry-night-7", "- wifi_password" },
        { "name = flow, password = starry-night-7", "name = flow, password" }, { "send_to = mac http://192.168.7.20/v1?key=starry-night-7", "send_to = mac http://192.168.7.20/v1?key" },
        { "wifi_name = Moon, wifi_password: starry-night-7", "wifi_name = Moon, wifi_password" }, { "name = flow, secret = starry-night-7", "name = flow, secret" },
        { "send_to = mac http://192.168.7.20/v1?token=starry-night-7", "send_to = mac http://192.168.7.20/v1?token" }, { "send_to = mac http://192.168.7.20:6414/v1", NULL },
        { "wifi_password = ", NULL }, { "wifi_password", NULL }, { "", NULL }, { "wifi_name = Moon", NULL }, { "\xef\xbb\xbfwifi_name = Moon", NULL },
        { "wifi_country = TH", NULL }, { "ssh_key = ssh-ed25519 " KEY " me", NULL }, { "# ssh_key = ssh-ed25519 AAAA", NULL }, { "keyboard = DE", NULL }, { "# keyboard = DE", NULL }, { "send_to = mac http://192.168.7.20:8000", NULL },
        { SECRET, "" }, { "  " SECRET " ", "" }, { "# " SECRET, "#" }, { "ssh_key = " SECRET, "ssh_key" }, { "ssh_key=" SECRET, "ssh_key" },
        { BEGIN, NULL }, { "ssh_key = " BEGIN " " SECRET " x", "ssh_key = " BEGIN },
        { "ssh_key = ssh-ed25519 " SECRET " me", "ssh_key = ssh-ed25519" }, { "QyNTUxOQAAACBvbWUAdw==", "" }, { "name = " SECRET, "name" },
        { "ssh-ed25519 " KEY " me", NULL }, { "  # ssh_key=ssh-rsa " KEY, NULL }, { "ssh_key = " KEY, "ssh_key" }, { "send_to = a http://blackbox/v1/audio/transcriptions/for/me/7", NULL },
        { "1f0c2ab3489d5e6f7a8b9c0d1e2f3a4b5c6d7e8f", NULL }, { "arm_64bit=1", NULL }, { "x=1, y = 2 = z", NULL }, { "= = =", NULL }, { "# The password is that of a WPA2 network. No password: an open network.", NULL },
    };
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        size_t n = strlen(lines[i].line), wanted = lines[i].shown ? strlen(lines[i].shown) : n;
        char *line = memcpy(malloc(n + !n), lines[i].line, n);         // without a 0 at its end
        size_t got = settings_shown(line, n);
        if (got != wanted) printf("%s: shows \"%.*s\"\n", lines[i].line, (int)got, line), failed = 1;
        free(line);
    }
    check(!failed, "no password gets shown, not even in a line that is switched off or has a typing error; everything else is");

    static const char *const ours[] = { "card/flow.txt", "LICENCES.md" };
    for (size_t i = 0; i < 2; i++) {
        static char file[65536];
        char name[300];
        snprintf(name, sizeof name, "%.*s../%s", (int)(strrchr(__FILE__, '/') + 1 - __FILE__), __FILE__, ours[i]);
        FILE *f = fopen(name, "rb");
        size_t n = f ? fread(file, 1, sizeof file, f) : 0, hidden = 0;
        if (f) fclose(f);
        for (size_t at = 0, next; at < n; at += next) {
            size_t length = line_end(file + at, n - at, &next);
            hidden += settings_shown(file + at, length) < length;
        }
        check(n > 1000 && !hidden, i ? "and our LICENCES.txt" : "our own flow.txt can be read completely");
    }
}

static void line_ends(void)
{
    static const char file[] = "one\ntwo\r\nthree\rfour\n\r\n\r\rend";
    static const char *const wanted[] = { "one", "two", "three", "four", "", "", "", "end" };
    size_t i = 0, next;
    bool right = true;
    for (size_t at = 0, n = sizeof file - 1; at < n; at += next, i++) {
        size_t length = line_end(file + at, n - at, &next);
        right = right && i < 8 && length == strlen(wanted[i]) && !memcmp(file + at, wanted[i], length);
    }
    check(right && i == 8, "LF, CR LF or CR ends a line");
}

// What net-boot-pi has on its card: only its Wi-Fi is for us
static void of_the_loader(void)
{
    static const char ours[] = "wifi_name = mine\nwifi_password = my password\nwifi_country = DE\nname = orb\nusb = fast\n";
    static const struct { const char *what, *file, *wanted; bool there; size_t n; } boot[] = {
        { "nothing filled in", "server = 10.0.5.2\r\nkey =\r\nwifi_name =\r\nwifi_password =\r\nwifi_country = TH\r\n", "[mine] [my password] [DE] orb: ", false },
        { "a network with its password", "\xef\xbb\xbf# x\r\nserver = 10.0.5.2\r\nusb = slow\r\nname = other\r\n\twifi_name = Moon \r\nWIFI_password = \"stars and sky \"\r\nwifi_country = TH\r\n",
          "[Moon] [stars and sky ] [TH] orb: ", true },
        { "an open one: our password is not for that", "wifi_name = Moon\n", "[Moon] [] [DE] orb: ", true },
        { "a password that is too short stays out of the log", "server =\nwifi_name = Moon\nwifi_password = secret\n",
          "[Moon] [] [DE] orb: boot.txt, line 3: wifi_password needs a password of 8 to 63 characters", true },
        { "a password without a name changes nothing", "wifi_password = stars and sky\n", "[mine] [my password] [DE] orb: boot.txt has a wifi_password, but no wifi_name", false },
        { "lines that are switched off, and others that look like it", "#wifi_name = a\n# wifi_name = b\nmy wifi_name = c\nwifi\nwifi_\n", "[mine] [my password] [DE] orb: ", false },
        { "a setting of the loader that we do not know", "wifi_channel = 11\nwifi_name = Moon\n", "[Moon] [] [DE] orb: boot.txt, line 1: wifi_channel sets something that this system does not know", true },
        { "not plain text", "w\0i\0f\0i\0", "[mine] [my password] [DE] orb: boot.txt is not plain text: save it as UTF-8", false, 8 },
        { "an empty file", "", "[mine] [my password] [DE] orb: ", false },
    };
    for (size_t i = 0; i < sizeof boot / sizeof *boot; i++) {
        char got[400];
        struct settings s = of(ours);
        const bool there = settings_wifi(&s, "boot.txt", boot[i].file, boot[i].n ? boot[i].n : strlen(boot[i].file));
        snprintf(got, sizeof got, "[%s] [%s] [%s] %s: %s", s.wifi_name, s.wifi_password, s.wifi_country, s.name, s.error);
        const bool right = there == boot[i].there && !strcmp(got, boot[i].wanted) && s.usb_fast;
        if (!right) printf("%d %s\n", there, got);
        check(right, boot[i].what);
    }
    struct settings s = of("fps = x\n");
    settings_wifi(&s, "boot.txt", "wifi_name = Moon\nwifi_country = x\n", 34);
    check(!strncmp(s.error, "flow.txt, line 1: fps", 21) && !strcmp(s.wifi_name, "Moon"), "of two mistakes the first one is told");
}

int main(int argc, char **argv)
{
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        struct settings s;
        char got[1000];
        size_t n = files[i].n ? files[i].n : files[i].file ? strlen(files[i].file) : 0;
        if (argc > 1) {
            snprintf(got, sizeof got, "%s/settings-%zu", argv[1], i);
            FILE *f = fopen(got, "wb");
            if (!f) return perror(got), 1;
            if (n) fwrite(files[i].file, 1, n, f);
            fclose(f);
            continue;
        }
        char *file = files[i].file ? memcpy(malloc(n + !n), files[i].file, n) : NULL;                   // without a 0 at its end
        memset(&s, 0xa5, sizeof s);
        settings_read(&s, file, n);
        free(file);
        snprintf(got, sizeof got, "wifi [%s] [%s] [%s] name %s %dx%d %d fps %d dB %s %s %s: %s", s.wifi_name, s.wifi_password, s.wifi_country, s.name,
                 s.width, s.height, s.fps, s.gain, s.voice ? "voice" : "porthole", s.outward ? "out" : "in", s.words ? "on" : "off", s.error);
        if (strcmp(s.keyboard, "US")) snprintf(got + strlen(got), sizeof got - strlen(got), "; keyboard %.3s", s.keyboard);
        if (s.microphone) snprintf(got + strlen(got), sizeof got - strlen(got), "; microphone %d", s.microphone);
        if (s.says != VOICE_JACK) snprintf(got + strlen(got), sizeof got - strlen(got), "; voice %d", s.says);
        if (!s.speech) snprintf(got + strlen(got), sizeof got - strlen(got), "; speech off");
        for (int k = 0; k < 3; k++) {
            const struct recipient *r = &s.send_to[k];
            if (*r->name) snprintf(got + strlen(got), sizeof got - strlen(got), "; to %s [%s] %d %s", r->name, r->host, r->port, r->path);
        }
        for (int k = 0; k < s.ssh_keys; k++) {
            snprintf(got + strlen(got), sizeof got - strlen(got), "; ssh %s ", s.ssh_key[k].name);
            for (int b = 0; b < 32; b++) snprintf(got + strlen(got), sizeof got - strlen(got), "%02x", s.ssh_key[k].key[b]);
        }
        if (!strcmp(got, files[i].wanted)) printf("ok %s\n", files[i].what);
        else printf("FAILED %s:\n  got    %s\n  wanted %s\n", files[i].what, got, files[i].wanted), failed = 1;
    }
    if (argc == 1) numbers(), addresses(), ssh_keys(), who_may_update(), usb_speed(), on_the_screen(), line_ends(), of_the_loader();
    return failed;
}
