// The Wi-Fi stick as the way into the network. The chip and the air: ralink*.cpp of ../../flow-os-pi. The keys: wpa_supplicant. Made from its wifi.cpp
#include "wifi.h"
#include "pi.h"
#include "ralink.h"
#include <circle/sched/task.h>
#include <string.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

extern "C" int pbkdf2_sha1(const char *passphrase, const u8 *ssid, size_t ssid_len, int iterations, u8 *buf, size_t buflen);
extern "C" int wpa_driver_circle_knows_country(const char *two_letters);
const char *wpa_supplicant_status(int *freq, int *level, int *failures, int *seen, int *wpa2);

char *wifi_program;
static CNetSubSystem *net;
static CBcm4343Device *chip;
static const struct settings *settings;

bool wifi_plugged(void) { return stick_chip && !stick_chip->gone; }
CNetSubSystem *wifi_net(void) { return net; }

char *card_read(const char *, size_t *n)                       // the driver wants only its program, and the card has been read long ago
{
    if (!wifi_program) return NULL;
    char *copy = new char[*n = 8192];
    memcpy(copy, wifi_program, *n);
    return copy;
}

// Name and key are in hexadecimal digits: so any character may be in them, and the password itself goes no further than here
static void configuration(char *to, size_t size)
{
    char name[65], key[65];
    u8 k[32];
    const size_t n = strlen(settings->wifi_name);
    pbkdf2_sha1(settings->wifi_password, (const u8 *)settings->wifi_name, n, 4096, k, sizeof k);
    for (size_t i = 0; i < n; i++) text(name + 2 * i, 3, "%02x", (u8)settings->wifi_name[i]);
    for (size_t i = 0; i < sizeof k; i++) text(key + 2 * i, 3, "%02x", k[i]);
    // scan_ssid: calls it by its name, because some networks hide that
    text(to, size, "country=%s\nnetwork={\nssid=%s\nscan_ssid=1\npsk=%s\nproto=WPA2\nkey_mgmt=WPA-PSK\n}\n", settings->wifi_country, name, key);
    memset(k, 0, sizeof k);
    memset(key, 0, sizeof key);
}

class Open : public CTask                                      // nobody else looks after a network without a password
{
public:
    Open(void) { SetName("open"); }
    void Run(void) override
    {
        for (;; let_others(3000))
            if (!chip->IsLinkUp()) chip->JoinOpenNet(settings->wifi_name);
    }
};

const char *wifi_start(const struct settings *s)
{
    static char why[160];
    if (net) return NULL;
    settings = s;
    if (!wifi_program) return "firmware/rt2870.bin is not on the card, or damaged. The Wi-Fi stick needs it.";
    if (*s->wifi_password && !wpa_driver_circle_knows_country(s->wifi_country)) return "boot.txt on the card needs your country in two letters: wifi_country = TH";
    static bool made;
    if (!made) stick_make();
    made = true;
    *wifi_trouble = 0;
    if (!(chip = stick_look())) {
        text(why, sizeof why, "The Wi-Fi stick does not start: %s.", *wifi_trouble ? wifi_trouble : "it came out");
        return why;
    }
    auto air = new CNetSubSystem(0, 0, 0, 0, "net-boot-pi", NetDeviceTypeWLAN);
    if (!air->Initialize(FALSE)) return "The Wi-Fi does not start.";
    if (*s->wifi_password) {
        static char words[300];                                // read when the task of wpa_supplicant begins
        configuration(words, sizeof words);
        (new CWPASupplicant(words))->Initialize();
    } else {
        if (*s->wifi_country) chip->Control("country %s", s->wifi_country);
        new Open;
    }
    net = air;
    return NULL;
}

struct wifi wifi_now(void)
{
    struct wifi w = { };
    if (!net) return w;
    w.joined = net->GetNetDeviceLayer()->IsRunning();
    w.dead = wifi_plugged() && !stick_chip->ready && !stick_chip->tries;
    if (!*settings->wifi_password) return w;
    int mhz, refused, seen;
    wpa_supplicant_status(&mhz, &w.dbm, &refused, &seen, &w.wpa2);
    w.refused = refused, w.seen = seen;
    return w;
}
