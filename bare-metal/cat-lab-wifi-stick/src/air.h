// The way into the Wi-Fi, for somebody two metres away: which Wi-Fi is used, what it does now or what is wrong, and then the address, large.
// First as a page of its own, later as a line on the desktop.
#pragma once
#include "desktop.h"

#ifdef __cplusplus
extern "C" {
#endif

struct air {
    enum { AIR_ASKS_USB, AIR_STICK, AIR_BOARD, AIR_CABLE } way;            // still looking what is at the USB port; the stick; the chip on the board; a USB network adapter
    enum { AIR_NO_WPA2, AIR_TKIP, AIR_PROTECTED } unfit;   // for WIFI_NOT_WPA2: what we do not have in common with this network
    const char *why;                                       // what the stick's driver says when something is wrong, or empty
    bool failed;                                           // there is a stick, and it did not start
    bool late;                                             // it was plugged in when the chip on the board had the network already
    bool unused;                                           // a cable came when the Wi-Fi had the network already
    bool silent;                                           // something is at the USB port that does not even say what it is
    const char *answer;                                    // for WIFI_NO_ANSWER: what the network did instead of letting us in, or empty
    int dbm, heard;                                        // how loud the network is; how many are heard at all
    unsigned stranger;                                     // a USB device that nobody here knows, 0x148f5370: perhaps another Wi-Fi stick
};
struct air_words {
    char way[100], state[60], hint[200];                   // state: the address, when there is one
    enum trouble trouble;
    bool address, own;                                     // own: the hint is about something that no window on the desktop explains
};
// error: what is wrong in vnc.txt, or empty. waits: for how many ms we have been in the network without an address
void air_say(struct air_words *w, const char *network, const char *error, enum wifi wifi, const struct air *air, const char *address, unsigned waits);
void air_page(struct canvas *c, const struct air_words *w, unsigned ms, bool all);     // not all: only what moves
struct rect air_moves(const struct canvas *c);             // where that is
void air_line(struct canvas *c, const struct air_words *w);    // on the desktop, below its bar

#ifdef __cplusplus
}
#endif
