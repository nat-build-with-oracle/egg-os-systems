// A USB Wi-Fi stick with Ralink's RT3070 (148f:3070) as the network adapter: 2.4 GHz, WPA2 or open
#pragma once
#include "plan.h"
#include <circle/net/netsubsystem.h>
#include <circle/usb/usbfunction.h>

CUSBFunction *wifi_stick(CUSBFunction *f, const char *name);   // a driver for this USB device, or NULL
bool wifi_plugged(void);
extern char *wifi_program;                                     // rt2870.bin from the card, 8192 bytes, or NULL
const char *wifi_start(const struct settings *s);              // NULL, or why not. Once it has worked, the network stays, and the stick may come and go
CNetSubSystem *wifi_net(void);                                 // NULL: not started
extern char wifi_trouble[100];                                 // the first thing that the driver said since somebody emptied this

struct wifi {
    bool joined;
    bool dead;                                                 // the stick answers no more, and starting it again did not help
    int dbm;
    bool refused;                                              // the network does not take the password
    bool seen;                                                 // there is one with this name. An open one is not looked for in this way
    int wpa2;                                                  // of that one: 1 it has what we have; 0 no WPA2; -1 other ciphers; -2 it requires protected management frames
};
struct wifi wifi_now(void);
