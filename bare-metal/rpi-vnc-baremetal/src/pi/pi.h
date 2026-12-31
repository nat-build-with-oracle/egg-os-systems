// What the files in this directory know of each other: the half of the viewer that runs on the bare Pi, on top of Circle. The other
// half, which knows nothing of the hardware, is in ../core.
//
// One processor core, no operating system. Four things take turns, each until it waits for something: Circle's network, the USB ports
// (usb.cpp), the connection to the server, and the main loop (both in view.cpp).
#pragma once
#include "../core/core.h"

// ---- main.cpp

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));      // a line on the serial port, with the time
uint32_t now(void);                                                        // in ms, since the start
void let_others(unsigned ms = 0);                                          // work, for at least so long

// ---- view.cpp

[[noreturn]] void view(const struct settings *s);
enum { SHOWS_START, SHOWS_DESKTOP, SHOWS_REMOTE };
int view_shows(void);                                                      // what is on the monitor. This and the next one: for the web page
void view_remote(void);                                                    // as if somebody had clicked "Show it"

// ---- art.S: the pictures behind the window, made by tools/make-art.py

#ifdef WIFI
extern "C" const uint8_t art_alone[], art_end[];
#else
extern "C" const uint8_t art_cable[], art_look[], art_connect[], art_end[];
#endif

// ---- screen.cpp: the monitor

extern struct canvas screen;                   // draw here: ordinary memory
extern int screen_turned;                      // by so many degrees to the right it comes on the monitor: 0, 90, 180, 270
bool screen_open(int w, int h, int rotate);    // 0, 0: the monitor's own choice, at most 1920x1080. rotate: as in struct settings
void screen_show(struct rect r);               // and then copy this part of it to the monitor

// ---- net.cpp: this Pi on the network, names, and the one connection to the VNC server

#ifdef WIFI
struct network { enum wifi wifi; bool cable; char address[16]; };           // cable: it has joined the Wi-Fi network
bool net_use(int type);                                                    // this network device is there now, the kind that Circle calls so
#else
struct network { bool port, cable; char address[16]; };
#endif
void net_start(const struct settings *s);
struct network net_state(void);
int net_servers(const char *name, struct found *list, int max);            // VNC servers that announce themselves; takes 1.2 s. The one
                                                                           // with this name is there even if they are too many
bool net_lookup(const char *host, uint8_t address[4]);                     // a name or an address
const char *net_connect(const uint8_t address[4], int port);               // NULL: connected; or why not, in words for the screen
// Waits for n bytes. Before each wait, a quarter of a second at most, it asks "go_on". false: that said no, or the connection is over.
bool net_read(void *to, size_t n, bool (*go_on)(void));
const char *net_write(const void *from, size_t n);                         // NULL: on its way; or why not. It never waits
void net_close(void);
uint64_t net_bytes(void);                      // that net_read has seen since the start
void net_sleep(void);                          // nobody has anything to do: until the next interrupt

// ---- wifi.cpp: only for a Pi without a network port

#ifdef WIFI
size_t wifi_card(char *to, size_t size, bool *found);                      // vnc.txt
void wifi_start(const struct settings *s);     // calls net_use(), when the chip works
enum wifi wifi_state(void);
bool wifi_country(const char *two_letters);    // its radio rules are known
#endif

// ---- usb.cpp: keyboards, mice, tablets, touch screens

void usb_start(const struct keys *k);          // k: for the lights of the keyboards
bool usb_events(struct keys *k, struct mouse *m);                          // what they sent since the last call; false: nothing
