#include "mqtt.h"
#include <string.h>

enum { HELLO = 1, WELCOME, PUBLISH, CONFIRM, SUBSCRIBE = 8, LISTENS, PING = 12, PONG, BYE };

// ---- out

struct out { uint8_t *to; size_t room, n; bool full; };

static void put(struct out *o, const void *what, size_t n)
{
    if (o->full || n > o->room - o->n) { o->full = true; return; }
    if (n) memcpy(o->to + o->n, what, n);
    o->n += n;
}
static void put_byte(struct out *o, unsigned v) { const uint8_t b = (uint8_t)v; put(o, &b, 1); }
static void put_word(struct out *o, unsigned v) { put_byte(o, v >> 8), put_byte(o, v); }
static void put_words(struct out *o, const char *s)
{
    const size_t n = strlen(s);
    if (n > 65535) { o->full = true; return; }
    put_word(o, (unsigned)n), put(o, s, n);
}

static struct out begin(uint8_t *to, size_t room, unsigned kind, unsigned flags, size_t length)
{
    struct out o = { to, room, 0, length > 268435455 };
    put_byte(&o, kind << 4 | flags);
    do put_byte(&o, (unsigned)(length & 127) | (length > 127 ? 128 : 0)); while (length >>= 7);
    return o;
}
static size_t end(const struct out *o) { return o->full ? 0 : o->n; }

size_t mqtt_hello(uint8_t *to, size_t room, const char *who, unsigned alive, const char *will_topic, const char *will)
{
    struct out o = begin(to, room, HELLO, 0, 10 + 2 + strlen(who) + (will_topic ? 4 + strlen(will_topic) + strlen(will) : 0));
    put_words(&o, "MQTT"), put_byte(&o, 4);                    // that is version 3.1.1
    put_byte(&o, 1 << 1 | (will_topic ? 1 << 2 | 1 << 5 : 0)); // the broker keeps nothing for us while we are away; a will; that is retained
    put_word(&o, alive), put_words(&o, who);
    if (will_topic) put_words(&o, will_topic), put_words(&o, will);
    return end(&o);
}

size_t mqtt_publish(uint8_t *to, size_t room, const char *topic, const void *text, size_t n, bool stays, uint16_t number)
{
    struct out o = begin(to, room, PUBLISH, (number ? 1 << 1 : 0) | stays, 2 + strlen(topic) + (number ? 2 : 0) + n);
    put_words(&o, topic);
    if (number) put_word(&o, number);
    put(&o, text, n);
    return end(&o);
}

size_t mqtt_subscribe(uint8_t *to, size_t room, const char *filter, uint16_t number)
{
    struct out o = begin(to, room, SUBSCRIBE, 1 << 1, 2 + 2 + strlen(filter) + 1);
    put_word(&o, number), put_words(&o, filter), put_byte(&o, 0);
    return end(&o);
}

size_t mqtt_confirm(uint8_t *to, size_t room, uint16_t number)
{
    struct out o = begin(to, room, CONFIRM, 0, 2);
    put_word(&o, number);
    return end(&o);
}

size_t mqtt_ping(uint8_t *to, size_t room) { struct out o = begin(to, room, PING, 0, 0); return end(&o); }
size_t mqtt_bye(uint8_t *to, size_t room) { struct out o = begin(to, room, BYE, 0, 0); return end(&o); }

// ---- in

static enum mqtt_what message(struct mqtt_reader *r, struct mqtt_came *c)
{
    const unsigned sure = r->head >> 1 & 3;
    if (sure > 1 || r->length < 2) return MQTT_NONSENSE;       // 2 we have never asked for, and 3 there is not
    const size_t kept = r->length < MQTT_KEEPS ? r->length : MQTT_KEEPS, topic = (size_t)r->body[0] << 8 | r->body[1];
    size_t at = 2 + topic + (sure ? 2 : 0);
    if (!topic || at > r->length) return MQTT_NONSENSE;
    if (at > kept) at = kept;                                  // a topic of 4 KB: none of ours, and nothing of the text is here
    const size_t shown = topic < sizeof r->topic ? topic : sizeof r->topic - 1;
    memcpy(r->topic, r->body + 2, shown);
    r->topic[shown] = 0;
    if (strlen(r->topic) != shown) return MQTT_NONSENSE;       // a 0 in it is forbidden
    if (sure && 2 + topic + 2 <= kept) c->number = (uint16_t)(r->body[2 + topic] << 8 | r->body[3 + topic]);
    r->body[kept] = 0;
    c->topic = r->topic, c->text = (const char *)r->body + at;
    c->length = kept - at, c->whole = r->length - (2 + topic + (sure ? 2 : 0));
    c->old = r->head & 1;
    return MQTT_MESSAGE;
}

static enum mqtt_what complete(struct mqtt_reader *r, struct mqtt_came *c)
{
    const uint8_t *b = r->body;
    if (r->head >> 4 == PUBLISH) return message(r, c);
    if (r->head & 15) return MQTT_NONSENSE;
    c->number = r->length >= 2 ? (uint16_t)(b[0] << 8 | b[1]) : 0;
    switch (r->head >> 4) {
    case WELCOME: return c->number = 0, c->code = b[1], r->length != 2 || b[0] > 1 ? MQTT_NONSENSE : b[1] ? MQTT_REFUSED : MQTT_WELCOME;
    case CONFIRM: return r->length == 2 ? MQTT_CONFIRMED : MQTT_NONSENSE;
    case LISTENS: return r->length != 3 || (b[2] > 2 && b[2] != 128) ? MQTT_NONSENSE : b[2] == 128 ? MQTT_DEAF : MQTT_LISTENS;
    case PONG: return r->length ? MQTT_NONSENSE : MQTT_PONG;
    }
    return MQTT_NONSENSE;
}

enum mqtt_what mqtt_read(struct mqtt_reader *r, const uint8_t **from, size_t *n, struct mqtt_came *came)
{
    memset(came, 0, sizeof *came);
    while (*n) {
        if (!r->head) {                                        // 0 is no kind of a packet
            r->head = *(*from)++, --*n;
            r->length = r->got = r->digits = 0, r->inside = false;
            if (r->head < 16) return r->head = 0, MQTT_NONSENSE;
            continue;
        }
        if (!r->inside) {
            const uint8_t b = *(*from)++;
            --*n;
            r->length |= (uint32_t)(b & 127) << 7 * r->digits++;
            if (b & 128) {
                if (r->digits == 4) return r->head = 0, MQTT_NONSENSE;
                continue;
            }
            r->inside = true;
        } else {
            const uint32_t left = r->length - r->got, take = *n < left ? (uint32_t)*n : left;
            if (r->got < MQTT_KEEPS) memcpy(r->body + r->got, *from, take < MQTT_KEEPS - r->got ? take : MQTT_KEEPS - r->got);
            *from += take, *n -= take, r->got += take;
        }
        if (r->got < r->length) continue;
        const enum mqtt_what what = complete(r, came);
        r->head = 0;
        return what;
    }
    return MQTT_MORE;
}

bool mqtt_fits(const char *filter, const char *topic)
{
    for (; *filter; filter++) {
        if (*filter == '#') return true;
        if (*filter == '+') {
            while (*topic && *topic != '/') topic++;
        } else if (*filter == *topic) {
            topic++;
        } else {
            return !*topic && !strcmp(filter, "/#");           // a/# is also a itself
        }
    }
    return !*topic;
}

const char *mqtt_refusal(uint8_t code)
{
    static const char *const why[] = { "", "it does not know MQTT 3.1.1", "it does not like our name", "it is not ready", "wrong name or password", "we are not allowed in" };
    return code < sizeof why / sizeof *why ? why[code] : "it does not say why";
}
