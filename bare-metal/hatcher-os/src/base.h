// What all our apps on this board have in common: each of them says who it is, can be restarted, tells why it has started, and gives way to another one from the shelf on black. base.cpp has main(),
// and an app is one file more: it has what stands at the end. Rows 0 to 6 and 12 to 16 of the monitor belong to the base, 8 to 11 to the app
#pragma once
#include "box.h"
#include "broker.h"
#include "pi.h"
#include "screen.h"

enum { APP_ROW = 8, APP_ROWS = 4 };

[[noreturn]] void restart(enum left how, const char *words);   // leaves a note for the next start, says goodbye, and the loader comes. In the main task only
void letters(char *to, size_t size, const char *from, size_t n);               // what somebody has sent, for the monitor: a ? for each letter that is not in our font

// ---- the app

#if LAB
#define APP_FOR ", for the lab"
#else
#define APP_FOR ""
#endif
// Who it is, once in each app: APP("hatcher-os"). Small letters, digits and - : also its name on the shelf. ../shelf reads the second one in the finished image, and expects it as pi/ID/version
#define APP(name) const char app_name[] = name, app_says[] = "@(#)app " name " " VERSION APP_FOR;
extern const char app_name[], app_says[];
void app_start(void);                                          // once
void app_turn(void);                                           // some hundred times a second. It never waits
void app_picture(void);                                        // five times a second
void app_button(bool down);                                    // the one of the HAT. Held for 3 s, the board restarts, whatever the app does
bool app_heard(const char *topic, const char *text, size_t n, size_t whole);                 // "say", or cmd/ and an order that the base does not know. false: the app does not know it either. In the task of the broker
