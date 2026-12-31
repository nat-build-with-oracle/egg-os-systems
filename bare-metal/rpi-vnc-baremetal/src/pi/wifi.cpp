// Wi-Fi, the only network of a Raspberry Pi 3 Model A+: the chip (its driver is Circle's, which has it from Plan 9) and the keys
// (wpa_supplicant). Only WPA2, with a password.
#include "pi.h"
#include <SDCard/emmc.h>
#include <circle/interrupt.h>
#include <circle/net/netsubsystem.h>
#include <circle/sched/scheduler.h>
#include <circle/timer.h>
#include <fatfs/ff.h>
#include <string.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

extern "C" int pbkdf2_sha1(const char *passphrase, const u8 *ssid, size_t ssid_len, int iterations, u8 *buf, size_t buflen);
extern "C" int wpa_driver_circle_knows_country(const char *two_letters);
extern "C" int ether4330silent;                                 // the chip has worked, and does not answer any more
const char *wpa_supplicant_status(int *freq, int *level, int *failures, int *seen, int *wpa2);

#define FIRMWARE "SD:/firmware/"                               // the program of the chip: on the card beside ours, and not in it

static struct settings conf;
static enum wifi state = WIFI_STARTS;
static bool joins;                                             // wpa_supplicant works
static uint32_t began;

static bool has_files(void)
{
    static const char *const files[] = { FIRMWARE "brcmfmac43455-sdio.bin", FIRMWARE "brcmfmac43455-sdio.txt", FIRMWARE "brcmfmac43455-sdio.clm_blob" };
    FILINFO info;
    for (const char *file : files)
        if (f_stat(file, &info) != FR_OK || !info.fsize) return false;
    return true;
}

size_t wifi_card(char *to, size_t size, bool *found)
{
    static FATFS files;
    static CEMMCDevice card(CInterruptSystem::Get(), CTimer::Get());
    FIL f;
    UINT n = 0;
    *found = false;
    if (!card.Initialize() || f_mount(&files, "SD:", 1) != FR_OK) say("card: it cannot be read");
    else if (f_open(&f, "SD:/vnc.txt", FA_READ) == FR_OK) {
        *found = f_read(&f, to, size, &n) == FR_OK;
        f_close(&f);
    }
    return n;
}

// What wpa_supplicant wants to know. Name and key are in hexadecimal digits, so any character may be in them.
static void configuration(char *to, size_t size)
{
    char name[65] = "", key[65];
    const size_t n = strlen(conf.wifi);
    for (size_t i = 0; i < n; i++) text(name + 2 * i, 3, "%02x", (u8)conf.wifi[i]);
    if (strlen(conf.wifi_password) == 64) {
        memcpy(key, conf.wifi_password, sizeof key);
    } else {
        u8 k[32];
        pbkdf2_sha1(conf.wifi_password, (const u8 *)conf.wifi, n, 4096, k, sizeof k);
        for (size_t i = 0; i < sizeof k; i++) text(key + 2 * i, 3, "%02x", k[i]);
    }
    // scan_ssid: calls it by its name, because some networks hide that
    text(to, size, "country=%s\nnetwork={\nssid=%s\nscan_ssid=1\npsk=%s\nproto=WPA2\nkey_mgmt=WPA-PSK\n}\n", conf.wifi_country, name, key);
}

class Air : public CTask
{
public:
    Air(void) { SetName("wifi"); }
    void Run(void) override
    {
        if (!has_files()) {
            state = WIFI_NO_FILES;
            return;
        }
        auto chip = new CBcm4343Device(FIRMWARE);
        // It tries this again and again, until the chip works
        if (!chip->Initialize() || !net_use(NetDeviceTypeWLAN)) {
            state = WIFI_NO_CHIP;
            return;
        }
        static char text[300];                                 // read when the task of wpa_supplicant begins
        configuration(text, sizeof text);
        (new CWPASupplicant(text))->Initialize();
        joins = true;
    }
};

bool wifi_country(const char *two_letters) { return wpa_driver_circle_knows_country(two_letters); }

void wifi_start(const struct settings *s)
{
    conf = *s;
    began = now();
    if (*conf.wifi) new Air;
}

enum wifi wifi_state(void)
{
    static bool looks;                                         // for the network
    static uint32_t since;
    if (!joins) return state == WIFI_STARTS && now() - began > 10000 ? state = WIFI_NO_CHIP : state;
    if (ether4330silent) {
        looks = false;
        return state = WIFI_NO_CHIP;
    }
    int mhz, dbm, refused, seen, wpa2;
    const char *s = wpa_supplicant_status(&mhz, &dbm, &refused, &seen, &wpa2);
    if (!strcmp(s, "COMPLETED")) {
        looks = false;
        if (state != WIFI_JOINED) say("Wi-Fi: joined, %d MHz, %d dBm", mhz, dbm);
        return state = WIFI_JOINED;
    }
    if (refused) return state = WIFI_REFUSED;
    if (strcmp(s, "SCANNING") && strcmp(s, "DISCONNECTED") && strcmp(s, "INACTIVE") && strcmp(s, "OFF")) {
        looks = false;
        return state = WIFI_JOINS;
    }
    if (!looks) looks = true, since = now();
    if (state != WIFI_NOT_THERE && state != WIFI_NOT_WPA2 && now() - since < 12000) return state = WIFI_LOOKS;
    if (wpa2) return state = WIFI_LOOKS;                       // it is there now, or was a moment ago: it gets joined next, or forgotten
    return state = seen ? WIFI_NOT_WPA2 : WIFI_NOT_THERE;
}
