// What the driver of the Wi-Fi stick (flow-os-pi/src/pi/ralink*) wants from the program around it, and what Cat Lab OS wants to know about the stick.
// Included by src/pi/pi.h. The driver's files are taken as they are.
#pragma once
#include <circle/spinlock.h>

inline uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }     // 0 if an interrupt writes "when" just now
inline uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
struct alone {                                                 // interrupts keep out until the end of the block
    alone(CSpinLock &l) : lock(l) { lock.Acquire(); }
    ~alone(void) { lock.Release(); }
    CSpinLock &lock;
};
char *card_read(const char *name, size_t *n);                  // a whole file of the SD card, for delete[]; NULL: it cannot be read

class CBcm4343Device;
void stick_make(void);                                         // before stick_look()
CBcm4343Device *stick_look(void);                              // starts it. NULL: there is none, or it does not start
bool stick_plugged(void);                                      // an RT3070 is at the USB port now
bool stick_dead(void);                                         // it is, but it answers no more, and starting it again did not help
extern char stick_trouble[100];                                // the first thing that its driver said since somebody emptied this
extern char stick_answer[60];                                  // what the access point did the last time that it did not let us in: "says no, for reason 17"
bool stick_ready(void);                                        // it takes orders
extern volatile bool usb_looked;                               // usb.cpp has looked at the port once
enum port { PORT_EMPTY, PORT_BUSY, PORT_WORKS, PORT_SILENT };  // as in Circle, see patches/usb.patch: busy has not answered yet, silent did not after three tries
extern volatile enum port usb_port;

struct air wifi_air(void);                                     // wifi.cpp: which of the two we use
void wifi_port_empty(void);                                    // what was at the port has been pulled out
bool wifi_on_board(void);                                      // the chip on the board
