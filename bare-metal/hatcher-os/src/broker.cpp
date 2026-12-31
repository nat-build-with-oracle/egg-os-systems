#include "broker.h"
#include "mqtt.h"
#include "pi.h"
#include <circle/net/dnsclient.h>
#include <circle/net/in.h>
#include <circle/net/socket.h>
#include <circle/netdevice.h>
#include <string.h>

enum { ALIVE = 10 };                                           // s. If it hears nothing from us for one and a half times as long, it tells the others that we are gone
enum { GREET = 8000, QUIET = 5000, SILENT = 5000, AGAIN = 2000, BYE = 1000, OLD = 1300 };       // ms: for the answer to our hello; until we ask whether it is there; for the answer to that; between two tries; for the end; see settled()
enum { FACTS = 12, EVENTS = 16, LONGEST = 5 + 2 + 10 + BROKER_TOPIC + 2 + BROKER_TEXT };       // LONGEST packet that we write. It has to fit into one segment: Circle could stop between two of them

static struct broker is = { broker::NO_NETWORK, "", "", "", 0, 0, 0, 0, 0, 0, 0 };
const struct broker &broker = is;

static struct fact { char topic[BROKER_TOPIC], text[BROKER_TEXT]; bool fresh; } facts[FACTS];
static struct event { char topic[BROKER_TOPIC], text[BROKER_TEXT]; size_t n; bool sure; } events[EVENTS];
static unsigned first, waiting;                                // of the events
static CNetSubSystem *net;
static const char *host;
static unsigned port;
static const char *const *filters;
static bool leaving;

static void become(decltype(is.state) state) { is.state = state, is.since = now(); }

static void copy(char *to, size_t room, const char *from) { text(to, room, "%s", from); }

void broker_fact(const char *topic, const char *format, ...)
{
    char now_so[BROKER_TEXT];
    va_list a;
    va_start(a, format);
    text_list(now_so, sizeof now_so, format, a);
    va_end(a);
    for (struct fact &f : facts) {
        if (*f.topic && strcmp(f.topic, topic)) continue;
        if (*f.topic && !strcmp(f.text, now_so)) return;
        copy(f.topic, sizeof f.topic, topic), copy(f.text, sizeof f.text, now_so);
        f.fresh = true;
        return;
    }
    say("broker: no room for the fact %s", topic);
}

unsigned broker_room(void) { return is.state == broker::CONNECTED ? EVENTS - waiting : 0; }

bool broker_event(const char *topic, bool sure, const void *text, size_t n)
{
    if (!broker_room() || leaving) return false;
    struct event &e = events[(first + waiting++) % EVENTS];
    copy(e.topic, sizeof e.topic, topic);
    e.n = n < sizeof e.text ? n : sizeof e.text;
    memcpy(e.text, text, e.n);
    e.sure = sure;
    return true;
}

// ---- one connection. The names in "namespace" are for this file alone: another program may have some of the same, and the linker would take one for both

namespace {
struct connection {
    CSocket s;
    uint32_t sent, heard, asked;                               // asked whether it is there. 0: not now
    uint16_t number;                                           // of the last packet that wants an answer
    connection(void) : s(net, IPPROTO_TCP), sent(now()), heard(now()), asked(0), number(0) { }
    ~connection(void) { s.Abort(); }                           // otherwise Circle tries for two more minutes to get the rest across
    bool send(const u8 *packet, size_t n)                      // waits while there is much that the broker has not taken yet, and so it reads nothing new meanwhile. false: it takes nothing, or the connection has ended
    {
        for (const uint32_t since = now(); n; let_others(5)) {
            const int went = s.Send(packet, (unsigned)n, MSG_DONTWAIT);
            is.alive = sent = now();
            if (went == (int)n) return true;
            if (went != -NET_ERROR_WOULD_BLOCK || ago(since) > SILENT) break;
        }
        return false;
    }
    uint16_t next(void) { return number = number == 65535 ? 1 : number + 1; }
};
}

static u8 packet[LONGEST];
static char path[8 + 2 + BROKER_TOPIC];                        // pi/ID/...

static const char *below(const char *topic) { return text(path, sizeof path, "pi/%s/%s", is.id, topic), path; }

static bool say_fact(connection &c, const char *topic, const char *words)
{
    is.said++;
    return c.send(packet, mqtt_publish(packet, sizeof packet, below(topic), words, strlen(words), true, 0));
}

static bool link(void) { return net->GetNetDeviceLayer()->IsRunning(); }
static bool addressed(void) { return link() && net->IsRunning() && !net->GetConfig()->GetIPAddress()->IsNull(); }

// Before a connection: is the address one to begin with? When a cable comes in again, the old one still stands there, and it takes Circle up to a second to see that, and to ask for a new one
static bool settled(void)
{
    static bool was, old;
    static uint32_t since;
    const bool is = link();
    if (is && !was) since = now(), old = addressed();
    was = is;
    if (!addressed()) return old = false;
    return !old || ago(since) > OLD;
}

static void note_address(void)
{
    CString ip;
    net->GetConfig()->GetIPAddress()->Format(&ip);
    copy(is.address, sizeof is.address, ip);
}

static const char *greet(connection &c)                        // NULL: we are in
{
    char who[sizeof is.id + 3];
    text(who, sizeof who, "pi-%s", is.id);
    return c.send(packet, mqtt_hello(packet, sizeof packet, who, ALIVE, below("online"), "0")) ? NULL : "it takes nothing";
}

static const char *speak(connection &c)                        // what waits. NULL: go on
{
    for (struct fact &f : facts)
        if (f.fresh) {
            f.fresh = false;
            if (!say_fact(c, f.topic, f.text)) return "it takes nothing";
        }
    while (waiting) {
        struct event &e = events[first];
        const uint16_t number = e.sure ? c.next() : 0;
        const size_t n = mqtt_publish(packet, sizeof packet, below(e.topic), e.text, e.n, false, number);
        first = (first + 1) % EVENTS, waiting--;
        is.said++, is.sure += e.sure;
        if (!c.send(packet, n)) return "it takes nothing";
    }
    return NULL;
}

static const char *hear(connection &c, struct mqtt_reader *r, bool *welcome)          // what has come, one after the other: each gets its answer before the next is read. NULL: go on
{
    static u8 in[FRAME_BUFFER_SIZE];
    const int came = c.s.Receive(in, sizeof in, MSG_DONTWAIT);
    if (came < 0) return "it has ended the connection";
    if (!came) return NULL;
    c.heard = now(), c.asked = 0;
    const uint8_t *from = in;
    size_t left = (size_t)came, before = strlen(below(""));
    struct mqtt_came m;
    for (;;) {
        const enum mqtt_what what = mqtt_read(r, &from, &left, &m);
        if (what == MQTT_MORE) return *welcome || !r->head || r->head == MQTT_WELCOMES ? NULL : "what it says is not MQTT";                   // and do not wait for the rest of it
        if (what == MQTT_NONSENSE || (what != MQTT_WELCOME && what != MQTT_REFUSED && !*welcome) || (what == MQTT_WELCOME && *welcome)) return "what it says is not MQTT";
        switch (what) {
        case MQTT_WELCOME: *welcome = true; break;
        case MQTT_REFUSED: return mqtt_refusal(m.code);
        case MQTT_DEAF: return "it does not let us listen";
        case MQTT_CONFIRMED: is.confirmed++; break;
        case MQTT_MESSAGE:
            if (m.number && !c.send(packet, mqtt_confirm(packet, sizeof packet, m.number))) return "it takes nothing";
            if (strncmp(m.topic, below(""), before)) break;    // not ours. We have not asked for it
            is.heard++;
            broker_heard(m.topic + before, m.text, m.length, m.whole, m.old);
            if (const char *wrong = speak(c)) return wrong;
            break;
        default: break;
        }
    }
}

static const char *converse(void)                              // from the first packet to the end. Says what has ended it
{
    static struct mqtt_reader reader;
    const CIPAddress ours(*net->GetConfig()->GetIPAddress());
    static CIPAddress its;
    become(broker::CONNECTS);
    CDNSClient names(net);
    if (!names.Resolve(host, &its)) return "nobody here knows its name";
    is.alive = now();
    connection c;
    const int opened = c.s.Connect(its, (u16)port);
    is.alive = now();
    if (opened < 0) return !link() ? "the cable is out" : opened == -NET_ERROR_CONNECTION_REFUSED ? "that computer has no broker" : "nobody answers there";

    memset(&reader, 0, sizeof reader);
    first = waiting = 0;                                       // what waited for the connection before is old by now
    const char *wrong = greet(c);
    const uint32_t began = now();
    bool welcome = false;
    while (!wrong && !welcome) {
        wrong = hear(c, &reader, &welcome);
        if (!wrong && !welcome && ago(began) > GREET) wrong = "it does not greet us";
        if (!wrong && !addressed()) wrong = "the cable is out";
        is.alive = now();
        let_others(10);
    }
    for (const char *const *f = filters; !wrong && *f; f++)
        if (!c.send(packet, mqtt_subscribe(packet, sizeof packet, below(*f), c.next()))) wrong = "it takes nothing";
    if (wrong) return wrong;

    is.times++;
    become(broker::CONNECTED);
    say("broker: connected%s", is.times > 1 ? " again" : "");
    for (struct fact &f : facts) f.fresh = *f.topic;
    if ((wrong = speak(c))) return wrong;
    if (!say_fact(c, "address", is.address) || !say_fact(c, "online", "1")) return "it takes nothing";                   // the last one: who sees it finds all the others fresh
    for (uint32_t bye = 0;; let_others(5)) {
        is.alive = now();
        if ((wrong = hear(c, &reader, &welcome))) return bye ? "we go" : wrong;
        if (!link()) return "the cable is out";
        if (!addressed() || ours != *net->GetConfig()->GetIPAddress()) return "our address has changed";
        if (bye) {
            if (ago(bye) > BYE) return "we go";
            continue;
        }
        if ((wrong = speak(c))) return wrong;
        if (c.asked && ago(c.asked) > SILENT) return "it is silent";
        if (!c.asked && (ago(c.heard) > QUIET || ago(c.sent) > QUIET)) {
            c.asked = now() | 1;
            if (!c.send(packet, mqtt_ping(packet, sizeof packet))) return "it takes nothing";
        }
        if (leaving) {
            if (!say_fact(c, "online", "0") || !c.send(packet, mqtt_bye(packet, sizeof packet))) return "we go";
            bye = now() | 1;                                   // the broker ends the connection now, and so we know that it has got everything
        }
    }
}

namespace {
class Talker : public CTask
{
public:
    Talker(void) { SetName("broker"); }
    void Run(void) override
    {
        for (const char *told = NULL;; let_others(50)) {
            is.alive = now();
            if (leaving) { become(broker::WAITS); continue; }
            if (!settled()) {
                if (is.state != broker::NO_NETWORK) become(broker::NO_NETWORK);
                *is.address = 0;
                continue;
            }
            const CMACAddress *mac = net->GetNetDeviceLayer()->GetMACAddress();
            if (!mac) continue;
            text(is.id, sizeof is.id, "%02x%02x%02x", mac->Get()[3], mac->Get()[4], mac->Get()[5]);
            note_address();
            const unsigned times = is.times;
            is.why = converse();
            if (times != is.times || told != is.why) say("broker: %s", told = is.why);          // and not each time, if it is away for a day
            become(broker::WAITS);
            for (const uint32_t since = now(); ago(since) < AGAIN && !leaving; let_others(50)) {
                is.alive = now();
                if (!settled()) *is.address = 0;
            }
        }
    }
};

}

void broker_start(CNetSubSystem *n, const char *h, unsigned p, const char *const *f)
{
    net = n, host = h, port = p, filters = f;
    is.alive = now();
    new Talker;
}

void broker_bye(void)
{
    const bool was = is.state == broker::CONNECTED;
    leaving = true;
    for (const uint32_t since = now(); was && is.state == broker::CONNECTED && ago(since) < BYE + 200; ) let_others(10);
}
