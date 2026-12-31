// The Pi's half of WebRTC: packets from a browser go in, packets for it come out, and between them are a data channel, a picture and a sound.
// There is no network in here, no clock and no waiting: the caller moves the packets and says how late it is. So the same file runs on any
// computer against a real browser, and on a Pi without an operating system.
//
// What the browser and the Pi have to know of each other first (names, passwords, fingerprints) goes another way: the page takes it out of the
// browser's offer, brings it here as a struct rtc_offer, and writes the answer for its browser out of a struct rtc_answer (page/pi.js). After that
// everything is direct. Until the browser has proved with its key that it is the one of the offer, all bytes come from a stranger. Whatever they are, the
// worst that happens is RTC_GONE.
//
// How to use it: rtc_new(), rtc_start() for each offer, then rtc_packet() for each packet and rtc_tick() every 10 to 50 ms, until the state is RTC_GONE.
#ifndef RTC_H
#define RTC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// PACKET: the longest one that we take, MTU: that we send. PIECE: so much of a message we put in one, THEIRS: the other side at most. MESSAGE: the longest one
// that a browser may send us. PIECES: so many wait for the other side, or for one that is missing. AGAIN: so many packets of the picture are kept, in case the
// browser asks for one. WIDE: struct rtc_answer
enum { RTC_PACKET = 1500, RTC_MTU = 1200, RTC_PIECE = 1120, RTC_THEIRS = 1440, RTC_MESSAGE = 16384, RTC_PIECES = 64, RTC_AGAIN = 256, RTC_WIDE = 0x0722 };

struct rtc_address { uint8_t ip[4]; uint16_t port; };          // of the browser, as the network has told it

struct rtc_offer {                                             // what the page has found in the offer of its browser
    char name[260], password[260];                             // a=ice-ufrag, a=ice-pwd: at most 256 letters each, RFC 8839 section 5.4
    uint8_t fingerprint[32];                                   // a=fingerprint:sha-256
    int picture, sound;                                        // the numbers that it has for H.264 (packetization-mode=1) and for the sound: 0 is G.711 µ-law, 9 is G.722. -1: it wants none
    bool wide;                                                 // whoever calls rtc_start says so: I can do G.722 (g722.h). If not, 9 becomes 0
};
struct rtc_answer {                                            // and what the page needs to write the answer
    char name[9], password[33], fingerprint[96];               // the last one as it stands there: "AB:CD:..."
    uint32_t picture, sound;                                   // the numbers (SSRC) of our two streams The second half of that of the sound is RTC_WIDE, if it is G.722
};

struct rtc_io {                                                // what the caller does for us. Nothing of it may call rtc_... for the same connection, but rtc_say()
    void *user;
    void (*send)(void *user, const struct rtc_address *to, const uint8_t *packet, size_t n);
    int (*random)(void *user, uint8_t *to, size_t n);          // real random numbers. 0: it went well
    void (*opened)(void *user, const char *label);             // the data channel is there. NULL: nobody wants to know that, here and below
    void (*message)(void *user, const uint8_t *data, size_t n, bool text);         // it lies there only during this call
    void (*whole)(void *user);                                 // the browser needs a whole picture (a key frame), not only what has changed
    void (*sound)(void *user, const uint8_t *data, size_t n, uint32_t stamp);      // from its microphone, as it has packed it
};

struct rtc_host;                                               // the key with which this Pi proves that it is the one of the answer. Made anew at each start
struct rtc_host *rtc_host_new(int (*random)(void *user, uint8_t *to, size_t n), void *user);                // NULL: there is no room, or no luck
void rtc_host_free(struct rtc_host *h);

struct rtc;
struct rtc *rtc_new(const struct rtc_host *h, const struct rtc_io *io);            // one connection. NULL: there is no room
void rtc_free(struct rtc *r);                                  // nothing of its keys stays in the memory

enum rtc_state {
    RTC_NOTHING,                                               // no offer yet
    RTC_WAITS,                                                 // for the browser to find us
    RTC_FOUND,                                                 // it knows our password, and now proves its key
    RTC_SECURE,                                                // picture and sound can go
    RTC_OPEN,                                                  // the data channel, too
    RTC_GONE,                                                  // it is over, and rtc_why() knows why. rtc_start() begins again
};

bool rtc_start(struct rtc *r, const struct rtc_offer *offer, struct rtc_answer *answer, uint32_t ms);        // false: that is no offer, or there is no room
// Is this packet for this connection? Several of them can share one port
bool rtc_mine(const struct rtc *r, const struct rtc_address *from, const uint8_t *packet, size_t n);
void rtc_packet(struct rtc *r, const struct rtc_address *from, const uint8_t *packet, size_t n, uint32_t ms);
void rtc_tick(struct rtc *r, uint32_t ms);
enum rtc_state rtc_state(const struct rtc *r);
const char *rtc_why(const struct rtc *r);
void rtc_hang_up(struct rtc *r, const char *why);

bool rtc_say(struct rtc *r, const void *data, size_t n, bool text, uint32_t ms);   // over the data channel. false: it is not open, or there is no room now
// A picture as an H.264 encoder writes it: parts with 00 00 01 or 00 00 00 01 before each. stamp: its time, 90000 a second
void rtc_picture(struct rtc *r, const uint8_t *data, size_t n, uint32_t stamp, uint32_t ms);
void rtc_sound(struct rtc *r, const uint8_t *data, size_t n, uint32_t stamp, uint32_t ms);                    // one packet of it, 20 ms. stamp: the number of its first sample

struct rtc_count { uint32_t packets, bytes, again, lost, rtt_ms, whole; };         // of the picture. again: sent a second time. lost: of 256, as the browser counts
void rtc_counted(const struct rtc *r, struct rtc_count *c);

#ifdef __cplusplus
}
#endif
#endif
