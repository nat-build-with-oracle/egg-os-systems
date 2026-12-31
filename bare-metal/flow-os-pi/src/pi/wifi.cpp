// Wi-Fi: the chip (its driver is Circle's, which has it from Plan 9), the keys (wpa_supplicant), and a network of its own beside the cable.
#include "pi.h"
#include <circle/net/netsubsystem.h>
#include <circle/sched/scheduler.h>
#include <string.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

extern "C" int pbkdf2_sha1(const char *passphrase, const u8 *ssid, size_t ssid_len, int iterations, u8 *buf, size_t buflen);
const char *wpa_supplicant_status(int *freq, int *level, int *failures);
extern "C" int wpa_driver_circle_knows_country(const char *two_letters);

static CNetSubSystem *net;
CNetSubSystem *wifi_net(void) { return net && net->IsRunning() ? net : NULL; }
extern "C" char ether4330_trouble[];                          // where the chip did not go on: patches/72-wifi-waits.patch
static const char *trouble;                                    // why there is no Wi-Fi, in words

struct air wifi_air(void)
{
    struct air a = { };
    a.wanted = *settings.wifi_name;
    a.state = "OFF";
    if (!a.wanted) return a;
    a.state = trouble ? trouble : "STARTS";
    if (!net) return a;
    a.link = net_link(net);
    if (*settings.wifi_password) {
        const char *s = wpa_supplicant_status(&a.mhz, &a.dbm, &a.refused);
        a.state = !strcmp(s, "COMPLETED") ? "ASKS FOR AN ADDRESS" : !strcmp(s, "SCANNING") || !strcmp(s, "DISCONNECTED") ? "LOOKS FOR IT" : !strcmp(s, "OFF") ? "STARTS" : "JOINS";
    } else {
        a.state = a.link.up ? "ASKS FOR AN ADDRESS" : "LOOKS FOR IT";
    }
    if (*a.link.address) a.state = "CONNECTED", a.refused = 0;
    return a;
}

// What wpa_supplicant wants to know. Name and key are in hexadecimal digits: so any character may be in them
static void configuration(char *to, size_t size)
{
    char name[65], key[65];
    u8 k[32];
    size_t n = strlen(settings.wifi_name);
    pbkdf2_sha1(settings.wifi_password, (const u8 *)settings.wifi_name, n, 4096, k, sizeof k);
    for (size_t i = 0; i < n; i++) text(name + 2 * i, 3, "%02x", (u8)settings.wifi_name[i]);
    for (size_t i = 0; i < sizeof k; i++) text(key + 2 * i, 3, "%02x", k[i]);
    // scan_ssid: calls it by its name, because some networks hide that
    text(to, size, "country=%s\nnetwork={\nssid=%s\nscan_ssid=1\npsk=%s\nproto=WPA2\nkey_mgmt=WPA-PSK\n}\n", settings.wifi_country, name, key);
    memset(k, 0, sizeof k);
}

class OnBoard : public CBcm4343Device                          // steps back when there is a stick: the net subsystem takes the first one that calls itself WLAN
{
public:
    OnBoard(void) : CBcm4343Device("SD:/firmware/") { }
    TNetDeviceType GetType(void) override { return back ? NetDeviceTypeUnknown : NetDeviceTypeWLAN; }
    bool back = false;
};

class Air : public CTask
{
public:
    Air(void) { SetName("wifi"); }
    void Run(void) override
    {
        if (*settings.wifi_password && !wpa_driver_circle_knows_country(settings.wifi_country)) {              // it would refuse each try, and say nothing
            trouble = "NEEDS wifi_country IN flow.txt";
            say("wifi: flow.txt needs your country in two letters, for example wifi_country = TH (Great Britain is GB)");
            return;
        }
        stick_make();                                          // before the chip on the board: Circle hands what comes in to the one that was made last
        auto board = new OnBoard;
        CBcm4343Device *chip = board;
        bool ok;
        {
            awake stay;                                        // its program gets read from the card
            ok = card_works() && chip->Initialize();           // at once, while USB still looks what is there
            for (int i = 0; i < 100 && !usb_looked(); i++) let_others(50);
            if (auto stick = stick_look()) chip = stick, board->back = ok = true;              // a stick at the USB socket goes first
        }
        if (!ok) {
            static char why[100];
            text(why, sizeof why, "THE CHIP DOES NOT START%s%s", *ether4330_trouble ? ": " : "", ether4330_trouble);
            trouble = why;
            say("wifi: the chip does not start%s%s. Its program belongs into the folder \"firmware\" on the card. All others go on without it", *ether4330_trouble ? ": " : "", ether4330_trouble);
            return;
        }
        auto air = new CNetSubSystem(0, 0, 0, 0, settings.name, NetDeviceTypeWLAN);
        if (!air->Initialize(FALSE)) {
            trouble = "DOES NOT START";
            return;
        }
        if (*settings.wifi_password) {
            static char text[300];                             // read when the task of wpa_supplicant begins
            configuration(text, sizeof text);
            (new CWPASupplicant(text))->Initialize();
        } else {
            say("wifi: \"%s\" has no password: anybody nearby can read along", settings.wifi_name);
            if (*settings.wifi_country) chip->Control("country %s", settings.wifi_country);        // which channels it may use
        }
        net = air;
        web_start(air);
        remote_start(air);
        if (*settings.wifi_password) return;
        for (;; let_others(3000))                              // nobody else looks after an open network when it goes away and comes back
            if (!chip->IsLinkUp()) chip->JoinOpenNet(settings.wifi_name);
    }
};

void wifi_start(void)
{
    if (*settings.wifi_name) new Air;
}
