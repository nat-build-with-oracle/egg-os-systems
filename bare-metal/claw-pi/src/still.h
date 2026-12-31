// Where did core 0 stand still? A board has no serial cable, and 15 s later the watchdog of the boot loader begins anew.
#pragma once
void still_start(void);                                        // for main(): what the start before this one has left, and from now on it looks
bool still_draw(int page);                                     // for core 1, before it shows a page. true: what stood there for it is over, draw all of it again
bool still_there(void);                                        // for core 1: still_draw() has something to say now, so the picture has to be one that it can draw on
const char *still_version(void);                               // of the system, from main.cpp
