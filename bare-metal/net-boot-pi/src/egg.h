// Goes in front of src/bare/main.cpp of board-os-template, which stays as it is. Two things are different in the egg that comes over the network: its word is in the
// program and not in cmdline.txt, because the card is that of the loader, and at the end it says that it has arrived
#pragma once
#include "arrived.h"
#include <circle/koptions.h>
#include <circle/startup.h>
#define GetAppOptionString(name) GetAppOptionString(name, NET_WORD)
#define halt() (net_boot_arrived(), halt())
