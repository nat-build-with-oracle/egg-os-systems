// A Wi-Fi stick with the chip RT3070 of Ralink at the USB socket. ralink.cpp is the chip itself, ralink-air.cpp what a station says and hears.
#pragma once
#include "pi.h"
#include <circle/sched/mutex.h>
#include <circle/usb/usbfunction.h>
#include <circle/usb/usbrequest.h>

class Ralink : public CUSBFunction
{
public:
    Ralink(CUSBFunction *f) : CUSBFunction(f) { }
    ~Ralink(void) override;                                    // it is unplugged: waits until nobody is in here any more
    boolean Configure(void) override;                          // only looks whether it is one

    // All of these are for tasks, and wait for the USB. False: it does not answer, or is gone
    bool start(const u8 *address);                             // its program, what the maker has measured, the registers: about 1 s. NULL: its own address
    bool tune(int channel);                                    // 1 to 14
    bool meet(const u8 *bssid, int interval, bool short_slot); // the access point that we talk to from now on; no key yet
    bool leave(void);
    bool key_ours(const u8 key[16], uint64_t number);          // number: of the last packet with it
    bool key_all(int which, const u8 key[16]);
    bool all_sent(unsigned ms);                                // waits that long at most
    int confirmed(void);                                       // so many frames since the last time. Negative: none, and so many were sent in vain

    // Without waiting. A frame has the header of 802.11 and no checksum
    enum speed { SLOW, NORMAL };                               // 1 Mbit/s, which reaches the furthest, or 12
    bool send(const void *header, unsigned hn, const void *body, unsigned n, speed s);
    bool room(void) { return !gone && put - sent < OUT; }
    void hear(void (*heard)(const u8 *frame, unsigned n, u32 flags, int dbm));             // all that has come since the last time

    volatile bool gone = false;
    bool ready = false;
    int tries = 1;                                             // so often it may still be started. One is enough, but if it has worked before there are some more
    uint32_t tried = 0;                                        // when, the last time
    bool stuck(void) const { return bad; }                     // something went wrong. Frames may still come and go, but it takes no orders any more: only start() helps
    int inside = 0;                                            // tasks that use it
    u8 mac[6] = { };

private:
    // registers. The first thing that goes wrong sets bad, and nothing reaches the chip any more until somebody has looked at it
    bool ask(u8 type, u8 request, u16 value, u16 index, void *data, unsigned n);
    void write_all(u16 reg, const void *from, unsigned n);
    void write(u16 reg, u32 value);
    u32 read(u16 reg);
    void change(u16 reg, u32 off, u32 on) { write(reg, (read(reg) & ~off) | on); }
    void clear(u16 reg, unsigned n);
    bool wait(u16 reg, u32 bits, bool set, int tries, unsigned ms);
    void command(u8 what, u16 arg);
    u16 rom(int word);                                         // 16 bits that the maker has written down
    void bbp(u8 reg, u8 value);
    u8 bbp(u8 reg);
    void rf(u8 reg, u8 value, bool even_if_same = false);
    u8 rf(u8 reg);
    void rf_change(u8 reg, u8 off, u8 on) { rf(reg, (rf(reg) & ~off) | on); }

    bool load(void);
    void read_rom(void);
    bool bbp_start(void);
    void rf_start(void);
    void filter(void);
    bool open(void);

    enum { IN = 8, IN_SIZE = 4096, OUT = 16, OUT_SIZE = 1728 };
    void listen(void);
    void next(void);
    static void came(CUSBRequest *r, void *, void *me);        // both in an interrupt
    static void went(CUSBRequest *r, void *, void *me);

    CUSBEndpoint *from = NULL, *to = NULL;
    CMutex mine;                                               // for sequences that belong together
    u8 *box = NULL;                                            // 64 bytes for the requests
    bool bad = false;
    u16 count = 0;                                             // of the frames, in their headers
    CSpinLock lock;                                            // for the two rings
    u8 *in = NULL, *out = NULL;
    volatile unsigned got[IN] = { }, length[OUT] = { };
    volatile unsigned came_in = 0, taken = 0, put = 0, sent = 0;
    volatile bool listening = false, sending = false;

    int revision = 0;
    bool efuse = false, empty = false, lna_outside = false;
    int block = -1;                                            // of the efuses that is in words
    u32 words[4] = { };
    int senders = 1, receivers = 1, radio = 0;
    u8 power1[14] = { }, power2[14] = { }, offset = 0, mixer = 0, lna = 0, narrow = 0x1f, leds = 1;
    s8 rssi = 0;
    u16 led[3] = { 0x5555, 0x2221, 0x5627 };
    u32 power[5] = { };
    struct { u8 reg, value; } own[8] = { };                    // of the baseband
    u8 rf_is[32] = { };
    u32 rf_known = 0;                                          // a bit for each
};

struct its {                                                   // for one task at a time, until the end of the block
    its(CMutex &m) : mutex(m) { mutex.Acquire(); }
    ~its(void) { mutex.Release(); }
    CMutex &mutex;
};

extern Ralink *stick_chip;                                     // the one that is plugged in, or NULL
extern bool stick_too_late;                                    // the network has the chip on the board already, and does not change over

// While one of these lives, the stick does not vanish under its user's hands
struct holds {
    holds(void) : c(stick_chip && !stick_chip->gone ? stick_chip : NULL) { if (c) c->inside++; }
    ~holds(void) { if (c) c->inside--; }
    Ralink *operator->(void) const { return c; }
    operator bool(void) const { return c; }
    Ralink *c;
};
