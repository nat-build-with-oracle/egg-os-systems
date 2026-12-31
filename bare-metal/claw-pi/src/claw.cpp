// See claw.h. This file is a part of listen.cpp, which includes it at its end: so neither the Makefile nor pi.h of Flow OS has to know of it.
//
// An order must never run twice. So each one has a name that nobody else has, and as soon as all of it has left the Pi it never goes out again: from then on
// the Pi only asks what became of it. Whatever gets lost on the way, the worst is an order that did not run, and then the monitor says so.
//      POST PATH?phrase=NAME     the sound. The answer comes at once, and only says that it is there
//      GET /turn?phrase=NAME     {"text": "STATE|QUESTION|ANSWER|MODEL|TOKENS|TOOLS"}, STATE: ears, works, done, failed, nothing, unknown
//      GET /about                {"text": "MODEL|TOOLS|FOLDER"}: what stands at the side of the terminal
//                                While it works, ANSWER is the end of what the model thinks
//      POST PATH?so-far=NAME     {"text": WORDS}: the beginning of a sentence that somebody still says. It stays with nobody
//      POST /v1/orders?phrase=NAME&seconds=S&ears-ms=MS, and ?stop=NAME      with "ears = own": the words themselves, as text, instead of the sound. Else the same
//      GET /trace?phrase=NAME    {"text": "CLOCK|EARS|EARS MS|WAY|CLOCK|COMMAND MS|EXIT|BYTES|LETTERS|ERROR|CALLS"}: only for the page Debug, while it is there
// A sign for "enter" (U+23CE) is a new line in an answer, and stands between the tools. Each tool begins with + (done), ! (failed) or . (at work).
// Every sentence leaves a line on the monitor: it is there from the first sound on, paler as long as its words can still change, and if it does not become an
// order, it says why. Nothing of what was said goes to the log.
#include "claw.h"
#include "shell.h"
#include "live.h"
#include "fire.h"
#include "rest.h"
#include "../core/phrase.h"
#include "half.h"
#include "quiet.h"
#include "ownwords.h"
#include "../core/thai.h"
#include <circle/bcmrandom.h>
#include <math.h>

volatile bool claw;

namespace {

enum { TURNS = 8 };
enum { TRIES = 20000, ALONE = 60000, FORGET = 300000, LARGE = 8000, AGAIN = 400 };  // ms: for a bridge that is not there yet; that does not answer any more; for old turns;
                                                               // for a sentence that is no order on the page Flow; between two looks at a sentence that goes on
enum turn_state { NO_TURN, HEARS, WAITS, SENDS, ASKS, DONE, FAILED, LEFT };               // LEFT: a sentence that is no order; "note" says why
struct turn {
    enum turn_state state;
    char name[40];
    uint32_t began, ended;
    bool writes;                                               // "answer" still grows
    bool asks;                                                 // it is for an agent in herdr, and waits for the button. "answer" says so
    uint32_t asks_since, asks_heard;
    bool pale, old;                                            // the words may still change; LEFT: it has been there for a while
    unsigned times;                                            // LEFT: so many of the same kind, one after the other
    unsigned looks, slowest, back;                             // how its words came while it was said: as in "along"
    char question[1000], answer[1600], note[160], model[60], tokens[60], tools[600], thinks[900];
    bool quiet;                                                // the button was pressed before its answer was over: not a word of it any more
} turn[TURNS];
struct { bool there; char model[60], tools[200], folder[60]; } about;                    // the bridge, and what it says of the agent
unsigned orders, active;                                       // the newest one is turn[orders % TURNS]. The newest order is "active": behind it there may be some that are LEFT
struct recipient bridge;
char mark[20];                                                 // of this start of the Pi
int16_t *order;                                                // the sound of the one that runs
int order_samples;
enum { LINE_UP = 3, ASIDE = 2 };                               // so many more may wait until it is their turn; and so many that the bridge only listens to
struct levels { float all, top, room; };                       // of a sentence, in dB below the loudest there is
// The phrases that were said while an order runs, the oldest first. The bridge hears each of them at once: is it "หยุด"? "aside": there was no
// room for one more order, but it may say "หยุด" all the same
// "after": it belongs to a long talk of that name. piece > 0: it is the piece-th of it, and goes to the bridge at once; 0: its end, after so many pieces
struct { int16_t *sound; int samples; struct levels loud; bool aside, known; int tries; uint32_t since; struct turn said; char after[32]; int piece, pieces; float before;
         enum { NOT_YET, WRITING, WRITTEN, NO_USE } heard; unsigned id; int ms; char own[sizeof writing::text]; bool typed; int close; } waits[LINE_UP + ASIDE];      // from "heard" on: for its own ears, and for what was typed. close: it began so many ms after its own voice; -1: nothing was said before it
int lined;                                                     // all of them
unsigned serial;                                               // each order gets a number of its own, also one that turns out to be no words
uint64_t rest;                                                 // a phrase was too long: what goes on at this sample belongs to it
enum { MOST_SECONDS = 180 };                                   // of a long talk. After that nobody means an order
struct { char name[32]; int pieces; float seconds; bool lost; uint32_t cut; char words[1000]; struct turn said; } long_talk;        // it. lost: nothing of it goes out, and the monitor has said why
unsigned talks;
char order_after[32];                                          // of the order that runs, as in "waits"
int order_pieces;
// Its own ears: the words of long talks, piece by piece. Of one that nobody waits for any more the place is free again
struct whole { char of[32]; int pieces; char words[8000]; } wholes[LINE_UP + 2];
char order_words[sizeof whole::words + sizeof writing::text];  // of the order that runs
int order_ms;                                                  // so long it took to write them down
bool no_use;                                                   // the model on the card cannot be used: then the bridge listens
bool own_ears(void) { return settings.own_ears && pi && !no_use; }
enum { NOT_IN_WORDS, HEARD_HERE, TYPED } order_in;             // of the order that runs: the bridge gets words, and from where they are
const struct { const char *name; int x, w; } tabs[] = { { "Terminal", 12, 116 }, { "Flow", 132, 70 }, { "Debug", 206, 86 }, { "herdr", 296, 84 } };         // in the order of "which"
struct { int back; unsigned of; uint32_t at; } scrolled;       // the terminal without its newest turns, so many; when there were so many orders; since then
struct { char text[600]; bool thai; } typing;                  // the line on a keyboard that nobody has sent yet
bool muted;
enum which { TERMINAL, FLOW, DEBUG, HERDR, PAGES } on_top;             // which one: this is their order. FLOW: the large orb
uint32_t muted_at;
struct turn saying;                                            // what somebody says just now. NO_TURN: nobody does
uint64_t saying_first;                                         // where its sound begins
struct { int16_t *sound; int samples; uint64_t first; bool full; uint32_t at, not_before; unsigned times, slowest, back; } along;      // its beginning, for the bridge. back: so
                                                               // often a word went away again
volatile uint32_t voice_at;                                    // when it was sure the last time that somebody speaks
struct fire burning;                                           // core 1 moves it before each picture
float flames;                                                  // so much of it, 0 to 1
// For the page herdr: what the bridge knows of our agents (tools/herdr_view.py), only while the page is open. "last": the end of what the first of those shows that may be spoken to
struct { uint32_t asked; bool there, tried; char at[12], agents[1500], names[100], sign[4], since[16], last[1500]; } herd;
bool send_it;                                                  // the button was pressed while an order asked for it
bool fresh;                                                    // the page on the screen does not show the newest state
enum { VOICE_OFF = settings::VOICE_OFF, VOICE_JACK = settings::VOICE_JACK, VOICE_HOME = settings::VOICE_HOME, VOICE_HAT = settings::VOICE_HAT };
volatile int voice;                                            // VOICE_...: does it say its answers, too? voice.cpp
bool own_voice(void) { return voice == VOICE_JACK || voice == VOICE_HAT; }              // it comes out of this Pi
volatile bool speaks, hush;                                    // just now; and somebody does not want to hear it any more
uint32_t spoke;                                                // until then
volatile bool pauses;                                          // the model does something else before it goes on with the answer that was just heard
volatile bool voicing;                                         // an answer is on its way to the loudspeaker, also before its first sound
uint32_t quiet_at;                                             // when somebody has pressed for quiet the last time. 0: never
struct { char name[40], way[80], note[200], step[160]; int at, all, ms; } voiced;       // the last one that was heard, or not: its order, how it is made, a line that says it all; samples; until its sound came
char to_say[40];                                               // the name of the order whose answer nobody has heard yet
void say_next(const struct turn *t);                           // this one. voice.cpp
bool sounds(void), answers(void);                              // something is heard, or will be at once; or an order runs whose answer will be. voice.cpp

// For the page Debug: what went over the wire. "wire" is the last request; the others are those of the newest order
struct wire { bool used, by_air; uint32_t at, ms; size_t out, in; int status; char ip[20], wrong[120]; } wire;
struct debug {
    char name[40], mic[64], state[12];                         // of the order. state: as the bridge says it
    uint32_t began, asked, ended;
    double seconds, loud, top;                                 // the sound: how long, and dB below the loudest there is, all of it and its loudest moment
    struct wire post, turn, stop;
    unsigned polls, tries;
    bool whole, old;                                           // the trace is that of the end; the bridge knows of none
    char at[12], ears[210], heard[12], way[310], ran_at[12], ran[12], exit[20], bytes[12], letters[8], error[410], calls[1700];
    unsigned times, slowest, back;                             // the words while it was said
} debug;

struct turn *newest(void) { return &turn[active % TURNS]; }
unsigned waiting(void)                                         // those that are orders
{
    unsigned n = 0;
    for (int i = 0; i < lined; i++) n += !waits[i].aside && !waits[i].piece;
    return n;
}

void away(int i)                                               // the i-th one, and its sound
{
    auto w = waits[i];
    memset(w.sound, 0, (size_t)w.samples * sizeof *w.sound), memset(w.own, 0, sizeof w.own);
    for (lined--; i < lined; i++) waits[i] = waits[i + 1];
    waits[lined] = w, fresh = true;
}

bool busy(void) { return newest()->state == SENDS || newest()->state == ASKS; }
// Answers and tools come as one line
void lines_back(char *s)
{
    char *to = s;
    for (; *s; to++)
        if (!strncmp(s, "\u23ce", 3)) *to = '\n', s += 3;
        else *to = *s++;
    *to = 0;
}

int cut_up(char *s, char **part, int most)                     // at each "|" -> how many parts; those that are missing are ""
{
    int n = 0;
    for (int i = 0; i < most; i++) part[i] = (char *)"";
    while (n < most) {
        part[n++] = s;
        if (n == most || !(s = strchr(s, '|'))) break;
        *s++ = 0;
    }
    return n;
}

// A sentence that is no order leaves a line all the same. Several noises in a row share one: they must not push the answers away
void leave(const struct turn *said, const char *why)
{
    struct turn *t = &turn[orders % TURNS];
    const bool same = t->state == LEFT && !*t->question && !*said->question && !strcmp(t->note, why);
    if (!same && orders + 1 - active < TURNS) t = &turn[++orders % TURNS];
    const unsigned times = same ? t->times + 1 : 1;
    if (t != said) *t = *said;
    t->state = LEFT, t->pale = t->old = false, t->times = times, t->ended = now(), fresh = true;
    text(t->note, sizeof t->note, "%s", why);
}

void over(struct turn *t, enum turn_state state, const char *note, const char *how = "no answer")
{
    t->state = state, t->ended = debug.ended = now(), fresh = true;
    text(t->note, sizeof t->note, "%s", note);
    say("claw: order %u: %s after %.1f s", serial, state == DONE ? "an answer" : how, (t->ended - t->began) / 1000.);
}

// ---- the way to the bridge

enum got { GOT, REFUSED, NOT_ALL, NOBODY_KNOWS };              // NOT_ALL: something is missing at the bridge, so it cannot have begun with it

// r: a phrase, or NULL: only "head". words: the text of the answer, or why there is none
enum got talk(CNetSubSystem *net, CSocket *s, const struct speech_request *r, const char *head, unsigned patience, char *words, size_t size)
{
    static u8 some[FRAME_BUFFER_SIZE];                         // only the task "orders" comes here
    static struct speech_answer a;
    const size_t head_n = r ? 0 : strlen(head);
    const uint32_t since = now();
    const char *why = "bridge ตอบช้าเกินไป";
    speech_listen(&a, words, size);
    s->SetOptionSendTimeout(patience / 2 * 1000);
    bool all = false;
    for (size_t sent = 0; ago(since) < patience; ) {
        enum speech_state state = SPEECH_WAITS;
        const int n = s->Receive(some, sizeof some, MSG_DONTWAIT);
        if (n > 0) wire.in += (size_t)n;
        if (n) state = n > 0 ? speech_read(&a, some, (size_t)n) : speech_end(&a);
        wire.status = a.status;
        if (state == SPEECH_TEXT) return GOT;
        if (state == SPEECH_WRONG) {
            const bool refused = a.status >= 400;              // else it has hung up in the middle, or it is no bridge
            char copy[120];
            text(copy, sizeof copy, "%s", a.wrong ? a.wrong : "bridge วางสาย");
            text(words, size, "%s", copy);
            return refused ? REFUSED : all ? NOBODY_KNOWS : NOT_ALL;
        }
        const void *from = head + sent;
        size_t more = r ? speech_bytes(r, sent, &from) : head_n - sent;
        if (more > 4096) more = 4096;
        // Before the last piece goes out, not after it: an error does not say how much of it has arrived
        if (more && !all && sent + more >= (r ? r->n : head_n)) all = true;
        if (more && s->Send(from, (unsigned)more, 0) < 0) { why = "bridge วางสาย"; break; }
        sent += more, wire.out = sent;
        if (!net_link(net).up) { why = "เครือข่ายหลุด"; break; }                    // there may be another one: do not wait here
        if (!more && !n) let_others(5);
    }
    text(words, size, "%s", why);
    return all ? NOBODY_KNOWS : NOT_ALL;
}

enum got ways(const struct speech_request *r, const char *head, unsigned patience, char *words, size_t size)
{
    static bool by_air;                                        // the way that worked the last time comes first
    text(words, size, "ไม่มีเครือข่าย");
    for (int i = 0; i < 2; i++) {
        const bool air = i ? !by_air : by_air;
        CNetSubSystem *net = air ? wifi_net() : cable_net();
        if (!net || !net_link(net).up) continue;               // the cable is out: it still has its address, and a connection would hang for minutes
        CIPAddress address;
        CDNSClient names(net);
        text(words, size, "หาที่อยู่ของ bridge ไม่พบ");
        if (!names.Resolve(bridge.host, &address)) continue;
        CString ip;
        address.Format(&ip);
        text(wire.ip, sizeof wire.ip, "%s", (const char *)ip), wire.by_air = air;
        CSocket s(net, IPPROTO_TCP);
        text(words, size, "bridge ยังไม่ตอบ");
        if (s.Connect(address, (u16)bridge.port) < 0) continue;
        static int before = -1;
        if (before != air) say("claw: to the bridge over %s", air ? "Wi-Fi" : "the cable");
        before = by_air = air;
        return talk(net, &s, r, head, patience, words, size);
    }
    return NOT_ALL;
}

enum got ask(const struct speech_request *r, const char *head, unsigned patience, char *words, size_t size)
{
    wire = { }, wire.used = true, wire.at = now();
    const enum got got = ways(r, head, patience, words, size);
    wire.ms = ago(wire.at);
    if (got != GOT) text(wire.wrong, sizeof wire.wrong, "%s", words);
    return got;
}

class Orders : public CTask
{
public:
    Orders(void) : CTask(0x10000) { SetName("orders"); }
    void Run(void) override
    {
        for (;; let_others(20)) {
            struct turn *t = newest();
            words_so_far(), draft();
            write_down(), pieces(), nothing_behind();
            if (on_top == DEBUG && *debug.name && !debug.whole && t->state != SENDS && ago(debug.asked) > 600) trace();
            if (on_top == HERDR && (!herd.asked || ago(herd.asked) > 2000)) look_at_herdr();
            if (send_it) pressed(t);
            if (t->state == SENDS) send(t);
            else if (t->state == ASKS) {
                halt(t);
                if (t->state == ASKS) follow(t);
            } else if (lined) {
                halt(t);                                       // it ended a moment ago, and "หยุด" is for those that wait, too
                next();
            }
            else if (!asked || ago(asked) > (about.there ? 30000 : 3000)) who();
        }
    }

private:
    // Its own ears: the oldest one without words gets them, one after the other. It takes seconds, and nobody waits for it here
    void write_down(void)
    {
        static unsigned ids, id, number;                       // the one that is with the ears now, by our name and by theirs. 0: none
        if (!own_ears()) return;
        int i = 0;
        if (id) {
            struct spoken *k = &kept[number % KEPT];
            const struct writing &by = k->by[pi - writer];
            while (i < lined && waits[i].id != id) i++;        // it may be gone: "หยุด"
            const bool ends = by.state == SAID_DONE || by.state == SAID_FAILED;
            if (i < lined && by.state != SAID_FAILED) set(waits[i].said.question, sizeof waits[i].said.question, by.text, waits[i].after);
            if (!ends) return;
            id = 0;
            if (!ears) no_use = true, say("claw: the model on the card is of no use, the bridge writes down what is said");
            if (i < lined) {
                auto &w = waits[i];
                w.heard = by.state == SAID_DONE ? w.WRITTEN : w.NO_USE, w.ms = (int)ago(w.since), w.since = now();
                if (w.heard == w.WRITTEN) text(w.own, sizeof w.own, "%s", by.text);
                say("claw: its own ears: %.1f s of sound, written down after %d ms", (double)w.samples / PHRASE_RATE, w.ms);
            }
            memset(k->by[pi - writer].text, 0, sizeof by.text);                          // it stays nowhere but on the monitor
            return;
        }
        while (i < lined && waits[i].heard != waits[i].NOT_YET) i++;
        if (i == lined || pi->next.number || pi->now.number) return;
        auto &w = waits[i];
        w.heard = w.WRITING, id = w.id = ++ids, number = ++phrases;
        struct spoken *k = &kept[number % KEPT];
        memset(k, 0, sizeof *k);
        k->number = number, k->ended = now(), k->seconds = (float)w.samples / PHRASE_RATE, k->by[pi - writer].part = -1;
        memcpy(pi->next.sound, w.sound, (size_t)w.samples * sizeof *w.sound);
        pi->next.samples = w.samples, pi->next.ended = k->ended;
        pi->next.number = number;                              // from now on it is theirs
    }

    // The words of a long talk so far. make: there is none yet
    static struct whole *whole_of(const char *name, bool make)
    {
        for (struct whole &x : wholes) if (!strcmp(x.of, name)) return &x;
        for (struct whole &x : wholes) {
            bool needed = *x.of && !strcmp(x.of, long_talk.name);
            for (int i = 0; i < lined; i++) needed |= *x.of && !strcmp(x.of, waits[i].after);
            if (needed || !make) continue;
            memset(&x, 0, sizeof x), text(x.of, sizeof x.of, "%s", name);
            return &x;
        }
        return NULL;
    }

    // What the bridge gets from its own ears. The words are the last thing in it
    const char *in_words(const char *ask, const char *what)
    {
        static char head[sizeof order_words + 400];
        text(head, sizeof head, "POST /v1/orders?%s HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s",
             ask, bridge.host, bridge.port, (unsigned)strlen(what), what);
        return head;
    }

    // Somebody speaks for longer than there is room for: each piece goes to the bridge at once, also while an order runs. It gives back the words so far
    void pieces(void)
    {
        int i = 0;
        while (i < lined && !waits[i].piece) i++;
        if (i == lined || (int32_t)(now() - piece_again) < 0) return;
        static struct speech_request r;
        auto &w = waits[i];                                    // meanwhile others may come behind it, but nobody takes it away
        char path[80];
        text(path, sizeof path, "/v1/audio/pieces?of=%s&number=%d", w.after, w.piece - 1);        // not the path of an order: an older bridge would take it for one
        enum got got;
        if (!own_ears()) got = speech_ask(&r, bridge.host, bridge.port, path, "claw", w.sound, w.samples) ? ask(&r, NULL, 15000, words, sizeof words) : REFUSED;
        else {
            if (w.heard < w.WRITTEN) return;
            struct whole *x = w.heard == w.WRITTEN ? whole_of(w.after, w.piece == 1) : NULL;
            if (x && x->pieces == w.piece - 1 && strlen(x->words) + strlen(w.own) + 2 < sizeof x->words) {
                const size_t n = strlen(x->words);
                text(x->words + n, sizeof x->words - n, "%s%s", n && *w.own ? " " : "", w.own), x->pieces++;
                text(words, sizeof words, "%s", ending(x->words, sizeof waits[0].said.question)), got = GOT;
            } else got = REFUSED, w.tries = 3;                 // half of it is no order
        }
        const bool same = !strcmp(w.after, long_talk.name);
        if (got == GOT) {
            say("claw: piece %d of a long talk: %.1f s, %.0f dB", w.piece, (double)w.samples / PHRASE_RATE, w.loud.all);
            if (same) set(long_talk.words, sizeof long_talk.words, words);
            for (int k = i + 1; k < lined; k++) if (!strcmp(waits[k].after, w.after) && *words) set(waits[k].said.question, sizeof waits[k].said.question, words);
            return away(i);
        }
        piece_again = now() + 1000;
        if (got == REFUSED ? ++w.tries < 3 : ago(w.since) < TRIES) return;
        say("claw: piece %d of a long talk has not arrived, nothing of it is sent", w.piece);
        static struct turn said;
        said = w.said;
        char after[sizeof w.after];
        text(after, sizeof after, "%s", w.after);
        for (int k = lined; k-- > 0; ) if (!strcmp(waits[k].after, after)) away(k);
        if (!same || !long_talk.lost) leave(&said, "ส่งไม่ถึง bridge ไม่ได้ส่งทั้งหมด");
        if (same) long_talk.lost = true;
    }

    // It was cut just where the voice ended, and nothing follows: then that was all of it
    void nothing_behind(void)
    {
        if (!rest || ago(long_talk.cut) < 500 || (cutter.open && cutter.first == rest)) return;
        rest = 0;
        if (long_talk.lost) return;
        const bool room = lined < LINE_UP + ASIDE && waiting() < LINE_UP && !muted;
        if (!room) return long_talk.lost = true, leave(&long_talk.said, muted ? "ปิดเสียงกลางประโยค ไม่ได้ส่ง" : "รออยู่ 3 คำสั่งแล้ว ไม่ได้รับคำสั่งนี้");
        auto &w = waits[lined];
        w.heard = w.WRITTEN, w.id = 0, w.ms = 0, *w.own = 0, w.typed = false;   // there is nothing to write down
        memset(w.sound, 0, PHRASE_RATE / 10 * sizeof *w.sound);
        w.said = long_talk.said, w.loud = { }, w.samples = PHRASE_RATE / 10, w.aside = false, w.known = true, w.tries = 0, w.since = now();
        text(w.said.note, sizeof w.said.note, "รออยู่"), text(w.said.question, sizeof w.said.question, "%s", long_talk.words);
        text(w.after, sizeof w.after, "%s", long_talk.name), w.piece = 0, w.pieces = long_talk.pieces, w.before = long_talk.seconds, lined++, fresh = true;
    }

    // "words" are those of the sentence that somebody is saying, as far as it goes
    void so_far(void)
    {
        if (saying.state == HEARS && saying_first == along.first && *words) {
            if (rest && saying_first == rest && *long_talk.words) {
                static char all[sizeof saying.question];
                text(all, sizeof all, "%s %s", long_talk.words, words), text(words, sizeof words, "%s", all);
            }
            size_t same = 0;
            while (saying.question[same] && saying.question[same] == words[same]) same++;
            along.times++, along.back += saying.question[same] != 0;
            const unsigned ms = ago(along.at);
            if (ms > along.slowest) along.slowest = ms;
            set(saying.question, sizeof saying.question, words);
        }
    }

    // The same with its own ears: the whole sentence so far, again and again. A sentence that is over never waits for this: the draft is given up. The board
    // writes 7 s down in 0.4 s, with three cores, and the picture is coarser meanwhile. So there is a pause after each, and they work for two fifths of the time at most
    void draft(void)
    {
        static unsigned number;                                // the one that is with the ears. 0: none
        static uint32_t since;
        if (!own_ears() || !ears) return;
        if (number) {
            struct spoken *k = &kept[number % KEPT];
            struct writing &by = k->by[pi - writer];
            const bool there = k->number == number, ends = !there || by.state == SAID_DONE || by.state == SAID_FAILED;
            bool other = saying.state != HEARS || saying_first != along.first;
            for (int i = 0; i < lined; i++) other |= waits[i].heard == waits[i].NOT_YET;
            if (!ends && !other) return;
            if (!ends) {
                if (pi->next.number == number) pi->next.number = 0;                    // not even begun
                else if (pi->now.number == number) ears_stop(ears);
            } else if (there && by.state == SAID_DONE && !other) {
                text(words, sizeof words, "%s", by.text);
                so_far();
            }
            if (there) memset(by.text, 0, sizeof by.text), k->number = 0;                // so nobody hears of what is given up
            const uint32_t took = ago(since);
            along.not_before = now() + (took * 3 / 2 > 600 ? took * 3 / 2 : 600), along.full = false, number = 0;
            return;
        }
        if (!along.full) return;
        if (pi->next.number || pi->now.number || saying.state != HEARS || saying_first != along.first) return (void)(along.full = false);
        number = ++phrases, since = now();
        struct spoken *k = &kept[number % KEPT];
        memset(k, 0, sizeof *k);
        k->number = number, k->ended = now(), k->seconds = (float)along.samples / PHRASE_RATE, k->by[pi - writer].part = -1;
        memcpy(pi->next.sound, along.sound, (size_t)along.samples * sizeof *along.sound);
        pi->next.samples = along.samples, pi->next.ended = k->ended;
        pi->next.number = number;
    }

    // The sentence goes on. What are its words so far? The bridge hears its beginning anew each time, as our ESP32 does it: that costs it 50 ms
    void words_so_far(void)
    {
        if (!along.full) return;
        if (own_ears()) return;                                // draft()
        static struct speech_request r;
        char path[sizeof bridge.path + sizeof mark + 20];
        text(path, sizeof path, "%s?so-far=%s-now", bridge.path, mark);
        const enum got got = about.there && speech_ask(&r, bridge.host, bridge.port, path, "claw", along.sound, along.samples) ? ask(&r, NULL, 2000, words, sizeof words) : NOT_ALL;
        if (got != GOT) along.not_before = now() + (wire.status == 404 ? 30000 : 1500);  // an older bridge; or its ears are slow, as with their first sentence
        if (got == GOT) so_far();
        along.full = false;
    }

    void pause(uint32_t ms) { for (const uint32_t since = now(); ago(since) < ms && !send_it; let_others(20)) words_so_far(), draft(); }

    // The press that sends: a person stands there and wants it. Without it nothing reaches an agent in herdr
    void pressed(struct turn *t)
    {
        send_it = false;
        if (t->state != ASKS || !t->asks) return;
        char head[300];
        text(head, sizeof head, "POST /send?phrase=%s HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", t->name, bridge.host, bridge.port);
        const bool got = ask(NULL, head, 5000, words, sizeof words) == GOT;
        say("claw: order %u: the button, %s", serial, !got ? "but the bridge does not answer" : !strcmp(words, "sent") ? "sent" : "too late");
        t->asks = false, fresh = true;                         // what became of it says the next look
    }

    void look_at_herdr(void)
    {
        char head[300], *part[6];
        const auto get = [&](const char *more) {
            text(head, sizeof head, "GET /herdr%s HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nConnection: close\r\n\r\n", more, bridge.host, bridge.port);
            return ask(NULL, head, 5000, words, sizeof words) == GOT && cut_up(words, part, 6) >= 5;
        };
        const bool there = get("");
        herd.asked = now() | 1;
        if (there != herd.there || !herd.tried) herd.there = there, herd.tried = fresh = true;
        if (!there) return;
        lines_back(part[1]);
        set(herd.at, sizeof herd.at, part[0]), set(herd.agents, sizeof herd.agents, part[1]), set(herd.names, sizeof herd.names, part[2]);
        char name[40], more[60];
        size_t n = 0;
        while (herd.names[n] && !strchr(" ,\n", herd.names[n]) && (unsigned char)herd.names[n] < 128 && n < sizeof name - 1) name[n] = herd.names[n], n++;
        name[n] = 0;
        if (!n) return;
        text(more, sizeof more, "?agent=%s", name);
        if (!get(more)) return;
        lines_back(part[3]);
        set(herd.sign, sizeof herd.sign, part[1]), set(herd.since, sizeof herd.since, part[2]), set(herd.last, sizeof herd.last, part[3]);
    }

    void who(void)                                             // is the bridge there, and which agent?
    {
        if (!wifi_net() && !cable_net()) return;
        char head[200];
        text(head, sizeof head, "GET /about HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nConnection: close\r\n\r\n", bridge.host, bridge.port);
        const bool there = ask(NULL, head, 3000, words, sizeof words) == GOT;
        asked = now();
        if (there != about.there) about.there = there, fresh = true;
        if (!there) return;
        char *part[3];
        cut_up(words, part, 3);
        set(about.model, sizeof about.model, part[0]), set(about.tools, sizeof about.tools, part[1]), set(about.folder, sizeof about.folder, part[2]);
    }

    void trace(void)                                           // what only the bridge knows. An older one says "no" to this
    {
        const bool last = !busy();
        char head[300];
        text(head, sizeof head, "GET /trace?phrase=%s HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nConnection: close\r\n\r\n", debug.name, bridge.host, bridge.port);
        const enum got got = ask(NULL, head, 3000, words, sizeof words);
        debug.asked = now();
        if (got == REFUSED) debug.old = debug.whole = fresh = true;
        else if (got != GOT) debug.whole = last && ++debug.tries == 3;
        if (got != GOT) return;
        char *part[11];
        if (cut_up(words, part, 11) < 10) return;
        lines_back(part[10]);
        struct { char *to; size_t size; } const all[] = { { debug.at, sizeof debug.at }, { debug.ears, sizeof debug.ears }, { debug.heard, sizeof debug.heard }, { debug.way, sizeof debug.way },
            { debug.ran_at, sizeof debug.ran_at }, { debug.ran, sizeof debug.ran }, { debug.exit, sizeof debug.exit }, { debug.bytes, sizeof debug.bytes }, { debug.letters, sizeof debug.letters },
            { debug.error, sizeof debug.error }, { debug.calls, sizeof debug.calls } };
        for (int i = 0; i < 11; i++) set(all[i].to, all[i].size, part[i]);
        debug.whole = last;
    }

    // The last letters of a text for which there is not enough room, from a whole one on
    static const char *ending(const char *s, size_t size)
    {
        const size_t n = strlen(s);
        if (n >= size) for (s += n - size + 1; (*s & 0xc0) == 0x80; ) s++;
        return s;
    }

    // The same with the words that it has heard of a long talk before that
    static void set(char *to, size_t size, const char *what, const char *after)
    {
        static char all[sizeof whole::words + sizeof writing::text];
        const struct whole *x = *after ? whole_of(after, false) : NULL;
        text(all, sizeof all, "%s%s%s", x ? x->words : "", x && *x->words && *what ? " " : "", what);
        if (*all) set(to, size, ending(all, size));
    }

    static void set(char *to, size_t size, const char *what)
    {
        if (!strcmp(to, what) || (strlen(what) >= size && !strncmp(to, what, size - 1))) return;
        text(to, size, "%s", what), fresh = true;
    }

    // Does one of those that wait say "หยุด"? Then the order that runs has ended when the answer comes, and all that was said before goes, too
    void halt(struct turn *t)
    {
        int i = 0;
        while (i < lined && waits[i].known) i++;
        if (i == lined || (!busy() && !i && !waits[i].aside)) return;                  // nothing runs or waits before it: an order like all others
        static struct speech_request r;
        char path[sizeof bridge.path + sizeof t->name + 10];
        text(path, sizeof path, "%s?stop=%s", bridge.path, *t->name ? t->name : "nobody-0");
        auto &w = waits[i];                                    // meanwhile others may come behind it, but nobody takes it away
        enum got got;
        if (!own_ears() && !w.typed) {
            if (!speech_ask(&r, bridge.host, bridge.port, path, "claw", w.sound, w.samples)) { w.known = true; return; }
            got = ask(&r, NULL, 15000, words, sizeof words);
        } else {
            if (w.heard < w.WRITTEN) return;
            text(path, sizeof path, "stop=%s", *t->name ? t->name : "nobody-0");
            if (w.heard == w.NO_USE || !*w.own) text(words, sizeof words, "no"), got = GOT;
            else got = ask(NULL, in_words(path, w.own), 5000, words, sizeof words);
        }
        debug.stop = wire;
        if (got != GOT) {                                      // the bridge is away: again in a moment, as long as the order runs
            w.known = (got == REFUSED && ++w.tries == 3) || (!busy() && ago(w.since) > TRIES);
        } else if (strcmp(words, "stopped")) {
            w.known = true;
        } else {
            unsigned gone = 0;
            static struct turn stop;
            stop = w.said;
            for (int k = 0; k <= i; k++) gone += k < i && !waits[0].aside && !waits[0].piece, away(0);
            say("claw: stop, and %u that waited are gone", gone);
            if (gone) text(words, sizeof words, "หยุดแล้ว ยกเลิกที่รออยู่ %u คำสั่งด้วย", gone);
            if (gone || !busy()) leave(&stop, gone ? words : "หยุดแล้ว");                    // else the order itself says so
            return;
        }
        if (w.known && w.aside) leave(&w.said, w.said.note), away(i);
    }

    void next(void)
    {
        if (!lined || waits[0].aside || waits[0].piece) return;
        auto &w = waits[0];
        *order_words = 0, order_ms = w.ms, order_in = w.typed ? TYPED : own_ears() ? HEARD_HERE : NOT_IN_WORDS;
        if (order_in) {
            if (w.heard < w.WRITTEN) return;
            struct whole *x = w.pieces ? whole_of(w.after, false) : NULL;
            if (w.heard == w.NO_USE || (w.pieces && (!x || x->pieces != w.pieces))) return leave(&w.said, "ถอดเสียงไม่ได้ ตัวถอดเสียงมีปัญหา"), away(0);
            text(order_words, sizeof order_words, "%s%s%s", x ? x->words : "", x && *x->words && *w.own ? " " : "", w.own);
            if (x) memset(x, 0, sizeof *x);
        }
        if (order_in == HEARD_HERE && !w.pieces && w.close >= 0) {
            const bool own = w.close <= ECHO_WITHIN && echo_of(order_words, newest()->answer);
            say("claw: %.1f s of sound began %d ms after its own voice%s", (double)w.samples / PHRASE_RATE, w.close, own ? ", with the same words: its own, no order" : "");
            if (own) return leave(&w.said, "เป็นเสียงของตัวเอง ไม่ใช่คำสั่ง"), away(0);
        }
        int16_t *old = order;
        order = w.sound, order_samples = w.samples, w.sound = old;
        const struct levels loud = w.loud;
        const double seconds = w.before + (double)w.samples / PHRASE_RATE;
        text(order_after, sizeof order_after, "%s", w.after), order_pieces = w.pieces;
        struct turn *t = &turn[active = ++orders, active % TURNS];
        *t = w.said, *t->note = 0;                             // with the words that were seen so far
        debug = { }, debug.times = w.said.looks, debug.slowest = w.said.slowest, debug.back = w.said.back;
        w.samples = 0, away(0);
        text(t->name, sizeof t->name, "%s-%u", mark, ++serial);
        t->began = now(), t->state = SENDS, fresh = true;
        text(debug.name, sizeof debug.name, "%s", t->name), text(debug.mic, sizeof debug.mic, "%s", order_in == TYPED ? "keyboard" : mic().name);
        debug.began = t->began, debug.seconds = seconds;
        debug.loud = loud.all, debug.top = loud.top;
        if (order_in == TYPED) return say("claw: order %u: typed", serial);
        say("claw: order %u: %.1f s of sound, %.0f dB, loudest %.0f, the room %.0f", serial, seconds, loud.all, loud.top, loud.room);
        if (order_pieces) say("claw: order %u: a long talk, the end of %d pieces", serial, order_pieces);
    }

    void send(struct turn *t)
    {
        static struct speech_request r;
        char path[sizeof bridge.path + sizeof t->name + sizeof order_after + 40], after[sizeof order_after + 20] = "";
        if (order_pieces) text(after, sizeof after, "&after=%s&pieces=%d", order_after, order_pieces);
        text(path, sizeof path, "%s?phrase=%s%s", bridge.path, t->name, after);
        const bool own = order_in != NOT_IN_WORDS;
        const char *head = NULL;
        if (order_in == TYPED) text(path, sizeof path, "phrase=%s&typed", t->name), head = in_words(path, order_words);
        else if (own) text(path, sizeof path, "phrase=%s&seconds=%.1f&ears-ms=%d", t->name, debug.seconds, order_ms), head = in_words(path, order_words);
        else if (!speech_ask(&r, bridge.host, bridge.port, path, "claw", order, order_samples)) return over(t, FAILED, "ที่อยู่ของ bridge ไม่ถูกต้อง");
        for (;; let_others(1000)) {
            const enum got got = own ? ask(NULL, head, 15000, words, sizeof words) : ask(&r, NULL, 15000, words, sizeof words);
            debug.post = wire, fresh = true;
            if (got == REFUSED) return over(t, FAILED, own && wire.status == 404 ? "bridge รุ่นเก่า ยังไม่รับข้อความ" : words);
            if (got != NOT_ALL) break;                         // GOT; or nobody knows, and then the bridge will say it
            if (ago(t->began) > TRIES) return over(t, FAILED, words);
            note(t, words);
        }
        memset(order, 0, (size_t)order_samples * sizeof *order), memset(order_words, 0, sizeof order_words);
        t->state = ASKS, heard = now();
        note(t, "");
    }

    void follow(struct turn *t)
    {
        char head[300];
        text(head, sizeof head, "GET /turn?phrase=%s HTTP/1.1\r\nHost: %s:%d\r\nAccept: application/json\r\nConnection: close\r\n\r\n", t->name, bridge.host, bridge.port);
        const enum got got = ask(NULL, head, 5000, words, sizeof words);
        debug.turn = wire, debug.polls++;
        if (got != GOT) {
            if (ago(heard) > ALONE) return over(t, FAILED, "bridge ไม่ตอบแล้ว ไม่รู้ว่าคำสั่งนี้เป็นอย่างไร");
            note(t, words);
            return let_others(1000);
        }
        heard = now();
        note(t, "");
        char *part[6];
        if (cut_up(words, part, 6) < 3) return over(t, FAILED, "ปลายทางไม่ใช่ bridge");
        set(debug.state, sizeof debug.state, words);
        if (!about.there) about.there = fresh = true;
        lines_back(part[2]), lines_back(part[5]);
        const char *question = part[1], *answer = part[2];
        if (*question) {
            set(t->question, sizeof t->question, question);
            if (t->pale) t->pale = false, fresh = true;
        }
        set(t->model, sizeof t->model, part[3]), set(t->tokens, sizeof t->tokens, part[4]), set(t->tools, sizeof t->tools, part[5]);
        if (!strcmp(words, "done")) {
            text(t->answer, sizeof t->answer, "%s", answer);
            asked = 0;                                         // the bridge may know more of the agent now
            over(t, DONE, "");
            return say_next(t);                                // with "jack" this is only for what is left of it
        }
        if (!strcmp(words, "nothing")) {                       // a noise, or one word: no order, but it says so
            say("claw: order %u: %s", serial, t->asks ? "nobody pressed the button, not sent" : strstr(answer, "ใกล้ขึ้น") ? "hardly a word in so long a sound" : *question ? "too short" : "no words");
            t->asks = false;
            debug.ended = now(), active--;
            static struct turn no;
            no = *t, text(no.question, sizeof no.question, "%s", question);
            if (orders - active == 1) memset(t, 0, sizeof *t), orders--;                     // it is the newest one: its place is free again
            else t->state = LEFT, t->times = 1, t->pale = false, t->ended = now(), text(t->question, sizeof t->question, "%s", question), text(t->note, sizeof t->note, "%s", answer), fresh = true;
            if (t->state != LEFT) leave(&no, answer);
            return;
        }
        set(t->thinks, sizeof t->thinks, !strcmp(words, "works") ? answer : "");
        const bool wrote = t->writes;
        t->writes = !strcmp(words, "writes");
        if (t->writes && !wrote && own_voice()) say_next(t);   // it speaks while the answer is still being written
        const bool asks = !strcmp(words, "asks");
        if (asks != t->asks) t->asks = asks, t->asks_since = now(), fresh = true;
        if (asks) t->asks_heard = now();
        set(t->answer, sizeof t->answer, t->writes || asks ? answer : "");
        if (!strcmp(words, "failed")) return over(t, FAILED, answer);
        if (!strcmp(words, "stopped")) return over(t, FAILED, answer, "stopped");
        if (!strcmp(words, "unknown")) return over(t, FAILED, "bridge เริ่มใหม่ คำสั่งนี้หายไป");
        pause(*t->thinks || *t->tools || t->writes || asks ? 300 : 700);
    }

    void note(struct turn *t, const char *what)
    {
        if (!strcmp(t->note, what)) return;
        text(t->note, sizeof t->note, "%s", what);
        fresh = true;
    }

    uint32_t piece_again = 0;                                  // when a piece that did not arrive goes out once more
    uint32_t heard = 0, asked = 0;                             // when the bridge has answered last; and when it was asked for itself
    char words[4000];
};

// ---- the monitor: design/README.md. What stands there gets ready here, on core 0, in small steps, while the older view is on the screen.
// The terminal is a finished picture, and core 1 copies it only when it is new. So with it only the small orb has to be calculated each time

#include "banner.h"

enum : uint32_t {
    GROUND = 0x0d0d0e, SIDE = 0x121214, BAR = 0x161618, EDGES = 0x2c2c30, GREEN = 0x2fb37a, TICK = 0x4cc26b, TEAL = 0x14a3a3, WHITE = 0xffffff,
    PAPER = 0xededef, GREY = 0xa9a9ae, LABEL = 0x77777c, CREAM = 0xfff3d6, SKY = 0x9fd8f5, YELLOW = 0xffd257, RED = 0xe06c5a,
};
enum { ROWS = 32, MOST = 24, LETTERS = 700 };                  // rows for one step; lines of one text; its letters
struct view {
    enum which page;
    unsigned number;                                           // each one has its own
    uint32_t *canvas;                                          // the terminal or the page Debug, all of the screen
    struct plate words;                                        // the page Flow: what lies over the orb
    struct { int x, y; uint32_t colour; char what[80]; } line[12];     // and its small lines at the top left
    int lines;
} views[2];
int on_screen = -1, seen_by_1 = -1;                            // as in listen.cpp
struct { int x, y, w, h; struct flow *flow; } orb;             // the small one
const struct letters *mono = &letters_small;

class Keys : public CTask                                      // what a keyboard types: below, beside the button
{
public:
    Keys(void) { SetName("keys"); }
    void Run(void) override;
private:
    static void enter(void);
};

class Monitor : public CTask
{
public:
    Monitor(void) : CTask(0x10000) { SetName("monitor"); }
    void Run(void) override
    {
        if (!screen.w) return;
        if (!lay()) return say("claw: there is not enough memory for the monitor");
        bool there = false, watched = false, far = false;      // far: somebody speaks from a browser
        uint32_t second = 0;
        for (int next = 0;; let_others(20)) {
            claw_tell_rest();
            if (there != mic().there) there = !there, fresh = true;
            if (watched != live_watched()) watched = !watched, fresh = true;
            if (far != live_speaks()) far = !far, fresh = true;
            if (saying.state == HEARS && !cutter.open) saying.state = NO_TURN, fresh = true;
            if (struct turn *t = &turn[orders % TURNS]; t->state == LEFT && !t->old && ago(t->ended) > LARGE) t->old = fresh = true;
            for (struct turn &t : turn)
                if ((t.state == DONE || t.state == FAILED || (t.state == LEFT && !busy())) && ago(t.ended) > FORGET) memset(&t, 0, sizeof t), fresh = true;
            if (*debug.name && debug.ended && ago(debug.ended) > FORGET) debug = { }, fresh = true;
            if ((busy() || saying.state == HEARS) && now() / 1000 != second) fresh = true;                        // the seconds run
            if (!fresh) continue;
            fresh = false, second = now() / 1000;
            draw(&views[next]);
            __atomic_store_n(&on_screen, next, __ATOMIC_RELEASE);
            while (__atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE) != next) let_others(5);
            next = !next;
        }
    }

    static void grey(uint32_t *rows, size_t pitch, int width, int n)                   // muted: no colours, and darker
    {
        for (int y = 0; y < n; y++) {
            uint32_t *row = (uint32_t *)((char *)rows + (size_t)y * pitch);
            for (int x = 0; x < width; x++) row[x] = (((row[x] >> 16 & 255) * 54 + (row[x] >> 8 & 255) * 104 + (row[x] & 255) * 18) >> 8) * 0x10101;
        }
    }

private:
    int scale = 1000;                                          // of all lengths, which are those of a monitor with 1280x720. 1000: as they are
    int px(int length) { return (length * scale + 500) / 1000; }
    int letter_size(int size) { return px(size) < 14 ? 14 : px(size); }                // smaller, and nobody can read Thai

    bool lay(void)
    {
        scale = (int)least((unsigned)screen.w * 1000 / 1280, (unsigned)screen.h * 1000 / 720);
        if (scale < 640) scale = 640;
        if (scale >= 1400) mono = &letters_large;
        side = px(248) & ~7;
        orb.w = side, orb.h = px(240) & ~7, orb.x = 0, orb.y = screen.h - px(307);
        left = side + px(29), wide = screen.w - left - px(24);
        const int largest = letter_size(50);
        for (struct view &v : views) {
            struct plate &p = v.words;
            p.x = screen.w * 6 / 100, p.w = screen.w - 2 * p.x, p.y = screen.h * 45 / 100, p.h = screen.h - p.y;
            p.px = (uint16_t *)memory((size_t)p.w * (size_t)p.h * sizeof *p.px);
            v.canvas = (uint32_t *)memory((size_t)screen.w * (size_t)screen.h * sizeof *v.canvas);
            if (!p.px || !v.canvas) return false;
        }
        strip.w = screen.w, strip.h = 2 * largest;
        strip.px = (uint16_t *)memory((size_t)strip.w * (size_t)strip.h * sizeof *strip.px);
        const size_t ink = thai_work(largest), halo = thai_halo_work(views[0].words.w, ROWS, px(14));
        work = (uint8_t *)memory(ink > halo ? ink : halo);
        char *room = (char *)memory(flow_size(orb.w, orb.h) + 64);
        if (!strip.px || !work || !room) return false;
        orb.flow = flow_start(room + (64 - (uintptr_t)room % 64), orb.w, orb.h);
        flow_over(orb.flow, beside, NULL);
        flow_quality(orb.flow, 2);
        return fresh = true;
    }

    // What lies around the small orb is the side of the terminal
    static void beside(void *, uint32_t *rows, size_t pitch, int width, int y0, int y1)
    {
        const struct view *v = &views[__atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE)];
        const float r = (0.43f + 0.07f * flames) * (float)orb.h, edge = 6 + 0.035f * flames * (float)orb.h, soft = r - edge;       // the flames need more room, and end softly
        if (muted) grey(rows, pitch, width, y1 - y0);
        for (int y = y0; y < y1; y++) {
            uint32_t *row = (uint32_t *)((char *)rows + (size_t)(y - y0) * pitch);
            const uint32_t *under = v->canvas + (orb.y + y) * screen.w + orb.x;
            const float dy = (float)y + 0.5f - 0.5f * (float)orb.h;
            for (int x = 0; x < width; x++) {
                const float dx = (float)x + 0.5f - 0.5f * (float)width, far = dx * dx + dy * dy;
                if (far <= soft * soft) continue;
                const uint32_t part = far >= r * r ? 256 : (uint32_t)((sqrtf(far) - soft) * (256 / edge)), stays = 256 - part, p = row[x], u = under[x];
                row[x] = (((p & 0xff00ff) * stays + (u & 0xff00ff) * part) >> 8 & 0xff00ff) | (((p & 0xff00) * stays + (u & 0xff00) * part) >> 8 & 0xff00);
            }
        }
        live_orb(rows, pitch, width, y0, y1);
    }

    // ---- on the canvas

    void box(int x, int y, int w, int h, uint32_t colour)
    {
        for (int row = y < 0 ? 0 : y; row < y + h && row < screen.h; row++)
            for (int i = x < 0 ? 0 : x; i < x + w && i < screen.w; i++) into->canvas[row * screen.w + i] = colour;
    }

    // Letters of equal width -> where the next one stands. y: the top of the line. They have no Thai, as in the name of a file: then the others
    int small(int x, int y, uint32_t colour, const char *what)
    {
        static char copy[sizeof status];
        text(copy, sizeof copy, "%s", what);                   // it may be "status", and others write there while this one waits
        if (!strstr(copy, "\xe0\xb8") && !strstr(copy, "\xe0\xb9")) {
            letters_draw(into->canvas, (size_t)screen.w * 4, screen.w, 0, screen.h, mono, x, y, copy, colour, 255);
            return x + signs(copy) * mono->w;
        }
        const int size = mono->h * 9 / 10;
        write(copy, size, x, y + mono->h * 3 / 4, wide, 0, 1, colour);
        return x + (letters ? length(0, size) : 0) + mono->w;
    }

    int read(const char *what, int size, int width)            // into "letter" and "begin": how many lines
    {
        letters = thai_read(letter, LETTERS + 1, what, strlen(what));
        for (int i = 0; i < letters; i++) letter[i].tone = 0;
        return letters ? thai_lines(letter, letters, width * THAI_EM / size, begin, MOST) : 0;
    }

    int length(int line, int size) { return thai_width(letter, begin[line], begin[line + 1]) * size / THAI_EM; }

    void put(int line, int size, int x, int base, uint32_t colour)                     // a line of what was read
    {
        const int above = size * 13 / 10, high = size * 19 / 10;
        const int y0 = base - above < 0 ? 0 : base - above, y1 = base - above + high > screen.h ? screen.h : base - above + high;
        struct plate p = strip;
        p.x = x, p.y = base - above, p.w = screen.w - x, p.h = high, p.colour[0] = colour;
        if (y0 >= y1 || p.w <= 0) return;
        memset(p.px, 0, (size_t)p.w * (size_t)p.h * sizeof *p.px);
        thai_ink(&p, work, size, 0, above * 256, letter, begin[line], begin[line + 1]);
        thai_draw(&p, into->canvas + y0 * screen.w, (size_t)screen.w * 4, screen.w, y0, y1, 256);
        let_others();
    }

    // A text from this place on, at most so many lines -> how many there are. ink: false only counts
    int write(const char *what, int size, int x, int base, int width, int pitch, int most, uint32_t colour, bool ink = true)
    {
        int n = read(what, size, width);
        if (n > most) n = most;
        for (int i = 0; i < n && ink; i++) put(i, size, x, base + i * pitch, colour);
        return n;
    }

    void middle(const char *what, int size, int x, int base, int width, uint32_t colour)
    {
        if (read(what, size, width)) put(0, size, x + (width - length(0, size)) / 2, base, colour);
    }

    static int signs(const char *s) { int n = 0; for (; *s; s++) n += (*s & 0xc0) != 0x80; return n; }

    // A tool, up to the end of its line -> behind it. what: "[tool: NAME] ", and the sign that comes after it
    static const char *tool(const char *s, char *what, size_t size, const char **sign, uint32_t *colour)
    {
        const char *end = strchr(s, '\n');
        const int n = end ? (int)(end - s) : (int)strlen(s);
        text(what, size, "[tool: %.*s] ", n - 1, s + 1);
        *sign = *s == '+' ? "✓" : *s == '!' ? "✗" : "…", *colour = *s == '+' ? TICK : *s == '!' ? RED : GREY;
        return s + n + (end != NULL);
    }

    // ---- the terminal

    void banner(int x, int y)                                  // each character is a cell of 10x20, drawn here: no font of ours has all of them
    {
        const int w = px(10), h = px(20), thin = px(2) < 1 ? 1 : px(2);
        int at = x;
        for (const char *s = thclaws_banner; *s; ) {
            if (*s == '\n') { s++, at = x, y += h; continue; }
            int n = 1;
            while ((s[n] & 0xc0) == 0x80) n++;
            const auto is = [&](const char *c) { return !strncmp(s, c, (size_t)n) && !c[n]; };
            if (is("█")) box(at, y, w, h, TEAL);
            else if (is("▄")) box(at, y + h / 2, w, h - h / 2, TEAL);
            else if (is("▀")) box(at, y, w, h / 2, TEAL);
            else if (is("▌")) box(at, y, w / 2, h, TEAL);
            else if (is("▐")) box(at + w / 2, y, w - w / 2, h, TEAL);
            else if (is("│")) box(at + (w - thin) / 2, y, thin, h, TEAL);
            else if (is("_")) box(at, y + h - thin, w, thin, TEAL);
            else if (is("∙")) box(at + w / 2 - thin, y + h / 2 - thin, 2 * thin, 2 * thin, TEAL);
            else if (is("/") || is("\\"))
                for (int i = 0; i < h; i++) box(at + (*s == '/' ? h - 1 - i : i) * (w - thin) / (h - 1), y + i, thin, 1, TEAL);
            at += w, s += n;
        }
    }

    static int banner_size(int *columns)                       // -> rows
    {
        int rows = 0, n = 0;
        *columns = 0;
        for (const char *s = thclaws_banner; *s; s++)
            if (*s == '\n') rows++, n = 0;
            else if ((*s & 0xc0) != 0x80 && ++n > *columns && *s != ' ') *columns = n;
        return rows;
    }

    int start(int y, bool ink)                                 // what stands there before the first order -> where the next begins
    {
        int columns;
        const int rows = banner_size(&columns), size = letter_size(20);
        if (columns * px(10) <= wide) {                        // whole or not at all
            if (ink) banner(left, y);
            y += rows * px(20);
        }
        y += px(30);
        if (ink) write("thClaws OS · พูดได้เลย ไม่ต้องพิมพ์", size, left, y, wide, 0, 1, GREY);
        y += px(18);
        if (ink && !about.there) write("ยังติดต่อ bridge ไม่ได้", size, left, y + size, wide, 0, 1, YELLOW);
        else if (ink && *about.model) {
            text(status, sizeof status, "[cwd] %s → model: %s", about.folder, about.model);
            small(left, y, GREY, status);
        }
        return y + mono->h + px(20);
    }

    const char *doing(const struct turn *t)
    {
        const char *what = t->state == HEARS ? "กำลังฟัง" : t->state == SENDS ? "กำลังส่ง" : t->writes ? "กำลังเขียน" : *t->question && !t->pale ? "กำลังคิด" : "กำลังถอดเสียง";
        text(status, sizeof status, "%s %u วินาที%s%s", what, (unsigned)(ago(t->began) / 1000), *t->note ? " · " : "", t->note);
        return status;
    }

    // An order and what came of it -> where the next one begins. What would stand below "bottom" is left out, and "…" says so
    int block(const struct turn *t, int y, int bottom, bool ink)
    {
        if (t->state == LEFT || t->state == WAITS) {           // one small line: what was heard, and why it is no order (yet)
            const int size = letter_size(20), high = px(40);
            if (!ink || y + high > bottom) return y + high;
            static char one[sizeof t->question + sizeof t->note + 40];
            write(">", size, left, y + size, px(29), 0, 1, LABEL);
            int x = left + px(29);
            text(one, sizeof one, *t->question ? "“%s”" : "...", t->question);
            const int room = wide - px(29);
            if (read(one, size, room * 6 / 10) > 1) thai_cut(one, sizeof one, room * 6 / 10, size);
            if (read(one, size, room)) put(0, size, x, y + size, GREY), x += length(0, size) + px(14);
            text(one, sizeof one, t->times > 1 && t->state == LEFT ? "%s (%u ครั้ง)" : "%s", t->note, t->times);
            write(one, size, x, y + size, left + wide - x, 0, 1, t->state == WAITS || !*t->question ? (uint32_t)LABEL : (uint32_t)YELLOW);
            return y + high;
        }
        const int size = letter_size(28), pitch = px(50), indent = px(29);
        if (ink) write(">", size, left, y + size, indent, 0, 1, GREY);
        const int rows = (bottom - y) / px(42);
        y += px(42) * write(*t->question ? t->question : "...", size, left + indent, y + size, wide - indent, px(42), rows < 1 ? 1 : rows < 6 ? rows : 6, t->pale ? GREY : WHITE, ink);
        y += px(8);
        for (const char *s = t->tools, *sign; *s; y += mono->h + px(15)) {
            uint32_t colour;
            s = tool(s, status, sizeof status, &sign, &colour);
            if (ink && y + mono->h <= bottom) small(small(left, y, GREY, status), y, colour, sign);
        }
        if (t->state == ASKS && *t->thinks) {                  // the end of what the model thinks, while it does
            const int small_size = letter_size(20), step = px(32), most = (bottom - y) / step - 2;
            if (most > 0) y += step * write(t->thinks, small_size, left, y + small_size, wide, step, most < 4 ? most : 4, LABEL, ink) + px(6);
        }
        y += px(6);
        const bool asks = t->state == ASKS && t->asks;
        const uint32_t colour = t->state == DONE ? PAPER : t->state == FAILED || asks ? YELLOW : GREY;
        static char one[sizeof t->answer];
        const bool grows = t->state == ASKS && t->writes;      // the answer as far as it is there. How long it takes stands below it, in small letters
        for (const char *s = t->state == DONE || grows || asks ? t->answer : t->state == FAILED ? t->note : doing(t); *s; ) {
            const char *end = strchr(s, '\n');
            const int n = end ? (int)(end - s) : (int)strlen(s);
            text(one, sizeof one, "%.*s", n, s);
            s += n + (end != NULL);
            const int room = (bottom - y) / pitch, need = read(one, size, wide);
            for (int i = 0; i < need && i < room && ink; i++) put(i, size, left, y + size + i * pitch, colour);
            if (need > room || (*s && need == room)) {
                if (ink) small(left, bottom - mono->h, GREY, "…");
                return bottom;
            }
            y += need * pitch;
        }
        if (grows) {
            if (ink && y + mono->h <= bottom) small(left, y, LABEL, doing(t));
            y += mono->h + px(8);
        }
        if (t->state == DONE) {
            text(status, sizeof status, *t->tokens ? "[tokens: %s · %us]" : "[%s%us]", t->tokens, (unsigned)((t->ended - t->began + 500) / 1000));
            if (ink && y + mono->h <= bottom) small(left, y, GREY, status);
            y += mono->h + px(8);
        }
        if ((grows || t->state == DONE || t->state == FAILED) && *voiced.note && !strcmp(voiced.name, t->name)) {   // what becomes of its voice
            const int small_size = letter_size(20), full = least(wide, px(560));
            if (ink && speaks && y + px(6) <= bottom) box(left, y, full, px(6), EDGES);
            if (ink && speaks && voiced.all && y + px(6) <= bottom) box(left, y, (int)((long)full * least(voiced.at, voiced.all) / voiced.all), px(6), YELLOW);
            if (speaks) y += px(14);
            y += px(32) * write(voiced.note, small_size, left, y + small_size, wide, px(32), 1, speaks ? YELLOW : GREY, ink && y + small_size <= bottom);
        }
        else if (t->state == DONE && *t->note) {               // or why it never got one
            const int small_size = letter_size(20);
            y += px(32) * write(t->note, small_size, left, y + small_size, wide, px(32), 1, GREY, ink && y + small_size <= bottom);
        }
        return y + px(14);
    }

    // Shorter, so that it fits into this width, with "…" at its end
    void thai_cut(char *what, size_t size, int width, int letters_high)
    {
        for (size_t n = strlen(what); n > 8 && read(what, letters_high, width) > 1; ) {
            n -= n / 12 + 3;
            while (n && ((unsigned char)what[n] & 0xc0) == 0x80) n--;
            text(what + n, size - n, "…”");
            n = strlen(what) - 6;
        }
    }

    void sides(enum which at)
    {
        const int bar = px(50), edge = px(23), tab = letter_size(18), label = letter_size(14), name = letter_size(18), dot = px(5);
        for (int y = 0; y < screen.h; y += ROWS, let_others()) box(0, y, screen.w, ROWS, GROUND), box(0, y, side, ROWS, SIDE);
        box(0, 0, screen.w, bar, BAR), box(0, bar, screen.w, 1, EDGES), box(side, bar, 1, screen.h, EDGES);
        for (int i = 0; i < PAGES; i++) {
            const int x = px(tabs[i].x), w = px(tabs[i].w);
            if (i == at) box(x, 0, w, bar + 1, GROUND), box(x, bar - px(3), w, px(3), GREEN);
            middle(tabs[i].name, tab, x, px(32), w, i == at ? WHITE : GREY);
        }
        int right = screen.w - px(16);
        if (read("thClaws OS", tab, screen.w)) put(0, tab, right -= length(0, tab), px(32), GREY);
        if (live_watched() && read("มีคนดูจออยู่", tab, screen.w)) {       // whoever stands here has to know it
            put(0, tab, right -= px(28) + length(0, tab), px(32), RED);
            for (int y = -dot; y <= dot; y++) for (int x = -dot; x <= dot; x++) if (x * x + y * y <= dot * dot) box(right - px(14) + x, px(26) + y, 1, 1, RED);
        }

        const bool there = mic().there;
        middle(speaks ? "กำลังพูด" : muted ? "ปิดเสียงอยู่" : live_speaks() ? "ฟังจากเบราว์เซอร์" : there ? "ฟังอยู่" : "ไมค์ยังไม่พร้อม", letter_size(26), 0, screen.h - px(54), side, muted ? WHITE : CREAM);
        if (hat().there) middle(sounds() ? "กดปุ่มเพื่อหยุดพูด" : newest()->state == ASKS && newest()->asks ? "กดปุ่มเพื่อส่ง" : muted ? "กดปุ่มเพื่อฟังต่อ" : answers() ? "กดปุ่มเพื่อไม่ให้พูด" : "กดปุ่มเพื่อปิดเสียง", letter_size(17), 0, screen.h - px(21), side, GREY);
        if (!about.there && !*about.model) return;            // once it is known, it stays, with a grey dot while the bridge is away
        if (!*about.model) {                                   // whoever reads it wants to know, also that nobody knows
            write("MODEL", label, edge, px(88), side - edge, 0, 1, LABEL), write("bridge ไม่ได้บอก", letter_size(17), edge, px(118), side - edge, 0, 1, GREY);
            return;
        }
        const char *slash = strchr(about.model, '/');
        write("PROVIDER", label, edge, px(88), side - edge, 0, 1, LABEL);
        for (int y = -dot; y <= dot; y++) for (int x = -dot; x <= dot; x++) if (x * x + y * y <= dot * dot) box(edge + dot + x, px(113) + y, 1, 1, about.there ? GREEN : LABEL);
        text(status, sizeof status, "%.*s", slash ? (int)(slash - about.model) : (int)sizeof about.model, about.model);
        write(status, name, edge + px(17), px(119), side - edge - px(17), 0, 1, WHITE);
        text(status, sizeof status, "%.*s", (side - edge - px(6)) / mono->w, about.model);
        if (slash) small(edge, px(133), GREY, status);
        if (!*about.tools) return;
        write("TOOLS", label, edge, px(190), side - edge, 0, 1, LABEL);
        write(about.tools, letter_size(17), edge, px(220), side - edge - px(10), px(28), 4, PAPER);
    }

    // ---- the page Debug: the newest order, step by step, for a developer. Whatever the Pi has not seen itself comes from the bridge (/trace)

    const char *stamp(uint32_t when)                           // the clock is that of the bridge, as it was when the order came. Without it: s since the last word
    {
        static char out[16];
        int h, m, s;
        const auto two = [](const char *c) { return (c[0] - '0') * 10 + c[1] - '0'; };
        if (strlen(debug.at) != 8 || !debug.post.used) {
            text(out, sizeof out, "+%.1f", (double)(int32_t)(when - debug.began) / 1000);
            return out;
        }
        h = two(debug.at), m = two(debug.at + 3), s = two(debug.at + 6);
        const int32_t off = (int32_t)(when - debug.post.at - debug.post.ms);
        const int all = (h * 3600 + m * 60 + s + (off < 0 ? (off - 999) / 1000 : off / 1000) + 86400) % 86400;
        text(out, sizeof out, "%02d:%02d:%02d", all / 3600, all / 60 % 60, all % 60);
        return out;
    }

    static const char *size_of(size_t n, char (&out)[16])
    {
        n < 1000 ? text(out, sizeof out, "%u B", (unsigned)n) : text(out, sizeof out, "%.1f KB", (double)n / 1000);
        return out;
    }

    int at_row, low;                                           // the next row begins there; the last one ends there
    int row_high(void) { return mono->h + px(7); }
    // One row, or more if it is too long: time, what, and the rest in letters of equal width, or in others if there is Thai in it
    void row(const char *when, const char *what, uint32_t colour, const char *words, int most = 2)
    {
        const int x = left + 19 * mono->w, columns = (screen.w - px(16) - x) / mono->w, size = mono->h * 19 / 20;
        if (at_row + mono->h > low) return;
        if (*when) small(left, at_row, LABEL, when);
        if (*what) small(left + 9 * mono->w, at_row, TEAL, what);
        if (strstr(words, "\xe0\xb8") || strstr(words, "\xe0\xb9")) {
            const int pitch = row_high() + px(5), room = (low - at_row) / pitch;
            const int n = write(words, size, x, at_row + mono->h * 3 / 4, columns * mono->w, pitch, most < room ? most : room, colour);
            at_row += (n < 1 ? 1 : n) * pitch;
            return;
        }
        static char part[200];
        for (int i = 0; i < most && at_row + mono->h <= low; i++, at_row += row_high()) {
            size_t n = 0;                                      // bytes of this row: whole characters
            for (int c = 0; words[n] && c < columns && n < sizeof part - 5; c++) do n++; while ((words[n] & 0xc0) == 0x80);
            text(part, sizeof part, "%.*s", (int)n, words);
            small(x, at_row, colour, part);
            if (!*(words += n)) { at_row += row_high(); return; }
        }
    }

    void answer_of(const struct wire *w, const char *more)     // the row below a request
    {
        static char line[300];
        char out[16], in[16];
        const char *net = w->by_air ? "Wi-Fi" : "cable";
        if (*w->wrong && w->status) text(line, sizeof line, "→ HTTP %d · %s", w->status, w->wrong);
        else if (*w->wrong) text(line, sizeof line, "→ %s", w->wrong);
        else text(line, sizeof line, "→ HTTP %d%s", w->status, more);
        row("", "", *w->wrong ? YELLOW : PAPER, line);
        text(line, sizeof line, "  %s out, %s in, %u ms, %s, %s", size_of(w->out, out), size_of(w->in, in), (unsigned)w->ms, net, *w->ip ? w->ip : "no address");
        row("", "", GREY, line);
    }

    void draw_debug(void)
    {
        static char line[700];
        sides(DEBUG);
        const struct turn *t = newest();
        const bool ours = !strcmp(t->name, debug.name);        // no words in it: then the turn is gone, and this page says so
        low = screen.h - px(12), at_row = px(66);
        if (!*debug.name) {
            text(line, sizeof line, "http://%s:%d", bridge.host, bridge.port), row("", "bridge", PAPER, line);
            row("", "", about.there ? TICK : YELLOW, about.there ? "→ it answers" : "→ ยังติดต่อ bridge ไม่ได้");
            row("", "model", about.there && *about.model ? PAPER : GREY, about.there && *about.model ? about.model : "bridge ไม่ได้บอก");
            row("", "", GREY, "พูดคำสั่ง แล้วทุกขั้นตอนจะแสดงที่นี่");
            return;
        }
        text(line, sizeof line, "%s · %.1f s · %.0f dB, loudest %.0f dB", debug.mic, debug.seconds, debug.loud, debug.top), row(stamp(debug.began), "mic", PAPER, line);
        if (debug.times) text(line, sizeof line, "words so far: %u times, the slowest after %u ms, %u times one went away again", debug.times, debug.slowest, debug.back), row("", "", GREY, line);
        text(line, sizeof line, "http://%s:%d%s?phrase=%s", bridge.host, bridge.port, bridge.path, debug.name);
        row(debug.post.used ? stamp(debug.post.at) : "", "POST", WHITE, line);
        if (debug.post.used) answer_of(&debug.post, " · taken");
        if (debug.old) row("", "", YELLOW, "bridge รุ่นเก่า บอกรายละเอียดของขั้นต่อไปไม่ได้");
        if (*debug.at || *t->question) {
            text(line, sizeof line, "%s%s%s%s", *debug.ears ? debug.ears : "...", *debug.heard ? " · " : "", debug.heard, *debug.heard ? " ms" : "");
            row(debug.at, "ears", PAPER, line);
            if (ours && *t->question) text(line, sizeof line, "→ \"%s\"", t->question), row("", "", WHITE, line, 3);
            else if (!strcmp(debug.state, "nothing")) row("", "", YELLOW, "→ ไม่ใช่คำสั่ง ไม่ได้ส่งต่อ");
        }
        if (*debug.ran_at) {
            row(debug.ran_at, "command", PAPER, debug.way);
            const char *model = ours && *t->model ? t->model : about.model;
            text(line, sizeof line, "model %s", *model ? model : "bridge ไม่ได้บอก"), row("", "", *model ? SKY : GREY, line);
            char n[16];
            text(line, sizeof line, "→ %s · %.1f s · %s", *debug.exit ? debug.exit : "runs", (double)atoi_(debug.ran) / 1000, size_of((size_t)atoi_(debug.bytes), n));
            row("", "", !*debug.exit ? GREY : strcmp(debug.exit, "exit 0") ? RED : PAPER, line);
            if (*debug.error) row("", "", RED, debug.error, 3);
        }
        // Each request and each tool behind it, as the bridge tells it. The first sign: Q a request, A what came back, T a tool, R its result, E an error
        for (const char *s = debug.calls; *s; ) {
            const char *end = strchr(s, '\n');
            const int n = end ? (int)(end - s) : (int)strlen(s);
            const bool begins = (*s == 'Q' || *s == 'T') && n > 9;
            char when[12] = "";
            if (begins) text(when, sizeof when, "%.8s", s + 1);
            text(line, sizeof line, "%.*s", n - (begins ? 9 : 1), s + (begins ? 9 : 1));
            row(when, *s == 'Q' ? "request" : *s == 'T' ? "tool" : "", *s == 'E' ? RED : *s == 'A' || *s == 'R' ? GREY : PAPER, line);
            s += n + (end != NULL);
        }
        if (debug.polls) {
            text(line, sizeof line, "/turn?phrase=%s · no. %u%s%s", debug.name, debug.polls, *debug.state ? " → " : "", debug.state), row(stamp(debug.turn.at), "GET", PAPER, line);
            if (*debug.turn.wrong) answer_of(&debug.turn, "");
        }
        if (debug.stop.used) row(stamp(debug.stop.at), "POST", PAPER, "...?stop= · is it “หยุด”?"), answer_of(&debug.stop, "");
        if (!ours || (t->state != DONE && t->state != FAILED)) return;
        text(line, sizeof line, "%s%s%s after %.1f s%s%s", t->state == DONE ? "done" : *debug.state ? debug.state : "failed", *debug.letters ? ", letters: " : "", debug.letters, (double)(t->ended - t->began) / 1000,
             *t->tokens ? " · " : "", t->tokens);
        row(stamp(t->ended), "answer", t->state == DONE ? TICK : YELLOW, line);
        static char flat[sizeof t->answer];                    // in one piece: here it only has to be seen that it came
        text(flat, sizeof flat, "%s", t->state == DONE ? t->answer : t->note);
        for (char *c = flat; *c; c++) if (*c == '\n') *c = ' ';
        row("", "", t->state == DONE ? PAPER : YELLOW, flat, MOST);
        if (*voiced.note && !strcmp(voiced.name, t->name)) row("", "voice", *voiced.step ? PAPER : GREY, *voiced.step ? voiced.step : voiced.note);
    }

    static unsigned atoi_(const char *s) { unsigned n = 0; for (; *s >= '0' && *s <= '9'; s++) n = n * 10 + (unsigned)(*s - '0'); return n; }

    void draw_terminal(void)
    {
        sides(TERMINAL);
        const int top = px(74), size = letter_size(20), more = px(36);
        const bool prompt = *typing.text || (!busy() && !lined && saying.state != HEARS);          // ready for the next one, or somebody types it already
        const int foot = px(16) + more * !!*settings.error + (prompt ? 40 : 0), bottom = screen.h - foot;
        // All that is said, the oldest first: the turns, those that wait, and what somebody says just now
        const struct turn *all[TURNS + LINE_UP + ASIDE + 1];
        int n = 0, must = 0, used = 0, behind = 0;             // must: from this one on all of them have to be there
        const unsigned back = orders < TURNS ? orders : (unsigned)TURNS;
        for (unsigned i = orders - back + 1; i <= orders; i++) {
            const struct turn *t = &turn[i % TURNS];
            if (t->state == NO_TURN) continue;
            if (t->state != LEFT) must = n;
            all[n++] = t;
        }
        const int turns = n;
        for (int i = 0; i < lined; i++) {
            if (waits[i].piece) continue;                      // the line of its talk stands for it
            waits[i].said.state = !i && !busy() ? SENDS : WAITS;                       // its turn comes in this moment
            all[n++] = &waits[i].said;
        }
        if (saying.state == HEARS) all[n++] = &saying;
        if (must >= turns) must = 0;
        if (scrolled.back && (scrolled.of != orders + (unsigned)lined || saying.state == HEARS || ago(scrolled.at) > 60000)) scrolled.back = 0;                  // something new: back to it
        if (scrolled.back > n - 1) scrolled.back = n > 1 ? n - 1 : 0;
        const int newer = scrolled.back;
        if (newer) n -= newer, must = n - 1;
        for (int i = must + 1; i < n; i++, let_others()) behind += block(all[i], 0, screen.h * 4, false);
        if (n) used = behind + block(all[must], 0, screen.h * 4, false);
        int first = n ? must : 0;                              // and as many of the older ones as there is room for
        for (; first > 0; first--, let_others()) {
            const int high = block(all[first - 1], 0, screen.h * 4, false);
            if (used + high > bottom - top) break;
            used += high;
        }
        int y = top;
        if (!first && start(0, false) + used <= bottom - top) y = start(y, true);      // nothing is missing above
        for (int i = first; i < n; i++) y = block(all[i], y, i == must ? bottom - behind : bottom, true);
        if (newer) {
            static char line[80];
            text(line, sizeof line, "มีใหม่กว่านี้อีก %d", newer), write(line, letter_size(17), left, screen.h - px(12), wide, 0, 1, YELLOW);
        }
        if (*settings.error) y += more, write(settings.error, size, left, y - px(14), wide, 0, 1, YELLOW);
        if (!prompt) return;
        typed(y);
    }

    void typed(int y)                                          // the line on the keyboard, or its end if it is too long
    {
        static char end[sizeof typing.text];
        const int size = letter_size(28), x = left + px(29), room = wide - px(29) - px(80);
        letters_draw(into->canvas, (size_t)screen.w * 4, screen.w, 0, screen.h, &letters_large, left, y, "❯", TICK, 255);
        int at = x;
        text(end, sizeof end, "%s", typing.text);
        const char *s = end;
        while (*s && (read(s, size, screen.w * 4), length(0, size) > room)) do s++; while ((*s & 0xc0) == 0x80 || (*s == '\xe0' && over_a_letter(s)));
        size_t blanks = 0;
        for (size_t n = strlen(s); n && s[n - 1] == ' '; n--) blanks++;                  // no letter, so nothing would move
        if (*s) put(0, size, x, y + px(24), WHITE), at += length(0, size) + (int)blanks * size / 4;
        box(at + px(4), y, px(12), 28, WHITE);
        if (*typing.text || typing.thai) write(typing.thai ? "ไทย" : "EN", letter_size(17), screen.w - px(56), y + px(22), px(56), 0, 1, LABEL);
    }

    static bool over_a_letter(const char *s) { return s[1] == '\xb8' ? (unsigned char)s[2] == 0xb1 || ((unsigned char)s[2] >= 0xb4 && (unsigned char)s[2] <= 0xba) : s[1] == '\xb9' && (unsigned char)s[2] >= 0x87 && (unsigned char)s[2] <= 0x8e; }

    void typed_below(void)                                     // on a page that has no place for it
    {
        if (!*typing.text) return;
        const int y = screen.h - px(48);
        box(side + 1, y, screen.w - side - 1, px(48), BAR), typed(y + px(10));
    }

    // ---- the page herdr: our agents, on all machines

    void draw_herdr(void)
    {
        sides(HERDR);
        static char line[200], name[80], machine[40], repo[80], since[24];
        at_row = px(66), low = screen.h - px(12);
        if (!herd.there) return row("", "herdr", herd.tried ? YELLOW : GREY, !herd.tried ? "..." : about.there ? "bridge นี้ไม่มี herdr_view.py" : "ยังติดต่อ bridge ไม่ได้");
        const int end = low, half = *herd.last ? at_row + (low - at_row) * 11 / 20 : low, columns = (screen.w - px(16) - left) / mono->w, name_most = columns < 70 ? 14 : 24, wide_name = mono->w * (name_most + 2);
        unsigned all = 0, shown = 0;
        for (const char *c = herd.agents; *c; c++) all += c == herd.agents || c[-1] == '\n';
        text(line, sizeof line, "%s · %u agents", herd.at, all), small(left, at_row, LABEL, line), at_row += row_high() + px(4);
        for (const char *s = herd.agents; *s; ) {
            if (at_row + 2 * row_high() > half && all - shown > 1) { text(line, sizeof line, "... %u", all - shown), small(left, at_row, GREY, line); break; }
            const char sign = *s++;
            s += *s == ' ';
            struct { char *to; size_t size; } const field[] = { { name, sizeof name }, { machine, sizeof machine }, { repo, sizeof repo }, { since, sizeof since } };
            for (const auto &f : field) {
                size_t n = 0;
                while (*s && *s != '\n' && strncmp(s, "\xc2\xa6", 2)) { if (n < f.size - 1) f.to[n++] = *s; s++; }
                f.to[n] = 0;
                if (*s && *s != '\n') s += 2;
            }
            while (*s && *s != '\n') s++;
            s += *s == '\n';
            const uint32_t colour = sign == '!' ? (uint32_t)YELLOW : sign == '*' ? (uint32_t)TEAL : sign == '+' ? (uint32_t)TICK : (uint32_t)LABEL;
            const char mark_of[] = { sign, 0 };
            small(left, at_row, colour, mark_of);
            text(line, sizeof line, "%.*s", whole(name, name_most), name), small(left + 2 * mono->w, at_row, sign == '!' || sign == '*' ? WHITE : GREY, line);
            text(line, sizeof line, "%.10s", machine), small(left + 2 * mono->w + wide_name, at_row, GREY, line);
            text(line, sizeof line, "%.*s", whole(repo, columns - name_most - 26), repo), small(left + 13 * mono->w + wide_name, at_row, LABEL, line);
            text(line, sizeof line, "%.10s", since), small(screen.w - px(16) - (int)strlen(line) * mono->w, at_row, LABEL, line);
            at_row += row_high(), shown++;
        }
        if (!*herd.last) return;
        at_row = half + px(4);
        box(left, at_row, screen.w - px(16) - left, 1, EDGES), at_row += px(10);
        text(line, sizeof line, "%s %s · %s", herd.sign, herd.names, herd.since);
        small(left, at_row, TEAL, line), at_row += row_high() + px(4);
        low = end;
        const char *s = herd.last;                             // the newest stand at the end: as many as there is room for
        int rows = 1;
        for (const char *c = s; *c; c++) rows += *c == '\n';
        for (const int room = (low - at_row) / (row_high() + px(5)); rows > room && strchr(s, '\n'); rows--) s = strchr(s, '\n') + 1;
        while (*s) {
            const char *stop = strchr(s, '\n');
            const int n = stop ? (int)(stop - s) : (int)strlen(s);
            text(line, sizeof line, "%.*s", n, s), s += n + (stop != NULL);
            int x = left;
            const char *from = line;                           // the font with Thai in it has no "●"
            if (!strncmp(line, "\xe2\x97\x8f ", 4)) small(x, at_row, PAPER, "●"), x += 2 * mono->w, from += 4;
            if (strstr(line, "\xe0\xb8") || strstr(line, "\xe0\xb9")) write(from, mono->h * 19 / 20, x, at_row + mono->h * 3 / 4, screen.w - px(16) - x, 0, 1, PAPER), at_row += row_high() + px(5);
            else small(x, at_row, PAPER, from), at_row += row_high();
            if (at_row + mono->h > low) return;
        }
    }

    static int whole(const char *what, int most)               // so many bytes of it at most, and no letter cut in half
    {
        int n = 0;
        while (n < most && what[n]) n++;
        while (n > 0 && ((unsigned char)what[n] & 0xc0) == 0x80) n--;
        return n;
    }

    // ---- the page Flow

    int lines_of(const char *what, int size, int tone, int most)
    {
        const int n = read(what, size, into->words.w);
        for (int i = 0; i < letters; i++) letter[i].tone = (uint8_t)tone;
        return n < most ? n : most;
    }

    void centred(int n, int size, int base, int pitch)         // the last of so many lines stands at "base"
    {
        for (int i = 0; i < n; i++, let_others())
            thai_ink(&into->words, work, size, (into->words.w - length(i, size)) * 128, (base - (n - 1 - i) * pitch) * 256, letter, begin[i], begin[i + 1]);
    }

    void line(int x, int y, uint32_t colour, const char *what)
    {
        if (into->lines == (int)(sizeof into->line / sizeof *into->line)) return;
        auto &l = into->line[into->lines++];
        l.x = x, l.y = y, l.colour = colour;
        text(l.what, sizeof l.what, "%s", what);
    }

    void draw_flow(void)
    {
        struct plate *p = &into->words;
        p->colour[0] = SKY, p->colour[1] = CREAM, p->colour[2] = 0xe0e0e0, p->colour[3] = YELLOW;
        for (int y = 0; y < p->h; y += ROWS, let_others()) memset(p->px + y * p->w, 0, (size_t)least(ROWS, p->h - y) * (size_t)p->w * sizeof *p->px);
        const struct turn *t = &turn[orders % TURNS];
        for (unsigned i = orders; i && t->state == LEFT && (t->old || busy()); ) t = &turn[--i % TURNS];                // that one was no order: soon the answer before it stands there again
        const bool talks = saying.state == HEARS && !busy();
        // Muted: it says so, unless an order still runs or has ended since. Then its answer is what counts, and a line above says that it is muted
        const bool shows = t->state != NO_TURN && (!muted || busy() || (int32_t)(t->ended - muted_at) > 0);
        static char large[sizeof t->answer], above[sizeof t->question];
        int tone = 1, tone_above = 0;
        if (*typing.text) {
            text(above, sizeof above, "พิมพ์อยู่ · %s", typing.thai ? "ไทย" : "EN");
            text(large, sizeof large, "%s_", typing.text), tone = 2;
        } else if (talks) {
            text(above, sizeof above, "กำลังฟัง");
            text(large, sizeof large, "%s", *saying.question ? saying.question : "..."), tone = 2;
        } else if (shows) {
            tone_above = t->pale ? 2 : 0;
            text(above, sizeof above, "%s", t->question);
            text(large, sizeof large, "%s", t->state == DONE || (t->state == ASKS && (t->writes || t->asks)) ? t->answer : *t->note ? t->note : "กำลังคิด");
            if (t->state == ASKS && t->writes) tone = 2;
            if (t->state == ASKS && t->asks) tone = 3;
            char *to = large;                                  // a list becomes one text: no line breaks, and no dashes at the beginnings
            for (const char *s = large; *s; ) {
                const bool item = !strncmp(s, "\n- ", 3);
                if (*s != '\n') { *to++ = *s++; continue; }
                s += item ? 3 : 1, *to++ = ' ';
            }
            *to = 0;
            if (t->state == FAILED || t->state == LEFT) tone = 3;
        } else if (muted) text(large, sizeof large, "ปิดเสียงอยู่"), text(above, sizeof above, "กดปุ่มเพื่อฟังต่อ"), tone_above = tone = 2;
        else if (!mic().there) text(large, sizeof large, "ไมค์ยังไม่พร้อม"), *above = 0;
        else text(large, sizeof large, "ฟังอยู่"), text(above, sizeof above, "พูดได้เลย");
        const char *note = busy() && saying.state == HEARS && *saying.question ? saying.question : NULL;                // one more line, above both
        const bool about_voice = *voiced.note && !strcmp(voiced.name, t->name);        // what becomes of its voice
        if (!note && speaks && about_voice) note = voiced.note;
        if (!note && waiting()) text(status, sizeof status, "รออยู่อีก %u คำสั่ง", waiting()), note = status;
        if (!note && muted && shows) note = "ปิดเสียงอยู่ กดปุ่มเพื่อฟังต่อ";
        if (!note && shows && about_voice) note = voiced.note;

        static const int sizes[] = { 50, 42, 35, 28 };         // up to three lines, longer ones smaller. The smallest may have six
        int base = screen.h * 90 / 100 - p->y, size = 0, n = 0;
        for (const int s : sizes) if (n = lines_of(large, size = letter_size(s), tone, 6), n <= 3) break;
        centred(n, size, base, size * 145 / 100);
        base -= (n - 1) * (size * 145 / 100) + size * 14 / 10;
        size = letter_size(30);
        if (*above && (n = lines_of(above, size, tone_above, 2))) centred(n, size, base, size * 145 / 100), base -= n * (size * 145 / 100);
        size = letter_size(20);
        if (note && lines_of(note, size, 2, 1)) centred(1, size, base, 0);
        for (int at = 0; at < p->h; at += ROWS, let_others()) thai_halo(p, work, px(14), 160, at, (int)least((unsigned)(at + ROWS), (unsigned)p->h));

        into->lines = 0;
        if (live_watched()) line(screen.w - px(46) - 6 * mono->w, px(36), RED, "● LIVE");
        if (talks || !shows || !*t->tools) return;
        int y = px(36), rows = 1;
        const int x = px(46);
        line(x, y, 0x2fc4c4, "thClaws"), line(x + 8 * mono->w, y, GREY, t->model);
        const char *s = t->tools, *sign;
        for (const char *c = s; *c; c++) rows += *c == '\n';
        for (; rows > 4; rows--) s = strchr(s, '\n') + 1;      // the last four
        while (*s) {
            uint32_t colour;
            s = tool(s, status, sizeof status, &sign, &colour), y += mono->h + px(14);
            if (char *file = strstr(status, " (")) strcpy(file, "] ");                 // only its name here, as in the drawing
            line(x, y, GREY, status), line(x + signs(status) * mono->w, y, colour, sign);
        }
    }

    void draw(struct view *v)
    {
        static unsigned number;
        into = v, v->page = on_top, v->number = ++number;
        v->page == TERMINAL ? draw_terminal() : v->page == DEBUG ? draw_debug() : v->page == HERDR ? draw_herdr() : draw_flow();
        if (v->page == DEBUG || v->page == HERDR) typed_below();
    }

    int side = 0, left = 0, wide = 0, letters = 0, begin[MOST + 1];
    struct thai letter[LETTERS + 1];
    char status[300];
    struct view *into = NULL;
    struct plate strip = { };
    uint8_t *work = NULL;
};

}

#include "voice.cpp"

// ---- for the others

void claw_start(void)
{
    for (const struct recipient &r : settings.send_to)
        if (!strcmp(r.name, "claw")) bridge = r;
    if (!*bridge.name) return;
    order = (int16_t *)memory(LONGEST * sizeof *order), along.sound = (int16_t *)memory(LONGEST * sizeof *order);
    bool all = order && along.sound;
    for (auto &w : waits) all = (w.sound = (int16_t *)memory(LONGEST * sizeof *order)) && all;
    if (!all) return say("claw: there is not enough memory");
    CBcmRandomNumberGenerator hardware;
    text(mark, sizeof mark, "%08x%08x", (unsigned)hardware.GetNumber(), (unsigned)hardware.GetNumber());
    say("claw: orders go to %s:%d, all that is said. The button of the HAT mutes", bridge.host, bridge.port);
    on_top = (enum which)settings.page;                        // "page" in flow.txt
    voice = settings.says, spoke = now() - AFTER;
    if (voice != VOICE_OFF) say("claw: voice %s", voices[voice]);
    new Orders, new Monitor, new Voice, new Keys;
    claw = true;
}

bool claw_hears(void) { return !claw || !(muted || speaks || ago(spoke) < (pauses ? PAUSE : voice == VOICE_HOME ? AFTER : ECHO) || speaker_near()); }

// While it answers with its own voice, from the words of the order to the end of the last sentence: be quiet, and nothing else. Short: mute, when it comes up again. Held for a second: the next page, at once. That changes nothing about muting
static const char *const page_names[PAGES] = { "terminal", "flow", "debug", "herdr" };       // in the order of "which"

static void turn_to(int page)
{
    on_top = (enum which)page, fresh = true;
    say("claw: page %s", page_names[page]);
}

void claw_page_command(Shell *s, char **words)                 // for whoever is not beside the button
{
    if (!claw) return s->print("only with a line for claw in flow.txt\n");
    int page = 0;
    if (!*words[1]) return s->print("%s\n", page_names[on_top]);
    while (page < PAGES && strcmp(words[1], page_names[page])) page++;
    if (page == PAGES) return s->print("page terminal, page flow, page debug or page herdr\n");
    turn_to(page);
}

// ---- a keyboard: a line is an order like a sentence, also while it is muted

static struct { char key[8]; } hit[64];
static unsigned hit_in, hit_out;

void claw_key(const char *s)
{
    const unsigned n = hit_in;
    if (n - __atomic_load_n(&hit_out, __ATOMIC_ACQUIRE) == 64) return;
    text(hit[n % 64].key, sizeof hit->key, "%s", s);
    __atomic_store_n(&hit_in, n + 1, __ATOMIC_RELEASE);
}

// The right button of a mouse: quiet if there is something to be quiet about, else the microphones on or off
static void turn_ears(void)
{
    if (!muted && (claw_quiet() || just_quiet())) return;
    muted = !muted, muted_at = now(), fresh = true;
    say("claw: %s", muted ? "muted" : "listening");
}

void Keys::Run(void)
{
    // Kedmanee, from "!" to "~": as in ../../small-linux/claw-linux/src/term.c
    static const char *const kedmanee[] = { "+", ".", "๒", "๓", "๔", "฿", "ง", "๖", "๗", "๕", "๙", "ม", "ข", "ใ", "ฝ", "จ", "ๅ", "/", "-", "ภ", "ถ", "ุ", "ึ", "ค", "ต", "ซ", "ว", "ฒ", "ช", "ฬ", "ฦ", "๑",
        "ฤ", "ฺ", "ฉ", "ฏ", "ฎ", "โ", "ฌ", "็", "ณ", "๋", "ษ", "ศ", "?", "์", "ฯ", "ญ", "๐", "ฑ", "ฆ", "ธ", "๊", "ฮ", "\"", ")", "ํ", "(", "บ", "ฃ", "ล", "ู", "๘", "_",
        "ฟ", "ิ", "แ", "ก", "ำ", "ด", "เ", "้", "ร", "่", "า", "ส", "ท", "ื", "น", "ย", "ๆ", "พ", "ห", "ะ", "ี", "อ", "ไ", "ป", "ั", "ผ", "ฐ", "ฅ", ",", "%" };
    static_assert(sizeof kedmanee / sizeof *kedmanee == '~' - '!' + 1, "a key for each sign");
    for (;; let_others(10))
        for (; hit_out != __atomic_load_n(&hit_in, __ATOMIC_ACQUIRE); fresh = true) {
            char key[sizeof hit->key];
            memcpy(key, hit[hit_out % 64].key, sizeof key);
            __atomic_store_n(&hit_out, hit_out + 1, __ATOMIC_RELEASE);
            size_t n = strlen(typing.text);
            const unsigned char c = (unsigned char)*key;
            if (c == 0x0f) typing.thai = !typing.thai;
            else if (c == '\t') turn_to((on_top + 1) % PAGES);
            else if (!strncmp(key, "\x1b[[", 3) && key[3] >= 'A' && key[3] < 'A' + PAGES) turn_to(key[3] - 'A');       // F1 to F4
            else if (!strcmp(key, "\x1b<l")) claw_button(true), claw_button(false);          // on what stands there about the button
            else if (!strcmp(key, "\x1b<r")) turn_ears();
            else if (!strncmp(key, "\x1b<w", 3)) {
                scrolled.back += key[3] == '+' ? 1 : scrolled.back ? -1 : 0;
                scrolled.of = orders + (unsigned)lined, scrolled.at = now();
            }
            else if (c == 27 && !key[1]) { if (!claw_quiet()) *typing.text = 0; }
            else if (c == 0x7f) {
                while (n && (typing.text[--n] & 0xc0) == 0x80) { }
                typing.text[n] = 0;
            } else if (c == '\n') enter();
            else if (c >= ' ' && c < 127 && !key[1]) {
                const char *sign = typing.thai && c > ' ' ? kedmanee[c - '!'] : key;
                if (n + strlen(sign) < sizeof typing.text) text(typing.text + n, sizeof typing.text - n, "%s", sign);
            }
        }
}

void Keys::enter(void)
{
    char *from = typing.text, *end = from + strlen(from);
    while (end > from && end[-1] == ' ') *--end = 0;
    while (*from == ' ') from++;
    if (!*from) return (void)(*typing.text = 0);
    static struct turn said;
    memset(&said, 0, sizeof said);
    said.began = now(), text(said.question, sizeof said.question, "%s", from);
    if (waiting() == LINE_UP || lined == LINE_UP + ASIDE) return leave(&said, "รออยู่ 3 คำสั่งแล้ว กด Enter อีกครั้งเมื่อว่าง");       // and the line stays where it is
    auto &w = waits[lined];
    text(said.note, sizeof said.note, "รออยู่");
    w.said = said, w.loud = { }, w.samples = 0, w.aside = w.known = false, w.tries = 0, w.since = now();
    *w.after = 0, w.piece = w.pieces = 0, w.before = 0;
    w.heard = w.WRITTEN, w.id = 0, w.ms = 0, w.typed = true, w.close = -1, text(w.own, sizeof w.own, "%s", from);
    lined++;
    memset(typing.text, 0, sizeof typing.text);
}

static volatile bool pressed;                                  // the button, just now

void claw_button(bool down)
{
    pressed = down;
    static bool was, held, late;
    static uint32_t since;
    if (down && !was) {
        since = now();
        late = !muted && just_quiet();                         // meant for what has just ended: that is no wish to mute
        held = sounds() && claw_quiet();                       // at once. If nothing is heard yet, it may also become a long one
    }
    if (down && !held && ago(since) >= 1000) {
        held = true;
        turn_to((on_top + 1) % PAGES);
    }
    const struct turn *t = newest();
    // Only if it has stood there long enough to be seen, and still does: else somebody wants to mute
    if (!down && was && !held && t->state == ASKS && t->asks && since - t->asks_since < 1u << 31 && since - t->asks_since > 500 && ago(t->asks_heard) < 2500) send_it = true;
    else if (!down && was && !held && !late && (muted || !claw_quiet())) {
        muted = !muted, muted_at = now(), fresh = true;
        say("claw: %s", muted ? "muted" : "listening");
    }
    was = down;
}

// Somebody is speaking, and this is there so far. Comes every few ms
// Without the noise of the room (quiet.h), if "quiet" says so when the sentence begins. It goes along with it, a piece at a time
static struct { struct quiet q; bool on, begun; uint64_t first; uint32_t us; int16_t sound[LONGEST]; } calmed;

static const int16_t *calm(const struct phrase *p, const int16_t *sound, bool ends, int *n)
{
    if (!calmed.begun || calmed.first != p->first) quiet_begin(&calmed.q), calmed.begun = true, calmed.first = p->first, calmed.on = settings.less_noise, calmed.us = 0;
    *n = p->samples;
    if (!calmed.on) return sound;
    const uint64_t since = clock_us();
    quiet_go_on(&calmed.q, sound, p->samples, calmed.sound, ends);
    calmed.us += (uint32_t)(clock_us() - since);
    if (ends) calmed.begun = false;
    else *n = calmed.q.ready < p->samples ? calmed.q.ready : p->samples;
    return calmed.sound;
}

static bool too_long(int samples)
{
    if (long_talk.seconds + (float)samples / PHRASE_RATE <= MOST_SECONDS) return false;
    say("claw: longer than %d s, not sent", MOST_SECONDS);
    return true;
}

void claw_grows(const struct phrase *p, const int16_t *sound)
{
    if (!muted && p->silent < 100) voice_at = now();
    const bool goes_on = rest && p->first == rest;
    if (muted || (goes_on && long_talk.lost)) return;
    if (saying.state != HEARS || saying_first != p->first) {
        memset(&saying, 0, sizeof saying);
        saying.state = HEARS, saying.pale = true, saying.began = now() - (uint32_t)(p->samples / (PHRASE_RATE / 1000)), saying_first = p->first, fresh = true;
        if (goes_on) saying.began = long_talk.said.began, text(saying.question, sizeof saying.question, "%s", long_talk.words);
        along.times = along.slowest = along.back = 0;
    }
    if (goes_on && too_long(p->samples)) {                     // at once, and not when this piece ends
        static struct turn said;
        said = saying, saying.state = NO_TURN, long_talk.lost = true;
        return leave(&said, "ยาวเกิน 3 นาที ไม่ได้ส่ง");
    }
    int n;
    const int16_t *clean = calm(p, sound, false, &n);
    if (along.full || n < PHRASE_RATE * 7 / 10 || ago(along.at) < AGAIN || (int32_t)(now() - along.not_before) < 0) return;
    if (along.first == p->first && along.samples == n) return;                         // a pause: nothing new
    memcpy(along.sound, clean, (size_t)n * sizeof *clean);
    along.samples = n, along.first = p->first, along.at = now(), along.full = true;
}

// How loud a sentence is as the microphones heard it, before the noise is turned down: so a faint voice can be told from none
static struct levels how_loud(const int16_t *sound, int samples)
{
    enum { PIECE = PHRASE_RATE / 10 };                         // the room: the quietest 0.4 s of it
    double all = 0, top = 0, room = 1, last[4] = { }, sum = 0;
    for (int i = 0, n = 0; i < samples; i++) {
        const double s = sound[i] / 32768.;
        all += s * s, sum += s * s, top = s * s > top ? s * s : top;
        if (i % PIECE != PIECE - 1) continue;
        last[n++ % 4] = sum / PIECE, sum = 0;
        const double now = (last[0] + last[1] + last[2] + last[3]) / 4;
        if (n >= 4 && now < room) room = now;
    }
    const auto db = [](double power) { return (float)(10 * log10(power + 1e-10)); };
    return { db(all / (samples + 1)), db(top), db(room) };
}

void claw_take(const struct phrase *p, const int16_t *sound)
{
    const int samples = p->samples;
    static struct turn said;
    if (saying.state == HEARS && saying_first == p->first) said = saying;
    else memset(&said, 0, sizeof said), said.began = now() - (uint32_t)(samples / (PHRASE_RATE / 1000)), said.pale = true;
    saying.state = NO_TURN, fresh = true;
    if (along.times) say("claw: the words so far: %u times, the slowest after %u ms, %u times one went away again", along.times, along.slowest, along.back);
    const bool goes_on = rest && p->first == rest;
    rest = p->more ? p->first + (uint64_t)samples : 0;
    if (goes_on && long_talk.lost) return (void)(long_talk.cut = now());                         // its line is there already
    if (!goes_on) long_talk.lost = false, long_talk.pieces = 0, long_talk.seconds = 0, *long_talk.words = 0, text(long_talk.name, sizeof long_talk.name, "%s-L%u", mark, ++talks), long_talk.said = said;
    long_talk.cut = now();
    const auto leave = [](const struct turn *t, const char *why) { long_talk.lost = true, ::leave(t, why); };        // and what follows it is lost, too
    if (!muted && !claw_hears()) {
        say("claw: an answer is heard now, so %.1f s of what somebody says is no order", (double)samples / PHRASE_RATE);
        return leave(&said, "เริ่มพูดคำตอบแล้ว ไม่ได้ฟังประโยคนี้");
    }
    if (muted) return leave(&said, "ปิดเสียงกลางประโยค ไม่ได้ส่ง");                        // nothing of it goes out
    // Did it begin to listen because an answer was over? The time when it did is that of the first sample
    const uint32_t since = now() - (uint32_t)((p->first + (uint64_t)p->steps * PHRASE_STEP) / (PHRASE_RATE / 1000));
    const bool answered = *voiced.name && since - spoke < PAUSE + 700 && (int32_t)(muted_at - spoke) < 0;
    if (answered ? half_after(p) : half(p)) {
        say("claw: it began in the middle of a sentence, not sent");
        return leave(&said, "ไม่ได้ยินช่วงต้น พูดใหม่อีกครั้งได้ไหม");
    }
    if (too_long(samples)) return leave(&said, "ยาวเกิน 3 นาที ไม่ได้ส่ง");
    const bool aside = waiting() == LINE_UP;
    if (aside) say("claw: three wait already, not sent");
    text(said.note, sizeof said.note, "%s", aside ? "รออยู่ 3 คำสั่งแล้ว ไม่ได้รับคำสั่งนี้" : "รออยู่");
    if (lined == LINE_UP + ASIDE || (aside && (p->more || goes_on))) return leave(&said, said.note);          // half a sentence is no order: all of it or nothing
    auto &w = waits[lined];                                    // the task "orders" takes it from there
    int n;
    memcpy(w.sound, calm(p, sound, true, &n), (size_t)samples * sizeof *sound);
    if (calmed.on) say("claw: the noise of the room turned down, in %u ms for %.1f s", calmed.us / 1000, (double)samples / PHRASE_RATE);
    said.looks = along.times, said.slowest = along.slowest, said.back = along.back;
    along.times = 0;
    w.heard = w.NOT_YET, w.id = 0, w.ms = 0, *w.own = 0, w.typed = false;
    const int listens = (int)(since - spoke);                  // so many ms after its voice; and p->first is counted from there
    w.close = answered && voice != VOICE_HOME ? (listens > 0 ? listens : 0) + (int)(p->first / (PHRASE_RATE / 1000)) : -1;
    w.said = said, w.loud = how_loud(sound, samples), w.samples = samples, w.aside = aside, w.known = p->more || goes_on, w.tries = 0, w.since = now();       // known: so long a talk is no "หยุด"
    text(w.after, sizeof w.after, "%s", p->more || goes_on ? long_talk.name : ""), w.pieces = goes_on && !p->more ? long_talk.pieces : 0, w.before = goes_on ? long_talk.seconds : 0;
    w.piece = p->more ? ++long_talk.pieces : 0, lined++;
    if (p->more) long_talk.seconds += (float)samples / PHRASE_RATE, text(long_talk.words, sizeof long_talk.words, "%s", said.question);         // until the bridge has better ones
}

bool claw_speaks(void) { return voice_at && ago(voice_at) < 120; }

float claw_smaller(void) { return 0.2f * flames; }

float claw_works(float dt)
{
    return flames = fire_moves(&burning, busy() || waiting(), dt);        // until nothing waits for an answer any more
}

const struct recipient *claw_bridge(void) { return claw && *bridge.host ? &bridge : NULL; }

const uint32_t *claw_canvas(unsigned *number, int *x, int *y, int *w, int *h)
{
    const int n = __atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE);
    if (n < 0 || views[n].page == FLOW) return NULL;
    *number = views[n].number, *x = orb.x, *y = orb.y, *w = orb.w, *h = orb.h;
    return views[n].canvas;
}

// The pointer of a mouse: its tip is where it points. On the pages with a still picture nobody draws the place again on which it stood, so that comes back from the canvas
enum { ARROW_W = 13, ARROW_H = 20 };
static struct { int x, y; bool there; } arrow[8];              // in each page of the screen

static int arrow_scale(void) { return (int)screen.h >= 1000 ? 2 : 1; }

// For core 1, before each picture: does every other one do? What it says is told by the monitor's task, as core 1 has no time for that
static struct idle resting;
static volatile bool rests;

bool claw_rests(float dt)
{
    static unsigned keys;
    const unsigned hits = hit_in;
    bool happens = claw_speaks() || busy() || waiting() || speaks || live_speaks() || pressed || hits != keys;
    keys = hits;
    for (const auto &a : arrow) happens = happens || a.there;  // it is there while the mouse moves, and 3 s longer
    return rests = rest_now(&resting, dt, happens, temperature());
}

void claw_tell_rest(void)                                    // each change once
{
    static bool told;
    const bool now_ = rests;
    if (now_ == told) return;
    told = now_;
    if (now_) say("claw: 30 pictures a second, %s, %d degrees", resting.hot ? "it is too hot" : "nothing has happened for a minute", temperature());
    else say("claw: 60 pictures a second again, %d degrees", temperature());
}

void claw_arrow(uint32_t *rows, size_t pitch, int width, int y0, int y1, int x, int y)
{
    static const char *const looks[ARROW_H] = {
        "#", "##", "#.#", "#..#", "#...#", "#....#", "#.....#", "#......#", "#.......#", "#........#", "#.........#", "#......#####", "#...#..#",
        "#..##..#", "#.# #..#", "##  #..#", "#    #..#", "     #..#", "      ##", "" };
    const int big = arrow_scale();
    for (int dy = 0; dy < ARROW_H * big; dy++) {
        if (y + dy < y0 || y + dy >= y1) continue;
        uint32_t *row = (uint32_t *)((char *)rows + (size_t)(y + dy - y0) * pitch);
        const char *look = looks[dy / big];
        for (int dx = 0; look[dx / big] && x + dx < width; dx++) if (look[dx / big] != ' ') row[x + dx] = look[dx / big] == '#' ? 0x101010 : 0xffffff;
    }
}

void claw_points(int shown)                                    // for core 1: this page is ready, the pointer on top of it
{
    const int n = __atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE);
    if (n < 0 || views[n].page == FLOW) return;                // there it is drawn with the rest
    arrow[shown].there = pointer_seen && ago(pointer_seen) < 3000;
    if (!arrow[shown].there) return;
    arrow[shown].x = pointer.x, arrow[shown].y = pointer.y;
    claw_arrow(screen_page(shown), screen.pitch, screen.w, 0, screen.h, arrow[shown].x, arrow[shown].y);
}

void claw_pointed(int down, int steps)                         // in an interrupt: these buttons have just gone down; the wheel. All of it goes the way of the keys
{
    int scale = least((int)screen.w * 1000 / 1280, (int)screen.h * 1000 / 720);         // as in Monitor
    if (scale < 640) scale = 640;
    const auto px = [scale](int length) { return (length * scale + 500) / 1000; };
    if (down & 4) claw_key("\x1b<r");
    for (; steps > 0; steps--) claw_key("\x1b<w+");
    for (; steps < 0; steps++) claw_key("\x1b<w-");
    if (!(down & 1)) return;
    if (on_top == FLOW) return claw_key("\x1b[[A");              // the large orb has no menu: back to the first page
    if (pointer.y <= px(50))
        for (int i = 0; i < PAGES; i++) {
            const char f[] = { '\x1b', '[', '[', (char)('A' + i), 0 };                    // as F1 to F4
            if (pointer.x >= px(tabs[i].x) && pointer.x < px(tabs[i].x + tabs[i].w)) claw_key(f);
        }
    if (hat().there && pointer.y >= screen.h - px(48) && pointer.x < (px(248) & ~7)) claw_key("\x1b<l");
}

struct flow *claw_orb(struct flow *large, int shown, uint32_t **to)
{
    static unsigned has[8];                                    // which terminal stands in each page of the screen. 0: none
    if (shown < 0) {                                           // somebody else has drawn in them
        memset(has, 0, sizeof has), memset(arrow, 0, sizeof arrow);
        return large;
    }
    const int n = __atomic_load_n(&on_screen, __ATOMIC_ACQUIRE);
    if (n < 0) return large;
    __atomic_store_n(&seen_by_1, n, __ATOMIC_RELEASE);
    const struct view *v = &views[n];
    if (v->page == FLOW) {
        has[shown] = 0, arrow[shown].there = false;
        return large;
    }
    if (has[shown] != v->number)
        for (int y = 0; y < screen.h; y++) memcpy((char *)*to + (size_t)y * screen.pitch, v->canvas + y * screen.w, (size_t)screen.w * 4);
    else if (arrow[shown].there)
        for (int y = arrow[shown].y; (unsigned)y < least(screen.h, (unsigned)(arrow[shown].y + ARROW_H * arrow_scale())); y++)
            memcpy((uint32_t *)((char *)*to + (size_t)y * screen.pitch) + arrow[shown].x, v->canvas + y * screen.w + arrow[shown].x, (size_t)least(ARROW_W * arrow_scale(), (int)screen.w - arrow[shown].x) * 4);
    arrow[shown].there = false;
    has[shown] = v->number;
    *to = (uint32_t *)((char *)*to + (size_t)orb.y * screen.pitch) + orb.x;
    return orb.flow;
}

bool claw_muted(void) { return muted; }

unsigned claw_words_number(void)
{
    const int n = __atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE);
    return n < 0 ? 0 : views[n].number;
}

void claw_draw(uint32_t *rows, size_t pitch, int width, int y0, int y1)
{
    if (muted) Monitor::grey(rows, pitch, width, y1 - y0);
    claw_words(rows, pitch, width, y0, y1);
}

void claw_words(uint32_t *rows, size_t pitch, int width, int y0, int y1)
{
    const int n = __atomic_load_n(&seen_by_1, __ATOMIC_ACQUIRE), from = screen.h * 55 / 100;
    for (int y = y0 > from ? y0 : from; y < y1; y++)           // darker towards the bottom, for the words
        letters_shade((uint32_t *)((char *)rows + (size_t)(y - y0) * pitch), pitch, width, y, y + 1, 0, y, width, 1, 256 - (y - from) * 190 / (screen.h - from));
    if (n < 0) return;
    const struct view *v = &views[n];
    thai_draw(&v->words, rows, pitch, width, y0, y1, 256);
    for (int i = 0; i < v->lines; i++) letters_draw(rows, pitch, width, y0, y1, mono, v->line[i].x, v->line[i].y, v->line[i].what, v->line[i].colour, 255);
}
