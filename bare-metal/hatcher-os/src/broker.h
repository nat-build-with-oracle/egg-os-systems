// A connection to an MQTT broker that looks after itself. It takes any network of Circle, cable or Wi-Fi, waits for an address, connects, says who is there, and comes back by itself when the broker,
// the cable or the address has gone and come. All of it lies below pi/ID/, and ID are the last six digits of the adapter's address (MAC). It subscribes to nothing else.
//
// To take it into another program: mqtt.c and broker.cpp, "pi.h" for what they want from around them, and broker_heard(). Everything is called in a task, never in an interrupt.
#pragma once
#include <circle/net/netsubsystem.h>
#include <circle/types.h>
#include <stdint.h>

enum { BROKER_PORT = 1883, BROKER_TOPIC = 32, BROKER_TEXT = 256 };              // the longest that we say, with a 0 at the end

void broker_start(CNetSubSystem *net, const char *host, unsigned port, const char *const *filters);      // filters: what to listen to, below pi/ID/, up to a NULL. All of them have to stay where they are

// A fact is what is so now, also for those who come later (retained). It is said at each new connection, and when it changes. "online" and "address" come from here
void broker_fact(const char *topic, const char *format, ...) __attribute__((format(printf, 2, 3)));

// An event is said once. sure: the broker confirms it (QoS 1). false comes back if there is no connection or no room: then it is gone, and not said later, when it is not true any more
bool broker_event(const char *topic, bool sure, const void *text, size_t n);
unsigned broker_room(void);                                    // so many more events fit

void broker_bye(void);                                         // "online" becomes 0, and the broker knows that we go. Waits for up to a second. After it there is no new connection: restart

struct broker {
    enum { NO_NETWORK, CONNECTS, CONNECTED, WAITS } state;     // WAITS: until the next try
    const char *why;                                           // the last end of a connection, or of a try. "": there was none
    char id[7];                                                // "" as long as there was no adapter
    char address[16];                                          // ours. "": none
    uint32_t since;                                            // the state
    uint32_t alive;                                            // when the task has last been here. If that is long ago, something hangs
    unsigned times, heard, said, sure, confirmed;              // connections; messages in, out; those of them that wanted to be confirmed, and that were
};
extern const struct broker &broker;

void broker_heard(const char *topic, const char *text, size_t n, size_t whole, bool old);      // the program has this one. topic: without pi/ID/. text: ends with a 0. whole: more than n, if it was too long. old: retained
