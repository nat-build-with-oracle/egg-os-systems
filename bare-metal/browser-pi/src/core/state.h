// What is known now. The network's side writes the first part, the front door the second, the monitor reads both.
// Texts may be read while they are written: the version changes afterwards, and the monitor draws again
#ifndef STATE_H
#define STATE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// NO_LEASE is NO ADDRESS: netdb.h has a macro of that name
enum phase { STARTS, BAD_SETTINGS, NO_ADAPTER, NO_CABLE, JOINS_WIFI, NO_NETWORK, WRONG_PASSWORD, NO_LEASE, NO_INTERNET, NO_TIME, BROWSER_STARTS, READY, PHASES };
extern const char *const phase_name[PHASES];

struct state {
    int version;                                               // through changed() only
    enum phase phase;
    char detail[120];                                          // one more line for this phase
    char address[24], adapter[40];
    uint8_t pass[32];                                          // SHA-256 of the token that agents show. The token itself is not on this board
    bool has_pass;
    char token[72];                                            // between the front door and the browser, made anew at every start
    int port;
    int browser_starts;                                        // how often it was started. More than one: it has stopped before

    int sessions;                                              // agents that have a browser
    char agent[24], did[64];                                   // who did something last, and what
    char title[200], url[300];
    bool page;                                                 // there is a picture
    char warning[160];                                         // over the picture, for a while
    int64_t warning_until;
};
extern struct state *state;
static inline void changed(void) { __atomic_add_fetch(&state->version, 1, __ATOMIC_SEQ_CST); }

#ifdef __cplusplus
}
#endif
#endif
