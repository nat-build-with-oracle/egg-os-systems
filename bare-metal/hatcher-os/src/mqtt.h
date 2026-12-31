// MQTT 3.1.1, as much of it as a small board needs: what goes out, as bytes, and what comes in, in whatever pieces the network brings it.
// It knows no board and no network, so test/mqtt.c tries it on any computer. broker.cpp puts it onto a connection.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- what goes out. Each returns how many bytes it has written, or 0 if there is not enough room

size_t mqtt_hello(uint8_t *to, size_t room, const char *who, unsigned alive, const char *will_topic, const char *will);      // alive: s that we may be silent. The will is retained
size_t mqtt_publish(uint8_t *to, size_t room, const char *topic, const void *text, size_t n, bool stays, uint16_t number);     // stays: retained. A number that is not 0: the broker confirms it (QoS 1)
size_t mqtt_subscribe(uint8_t *to, size_t room, const char *filter, uint16_t number);          // with QoS 0: nothing comes twice, an order least of all
size_t mqtt_confirm(uint8_t *to, size_t room, uint16_t number);
size_t mqtt_ping(uint8_t *to, size_t room);
size_t mqtt_bye(uint8_t *to, size_t room);

// ---- what comes in

enum { MQTT_KEEPS = 4096 };                                    // bytes of a packet. Of a longer message these come, and the rest is read and thrown away: it must not end the connection

enum mqtt_what {
    MQTT_MORE,                                                 // all bytes are read, and nothing is complete
    MQTT_WELCOME, MQTT_REFUSED,                                // the answer to our hello. code: why
    MQTT_MESSAGE,
    MQTT_CONFIRMED,                                            // our message with this number
    MQTT_LISTENS, MQTT_DEAF,                                   // the answer to a subscription with this number: yes, no
    MQTT_PONG,
    MQTT_NONSENSE,                                             // this is no broker, or a broken one: end the connection
};

struct mqtt_came {
    const char *topic, *text;                                  // both end with a 0, and stay until the next mqtt_read()
    size_t length;                                             // of the text, which can be anything
    size_t whole;                                              // more than length: only the beginning is here
    bool old;                                                  // retained: somebody has said it before we came, and it comes again each time that we come
    uint16_t number;
    uint8_t code;
};

enum { MQTT_WELCOMES = 0x20 };                                 // how the first packet of a broker begins, always
struct mqtt_reader {                                           // all 0 at the start of a connection
    uint32_t length, got;                                      // of the packet, without its first bytes
    uint8_t head, digits;                                      // digits: how many bytes the length has so far
    bool inside;
    char topic[256];
    uint8_t body[MQTT_KEEPS + 1];
};

enum mqtt_what mqtt_read(struct mqtt_reader *r, const uint8_t **from, size_t *n, struct mqtt_came *came);      // takes bytes until something is complete; call it again until it says MQTT_MORE

bool mqtt_fits(const char *filter, const char *topic);         // as a broker does it: + is one level, # at the end all below
const char *mqtt_refusal(uint8_t code);

#ifdef __cplusplus
}
#endif
