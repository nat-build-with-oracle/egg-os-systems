// What the files in this directory know of each other. They are the other side of pi.h: what Circle and a few files are on the bare Pi.
// view.cpp and core/ are the same files as there.
//
// One thread. The connection to the server, the look for servers and the main loop take turns, each until it waits for something.
#pragma once
#include "pi.h"
#include <circle/stand-in.h>
#include <poll.h>

#ifdef WIFI
#define PORT "wlan0"
#else
#define PORT "eth0"
#endif

// ---- tasks.cpp

void wait(unsigned ms, bool listens);          // like let_others(); listens: only until something comes from the server

// ---- main.cpp

void picture_ends(void);                       // the picture of the server is not used any more: its memory is for others
bool read_file(const char *name, char *to, size_t size, size_t *length = NULL);        // and puts a 0 behind it. false: there is none

// ---- net.cpp

int net_line(void);                            // the connection to the server, or -1
bool net_waits(void);                          // something has come from it

// ---- input.cpp

#define INPUTS 16                              // keyboards, mice and touch screens at the same time
int input_lines(struct pollfd *to);            // fills in at most INPUTS of them; how many

// ---- config.cpp

int configure(const char *folder);             // writes vnc.txt in the words of OpenWrt. The exit code
