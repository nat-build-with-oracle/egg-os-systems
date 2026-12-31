// The front door: every call of an agent comes through here to the browser, which listens on this board only
#ifndef DOOR_H
#define DOOR_H
#include "host.h"
#ifdef __cplusplus
extern "C" {
#endif
void door_visit(struct wire *w, const char *from);             // a connection from the network, until it is over. Closes it. Many at the same time
void door_guard(void);                                         // never comes back: a task of its own
void door_paint(void);                                         // never returns: takes the pictures for the monitor
void door_forget(void);                                        // the browser has stopped, and all its pages with it
#ifdef __cplusplus
}
#endif
#endif
