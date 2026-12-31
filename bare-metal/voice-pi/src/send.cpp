// The phrases go to black, one after the other, each in a request of its own, and its text comes back in the answer. Without a phrase there is no connection for sound. Beside it the broker gets states and counters.
// Made from the class Sender of ../../flow-os-pi/src/pi/listen.cpp. What is different: a phrase that did not arrive is sent again with the same number, so that black can count.
#include "pi.h"
#include "speech.h"
#include <broker.h>
#include <circle/bcmrandom.h>
#include <circle/net/dnsclient.h>
#include <circle/net/error.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <string.h>

enum { KEEPS = 60000, SILENT = 5, ANSWER = 30000, AGAIN = 1000 };              // ms that a phrase waits for its chance; s without progress; ms for the text; ms between two tries

static CNetSubSystem *net;
static struct sent is;
static uint32_t start;                                         // by chance: black sees that the Pi has begun anew
static const char cable_out[] = "the cable came out", refuses[] = "";          // refuses: is.trouble has the words, and another try would not help

const struct sent *sent(void) { return &is; }
void sent_forget(void) { memset(is.text, 0, sizeof is.text), *is.trouble = 0, is.way = NOTHING_YET; }

volatile bool ordered;

void broker_heard(const char *topic, const char *, size_t n, size_t, bool old)           // one order, and nothing else: hatcher-os's shelf changes the app with it
{
    if (strcmp(topic, "cmd/reboot") || !n) return;             // an empty one is how somebody takes a retained order away from the broker, and no order. Any other text is one
    const char *const answer = old ? "reboot: refused, because it is retained" : "reboot: now";       // retained, it would come again at each start
    broker_event("answer", true, answer, strlen(answer));
    if (old) say("order: refused, because it is retained");
    else ordered = true;
}

static bool cable(void) { return CNetDevice::GetNetDevice(NetDeviceTypeEthernet) && net->GetNetDeviceLayer()->IsRunning(); }
static bool ready(void) { return cable() && net->IsRunning() && !net->GetConfig()->GetIPAddress()->IsNull(); }

class Net : public CTask
{
public:
    Net(void) { SetName("net"); }
    void Run(void) override
    {
        for (;; let_others(100)) {
            const bool cable_is = cable(), was = is.cable;
            is.plugged = CNetDevice::GetNetDevice(NetDeviceTypeEthernet), is.cable = cable_is;
            if (cable_is != was) say("net: the cable is %s", cable_is ? "in" : "out");
            char address[sizeof is.address] = "";
            const u8 *a = net->GetConfig()->GetIPAddress()->Get();
            if (ready()) text(address, sizeof address, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
            if (*address && strcmp(address, is.address)) say("net: has an address");
            text(is.address, sizeof is.address, "%s", address);
        }
    }
};

class Sender : public CTask
{
public:
    Sender(void) : CTask(0x10000) { SetName("send"); }
    void Run(void) override
    {
        for (;; let_others(20)) {
            struct phrase_out *p = phrase_next();
            if (!p) continue;
            memset(is.text, 0, sizeof is.text), *is.trouble = 0;
            is.number = p->number, is.samples = p->samples, is.part = 0, is.way = SENDS;
            const char *trouble;
            for (int turn = 0; ; turn++, let_others(AGAIN)) {
                if (turn) is.again++;
                trouble = !cable() ? cable_out : !ready() ? "no address yet" : ask(p);
                if (!trouble || trouble == refuses || ago(p->ended) > KEEPS) break;
                if (strcmp(trouble, is.trouble)) say("voice: phrase %u: %s. Once more", p->number, trouble);
                text(is.trouble, sizeof is.trouble, "%s", trouble);
                is.part = 0, is.way = SENDS;
            }
            is.ms = (int)ago(p->ended), is.at = now();
            if (trouble) {
                is.failed++, is.way = FAILED;
                if (trouble != refuses) text(is.trouble, sizeof is.trouble, "%s", trouble);
                say("voice: phrase %u has no text: %s", p->number, is.trouble);
            } else {
                is.arrived++, is.way = ARRIVED, *is.trouble = 0;
                memcpy(is.text, words, sizeof is.text);
                say("voice: phrase %u arrived, its text came after %d ms", p->number, is.ms);
            }
            char line[80];                                     // for the whole home network: numbers, and nothing that was said
            const int n = text(line, sizeof line, "number %u samples %d lost %d text %s ms %d", p->number, p->samples, p->lost, trouble ? "no" : "yes", is.ms);
            broker_event("phrase", true, line, (size_t)n);
            memset(words, 0, sizeof words);
            phrase_done(p);
        }
    }

private:
    const char *ask(const struct phrase_out *p)                // NULL: the text is in "words"
    {
        CIPAddress address;
        CDNSClient names(net);
        if (!names.Resolve(SERVER, &address)) return "nobody knows the name of black";
        CSocket s(net, IPPROTO_TCP);
        if (s.Connect(address, PORT) < 0) return "black does not answer";
        const char *trouble = talk(&s, p);
        if (trouble && trouble != refuses) s.Abort();          // else the rest of the sound would still go out, for nobody
        return trouble;
    }

    const char *talk(CSocket *s, const struct phrase_out *p)
    {
        static struct speech_request r;
        struct speech_answer a;
        u8 some[FRAME_BUFFER_SIZE];
        char path[160];
        text(path, sizeof path, "/v1/audio/transcriptions?start=%08x&phrase=%u&samples=%d&lost=%d", start, p->number, p->samples, p->lost);
        if (!speech_ask(&r, SERVER, PORT, path, "", p->sound, p->samples)) return "the request does not fit";
        speech_listen(&a, words, sizeof words);
        s->SetOptionSendTimeout(SILENT * 1000000);
        uint32_t moved = now();
        for (size_t sent = 0; ; ) {
            enum speech_state state = SPEECH_WAITS;            // it may also answer before it has all, if it does not want it
            const int n = s->Receive(some, sizeof some, MSG_DONTWAIT);
            if (n) state = n > 0 ? speech_read(&a, some, (size_t)n) : speech_end(&a);
            if (state == SPEECH_TEXT) return NULL;
            if (state == SPEECH_WRONG) {
                if (!a.status) return "black hung up";
                text(is.trouble, sizeof is.trouble, "%s", *words ? words : a.wrong);
                return refuses;
            }
            if (!cable()) return cable_out;
            const void *from;
            size_t more = speech_bytes(&r, sent, &from);
            if (!more && ago(moved) > ANSWER) return "no text came back";
            if (more > 4096) more = 4096;
            const int done = more ? s->Send(from, (unsigned)more, 0) : 0;
            if (done < 0) return done == -NET_ERROR_WOULD_BLOCK ? "black takes nothing any more" : "black hung up";
            if (done) moved = now();
            sent += (size_t)done;
            is.part = (int)(sent * 1000 / r.n);
            if (sent == r.n) is.way = WAITS;
            let_others(more || n ? 0 : 5);
        }
    }

    static inline char words[sizeof is.text];
};

void send_start(void)
{
    CBcmRandomNumberGenerator chance;
    start = chance.GetNumber();
    net = new CNetSubSystem(0, 0, 0, 0, "voice-pi", NetDeviceTypeEthernet);
    if (!net->Initialize(FALSE)) return say("net: it does not start");
    new Net;
    static const char *const orders[] = { "cmd/reboot", NULL };
    broker_start(net, SERVER, BROKER_PORT, orders);
    new Sender;
}
