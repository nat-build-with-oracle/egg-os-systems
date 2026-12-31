// Speech to text. What the microphone hears gets cut into phrases, and each phrase goes to whoever can write it down: to the model on the
// card (ears.bin, with words.bin), for which core 3 works and the others as far as they have time, and to the computers that flow.txt
// names. What they make of it stands under each other on the screen, and in the shell. It is nowhere else: not in the log, not on the web
// page, not on the card.
#include "pi.h"
#include "../core/ears.h"
#include "../core/ears-tidy.h"
#include "../core/phrase.h"
#include "../core/speech.h"
#include <circle/memory.h>
#include <circle/net/dnsclient.h>
#include <circle/net/error.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <fatfs/ff.h>
#include <string.h>

enum { LONGEST = PHRASE_STEPS * PHRASE_STEP, KEPT = 8 };
enum { PATIENCE = 30000, STAYS = 20000, FADES = 400 };         // ms: for a computer that does not answer; and how long a text can be read

static char *memory(size_t n)                                  // at a multiple of 64, and for good. NULL: there is not enough
{
    if (CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW) < n + (32 << 20)) return NULL;
    char *m = new char[n + 64];
    return m ? m + (64 - (uintptr_t)m % 64) : NULL;
}

// ---- the phrases, and who writes them down

struct job { int16_t *sound; int samples; unsigned number; uint32_t ended; };          // number 0: there is none

// Each has room for two phrases: the one that it is busy with, and the next. If that one still waits when another comes, the newer one
// takes its place: nobody wants to read what was said a minute ago
static struct writer { char name[16]; struct job now, next; unsigned written, failed, lost; int ms; } writer[SAID_ROWS];
static int writers;
static volatile bool on;

static struct spoken kept[KEPT];
static unsigned phrases;                                       // so many since the start. This is also the number of the newest
static uint32_t seen;                                          // see struct speech
static volatile bool changed;                                  // the page on the screen does not show the newest state

struct speech speech(void)
{
    struct speech s = { };
    s.on = on, s.phrases = phrases, s.seen = seen, s.writers = writers;
    for (int i = 0; i < writers; i++) {
        text(s.by[i].name, sizeof s.by[i].name, "%s", writer[i].name);
        s.by[i].written = writer[i].written, s.by[i].failed = writer[i].failed, s.by[i].lost = writer[i].lost, s.by[i].ms = writer[i].ms;
        s.by[i].busy = writer[i].now.number || writer[i].next.number;
    }
    return s;
}

const struct spoken *speech_spoken(unsigned number)
{
    const struct spoken *k = &kept[number % KEPT];
    return number && k->number == number ? k : NULL;
}

static struct writer *new_writer(const char *name)
{
    struct writer *w = &writer[writers];
    char *room = memory(2 * LONGEST * sizeof(int16_t));
    if (!room) return NULL;
    text(w->name, sizeof w->name, "%s", name);
    w->now.sound = (int16_t *)room, w->next.sound = w->now.sound + LONGEST;
    writers++;
    return w;
}

static void tell(struct writer *w, unsigned number, enum said_state state, int part, const char *what)
{
    struct spoken *k = &kept[number % KEPT];
    if (k->number != number) return;                           // that was too long ago
    struct writing *to = &k->by[w - writer];
    __atomic_store_n(&to->part, part, __ATOMIC_RELAXED);       // the bar moves without a new page
    if (to->state == state && !strcmp(to->text, what)) return;
    to->state = state;
    text(to->text, sizeof to->text, "%s", what);
    changed = true;
}

// ---- the Pi begins in the pause already

// A phrase is over after 600 ms of silence, but after 300 it very probably is (phrase.h). If the Pi has nothing else to do it begins then,
// with a copy: the guess. It stands in "now" of its writer, without a number, so nobody hears of it. If the phrase ends with the same
// samples it gets its number, and else, when somebody goes on speaking, it was in vain. The computers in the network get no guesses
static struct ears *ears;
static struct writer *pi;                                      // the one with the model on the card, or NULL
static volatile bool idle;                                     // it waits for work
static volatile bool guess;                                    // it has a guess, and nobody knows yet if it is right
static uint64_t guess_first;                                   // where its sound begins
static uint32_t upto;                                          // when the microphone's sound was recorded that was heard last. It may have stopped since

static bool guess_fits(const struct phrase *p) { return guess && p->samples == pi->now.samples && p->first == guess_first; }

static void guess_wrong(void)
{
    if (!guess) return;
    guess = false;
    if (idle) return;                                          // it has not even begun
    ears_stop(ears);
    times_guess(false);
}

static void guess_look(const struct phrase *p, const int16_t *sound)       // whenever the phrase has grown
{
    if (!guess_fits(p)) guess_wrong();
    if (guess || !idle || p->silent < PHRASE_AFTER || pi->now.number || pi->next.number) return;
    memcpy(pi->now.sound, sound, (size_t)p->samples * sizeof *sound);
    pi->now.samples = p->samples, pi->now.ended = upto - (uint32_t)p->silent, guess_first = p->first;
    guess = true;
}

static void hand_out(const struct phrase *p, const int16_t *sound, uint32_t ended)     // ended: when the last word was over
{
    const bool right = guess_fits(p);
    if (right) ended = pi->now.ended;                          // the same last word, and surely before the writing began
    struct spoken *k = &kept[++phrases % KEPT];
    memset(k, 0, sizeof *k);
    k->number = phrases, k->ended = ended, k->seconds = (float)p->samples / PHRASE_RATE;
    if (!right) guess_wrong();
    for (struct writer *w = writer; w < writer + writers; w++) {
        struct job *j = right && w == pi ? &w->now : &w->next;
        if (j->number) w->lost++, tell(w, j->number, SAID_FAILED, 0, "(no time for this one)");
        if (j == &w->next) memcpy(j->sound, sound, (size_t)p->samples * sizeof *sound);
        j->samples = p->samples, j->ended = ended, j->number = phrases;
        k->by[w - writer].part = -1;
    }
    if (right) guess = false, times_guess(true);
    changed = true;
}

static void begin(struct writer *w)                            // waits for the next phrase
{
    w->now.number = 0;
    while (!w->next.number) let_others(20);
    struct job j = w->now;
    w->now = w->next, w->next = j;
    w->next.number = 0;
}

static void end(struct writer *w, const char *what, const char *trouble)
{
    w->ms = (int)ago(w->now.ended);
    if (trouble) w->failed++;
    else w->written++;
    struct spoken *k = &kept[w->now.number % KEPT];
    if (k->number == w->now.number) k->by[w - writer].ms = w->ms;
    tell(w, w->now.number, trouble ? SAID_FAILED : SAID_DONE, 0, trouble ? trouble : what);
}

// ---- the model on the card

static bool thinks;

bool speech_thinks(void) { return __atomic_load_n(&thinks, __ATOMIC_ACQUIRE); }
bool speech_piece(void)
{
    const uint64_t start = clock_us();
    const int kind = ears_kind(ears);
    pmu_from();
    if (!ears_help(ears)) return false;
    pmu_to(PMU_HEAR + kind);
    times_hear((uint32_t)(clock_us() - start));
    return true;
}

static void of_no_use(const char *name, const char *why) { say("speech: %s on the card is of no use: %s", name, why); }

static const char *load(const char *name, size_t *size)        // NULL: there is none, or the log says why not
{
    *size = card_file(name);
    if (!*size) return NULL;
    char *file = memory(*size + 65536);
    if (file && card_load(name, file, *size)) return file;
    of_no_use(name, file ? "the card does not give all of it" : "there is not enough memory for it");
    return NULL;
}

static void load_ears(void)
{
    size_t size;
    const char *file = load("ears.bin", &size);
    if (!file) return;
    size_t room = ears_size(file, size, LONGEST);
    char *place = room ? memory(room) : NULL;
    ears = place ? ears_start(place, file, size, LONGEST) : NULL;
    if (!ears) return of_no_use("ears.bin", room ? "there is not enough memory for it" : "it is broken, or a model of another kind");
    say("speech: ears.bin, %.1f MB, is ready", (double)size / 1000000);

    // Which words follow each other. With that the quick way of the model is better than its other one
    file = load("words.bin", &size);
    if (!file) return;
    room = ears_words_size(ears, file, size);
    place = room ? memory(room) : NULL;
    if (!place) return of_no_use("words.bin", room ? "there is not enough memory for it" : "it is broken");
    if (!ears_words(ears, place, file, size)) return of_no_use("words.bin", "it was made for another ears.bin");
    ears_quick(ears, true);
    say("speech: words.bin, %.1f MB, helps it", (double)size / 1000000);
}

class Ears : public CTask
{
public:
    Ears(struct writer *w) : me(w) { SetName("ears"); }
    void Run(void) override
    {
        // The chip for Wi-Fi reads its program from the same card in more than 500 small pieces, and waits for one of ours each time
        for (uint32_t since = now(); !strcmp(wifi_air().state, "STARTS") && ago(since) < 30000; ) let_others(50);
        load_ears();                                           // takes seconds. Until then the newest phrase waits, and the computers write already
        if (ears) {
            ears_prepare(ears);
            work();
        }
        for (;;) {
            if (!ears) {
                begin(me);
                end(me, "", "its model is of no use");
                continue;
            }
            me->now.number = 0;
            for (idle = true; !guess && !me->now.number && !me->next.number; ) let_others(5);
            idle = false;
            if (!guess && !me->now.number) begin(me);          // else it is there already
            const uint32_t begun = now();
            times_begin();
            ears_hear(ears, me->now.sound, me->now.samples);
            work();
            const uint32_t done = now();
            ears_text(ears, words, sizeof words);
            ears_tidy(words);
            while (guess) let_others(5);                       // the text is there, but somebody may go on speaking
            if (!me->now.number) continue;                     // and so it was
            seen += ears_seen(ears);
            times_phrase(begun - me->now.ended, done - begun);
            end(me, words, NULL);
        }
    }

private:
    void work(void)                                            // until ears_done
    {
        __atomic_store_n(&thinks, true, __ATOMIC_RELEASE);
        cores_call();
        uint32_t told = now();
        // This core helps as well, but nobody may have to wait for long: the network, the shells ... After a piece that took too long it leaves
        // out a few, and more of them if the next one is no better. Without a picture no other core is awake
        for (int skip = 0, most = 2; ears_done(ears) < 1; ) {
            if (skip) {
                skip--;
                let_others(10);
            } else {
                const uint64_t start = clock_us();
                speech_piece();
                const bool slow = screen.w && clock_us() - start > SPEECH_PIECE;
                if (slow) skip = most, most = least(2 * most, 64);
                else most = 2;
                awake stay;
                let_others();
            }
            if (!me->now.number || ago(told) < 200) continue;  // of a guess nobody hears anything
            told = now();
            ears_text(ears, words, sizeof words);
            tell(me, me->now.number, SAID_WAITS, (int)(ears_done(ears) * 1000), words);
        }
        __atomic_store_n(&thinks, false, __ATOMIC_RELEASE);
    }

    static inline char words[sizeof writing::text];
    struct writer *me;
};

// ---- a computer in the network

class Sender : public CTask
{
public:
    Sender(struct writer *w, const struct recipient *r) : me(w), to(r) { SetName("send"); }
    void Run(void) override
    {
        for (;;) {
            begin(me);
            const char *trouble = ask();
            end(me, words, trouble);
        }
    }

private:
    const char *ask(void)                                      // NULL: its text is in "words"
    {
        const char *trouble = "no network";
        for (int i = 0; i < 2; i++) {
            const bool air = i ? !by_air : by_air;             // the way that worked the last time comes first
            CNetSubSystem *net = air ? wifi_net() : cable_net();
            if (!net) continue;
            CIPAddress address;
            CDNSClient names(net);
            trouble = "this name has no address";
            if (!names.Resolve(to->host, &address)) continue;
            CSocket s(net, IPPROTO_TCP);
            trouble = "it does not answer";
            if (s.Connect(address, (u16)to->port) < 0) continue;
            by_air = air;
            return talk(&s);
        }
        return trouble;
    }

    const char *talk(CSocket *s)
    {
        struct speech_request r;
        struct speech_answer a;
        u8 some[FRAME_BUFFER_SIZE];
        const uint32_t since = now();
        if (!speech_ask(&r, to->host, to->port, to->path, to->name, me->now.sound, me->now.samples)) return "its name or path cannot be sent";
        speech_listen(&a, words, sizeof words);
        s->SetOptionSendTimeout(PATIENCE / 3 * 1000);
        for (size_t sent = 0; ; ) {
            enum speech_state state = SPEECH_WAITS;            // it may also answer before it has all, if it does not want it
            int n = s->Receive(some, sizeof some, MSG_DONTWAIT);
            if (n) state = n > 0 ? speech_read(&a, some, (size_t)n) : speech_end(&a);
            if (state == SPEECH_WAITS && ago(since) > PATIENCE) return "it takes too long";
            if (state == SPEECH_TEXT) return NULL;
            if (state == SPEECH_WRONG) return a.wrong;
            const void *from;
            size_t more = speech_bytes(&r, sent, &from);
            if (more > 4096) more = 4096;
            const int done = more ? s->Send(from, (unsigned)more, 0) : 0;
            if (done < 0) return done == -NET_ERROR_WOULD_BLOCK ? "it takes too long" : "it has hung up";
            sent += more;
            if (!more && !n) let_others(5);
        }
    }

    struct writer *me;
    const struct recipient *to;
    bool by_air = false;
    char words[sizeof writing::text];
};

// ---- the page: it gets ready here, on core 0, while the older one is on the screen

static struct said page[2];
static const struct spoken *about[2];                          // the phrase that this page shows
static int shown = -1, taken = -1;                             // which one is on the screen, and which one core 1 knows of. -1: none
static uint32_t came, goes;                                    // when, in ms

static int still(uint32_t when) { return (int)(when - now()); }                                      // so many ms until then; below 0: it is over

const struct said *speech_page(int *strength)
{
    int n = __atomic_load_n(&shown, __ATOMIC_ACQUIRE);
    __atomic_store_n(&taken, n, __ATOMIC_RELEASE);             // so nobody draws the other one any more
    if (n < 0) return NULL;
    for (int i = 0; i < writers; i++) said_part(&page[n], i, __atomic_load_n(&about[n]->by[i].part, __ATOMIC_RELAXED));
    const uint32_t in = ago(came);
    const int left = still(goes);
    *strength = in < FADES ? (int)(in * 256 / FADES) : 256;
    if (left < FADES) *strength = left > 0 ? *strength * left / FADES : 0;
    return *strength ? &page[n] : NULL;
}

class Page : public CTask
{
public:
    Page(void) { SetName("page"); }
    void Run(void) override
    {
        const size_t size = said_size(screen.w, screen.h);
        char *place[2] = { memory(size), memory(size) };
        if (!place[0] || !place[1]) return say("speech: there is not enough memory to show it");
        unsigned number = 0, old = 0;                          // of the newest page's phrase; and of the last one before somebody said "speech on"
        int newest = 1;
        uint32_t made = 0;
        bool waits = false;                                    // for a text: the seconds run
        for (;; let_others(20)) {
            if (shown >= 0 && (!on || still(goes) <= 0)) show(-1);
            if (!on) old = phrases;
            if (phrases == old || (!changed && !(waits && ago(made) >= 1000))) continue;
            changed = waits = false;
            made = now();
            const struct spoken *k = &kept[phrases % KEPT];
            struct said_row row[SAID_ROWS];
            char note[SAID_ROWS][16];
            bool words = false;
            for (int i = 0; i < writers; i++) {
                const struct writing *w = &k->by[i];
                words = words || *w->text;
                if (w->state == SAID_WAITS) text(note[i], sizeof note[i], "%u s", ago(k->ended) / 1000);
                else text(note[i], sizeof note[i], w->state == SAID_FAILED ? "" : "%.1f s", w->ms / 1000.);
                row[i] = { writer[i].name, note[i], w->text, w->state, w->part };
                waits = waits || w->state == SAID_WAITS;
            }
            // A door makes a phrase, too, but nobody finds a word in it. Then the last text stays, and a page without any goes at once
            if (!words && (!waits || k->seconds < 2)) {
                if (!waits && k->number == number) goes = now() + FADES;
                continue;
            }
            const int next = !newest;
            said_begin(&page[next], place[next], screen.w, screen.h, 64, 44, row, writers, k->seconds, k->number == number ? &page[newest] : NULL);
            while (said_step(&page[next])) let_others();
            if (k->number != number || shown < 0) came = now();
            number = k->number, newest = next, about[next] = k;
            goes = now() + (waits ? 2 * PATIENCE : STAYS);
            show(next);
        }
    }

private:
    void show(int n)
    {
        __atomic_store_n(&shown, n, __ATOMIC_RELEASE);
        while (__atomic_load_n(&taken, __ATOMIC_ACQUIRE) != n) let_others(5);
    }
};

// ---- from the microphone, or from a file on the card, to phrases

static struct phrase cutter;
static int16_t *room;
static unsigned cut_rate;                                      // for this one the cutter is ready; 0: for none
static volatile bool reads;                                    // a file, and not the microphone
static volatile bool stops;                                    // that: somebody said "speech off" meanwhile
static bool ready;                                             // there are writers, and room for a phrase
static class Shell *asks;                                      // the one that wants to hear a file. The others have to wait
static void (*shows)(class Shell *, unsigned number);          // its function for a phrase that is written down
static bool (*gone)(class Shell *);                            // and: is nobody there any more in this shell?

static void phrase_ready(void)
{
    if (reads && (stops || gone(asks))) return;
    hand_out(&cutter, room, reads ? now() : upto - (uint32_t)cutter.ended);      // a file has no clock
    if (!reads) return;
    for (int i = 0; i < writers && !gone(asks); )              // a file has time: until everybody has written it down
        if (writer[i].now.number || writer[i].next.number) let_others(20), i = 0;
        else i++;
    if (!gone(asks)) shows(asks, phrases);
}

static void hear(const int16_t (*from)[2], int n)
{
    for (int used; n > 0; from += used, n -= used)
        switch (phrase_hear(&cutter, from, n, &used)) {
        case PHRASE_READY: phrase_ready(); break;
        case PHRASE_GROWS: if (!reads) guess_look(&cutter, room); break;                   // a file does not pause: nothing to win there
        default: break;
        }
}

static void hear_end(void)
{
    const bool more = cut_rate;
    cut_rate = 0;
    if (more && phrase_end(&cutter) == PHRASE_READY && (on || reads)) phrase_ready();
    guess_wrong();                                             // if it still is one
}

static bool hears(unsigned rate)                               // all that a microphone may have, see mic.cpp
{
    return rate == 48000 || rate == 44100 || rate == 32000 || rate == 24000 || rate == 22050 || rate == 16000;
}

static void hear_begin(unsigned rate)
{
    hear_end();
    phrase_start(&cutter, cut_rate = rate, room, LONGEST);
}

void speech_turn(bool to)
{
    on = to && ready;
    if (on) return;
    stops = true;
    guess_wrong();
    for (struct writer *w = writer; w < writer + writers; w++) {                       // nobody gets what has not left yet
        if (!w->next.number) continue;
        w->lost++;
        tell(w, w->next.number, SAID_FAILED, 0, "(switched off)");
        w->next.number = 0;
    }
}

static const char *hear_file(const char *path)
{
    struct { char riff[4]; uint32_t size; char wave[4]; } head;
    struct { char name[4]; uint32_t size; } part;
    struct { uint16_t kind, channels; uint32_t rate, bytes; uint16_t block, bits; } fmt = { };
    FIL f;
    UINT got;
    if (!card_works() || !card_ok(f_open(&f, path, FA_READ))) return "there is no such file";
    const char *trouble = "this is no WAV file with 16 bits, one or two channels, and 16000, 22050, 24000, 32000, 44100 or 48000 samples a second";
    static int16_t some[1024][2];
    if (card_ok(f_read(&f, &head, sizeof head, &got)) && got == sizeof head && !memcmp(head.riff, "RIFF", 4) && !memcmp(head.wave, "WAVE", 4))
        while (card_ok(f_read(&f, &part, sizeof part, &got)) && got == sizeof part) {
            const uint64_t next = (uint64_t)f_tell(&f) + part.size + (part.size & 1);
            if (!memcmp(part.name, "fmt ", 4) && part.size >= sizeof fmt) {
                if (!card_ok(f_read(&f, &fmt, sizeof fmt, &got)) || got != sizeof fmt) break;
            } else if (!memcmp(part.name, "data", 4)) {
                const unsigned r = fmt.rate, c = fmt.channels;
                if (fmt.bits != 16 || !c || c > 2 || !hears(r)) break;
                trouble = NULL;
                hear_begin(r);                                 // first the end of what the microphone has heard
                reads = true, stops = false;
                for (uint32_t left = part.size / (2 * c); left && !stops && !gone(asks); ) {
                    {
                        awake stay;
                        if (!card_ok(f_read(&f, some, least(left, 1024) * 2 * c, &got))) trouble = "the card does not answer";
                    }
                    const UINT n = trouble ? 0 : got / (2 * c);        // some programs do not know the length yet when they begin to write
                    if (!n) break;
                    const int16_t *one = &some[0][0];
                    if (c == 1) for (int i = (int)n; i-- > 0; ) some[i][0] = some[i][1] = one[i];
                    hear(some, (int)n);
                    left -= n;
                    let_others();
                }
                if (stops) trouble = "\"speech off\" has stopped it";
                else if (gone(asks)) trouble = "nobody waits for it any more";
                hear_end();
                reads = false;
                break;
            }
            if (next > f_size(&f) || !card_ok(f_lseek(&f, (FSIZE_t)next))) break;
        }
    f_close(&f);
    return trouble;
}

const char *speech_hear(const char *path, void (*show)(class Shell *, unsigned number), bool (*nobody)(class Shell *), class Shell *s)
{
    if (!ready) return "speech to text is off, or not ready yet: the log says how far it is";
    if (asks) return "another file is being heard";
    asks = s, shows = show, gone = nobody;
    const char *trouble = hear_file(path);
    asks = NULL;
    return trouble;
}

bool speech_finish(bool (*nobody)(class Shell *), class Shell *s)
{
    if (!ready || asks) return true;                           // speech_hear() says so
    hear_end();
    asks = s, reads = true;                                    // the microphone has to wait meanwhile
    bool busy = true;
    for (const uint32_t since = now(); busy && ago(since) < 60000 && !nobody(s); ) {
        busy = speech_thinks();
        for (int i = 0; i < writers; i++) busy |= writer[i].now.number || writer[i].next.number;
        if (busy) let_others(20);
    }
    reads = false, asks = NULL;
    return !busy;
}

class Listener : public CTask
{
public:
    Listener(void) { SetName("speech"); }
    void Run(void) override
    {
        if (card_file("ears.bin")) {
            struct writer *w = new_writer("Pi");
            if (w) new Ears(pi = w);
        }
        for (const struct recipient &r : settings.send_to) {
            struct writer *w = *r.name ? new_writer(r.name) : NULL;
            if (!w) continue;
            new Sender(w, &r);
            say("speech: each phrase goes to %s, %s:%d, too", r.name, r.host, r.port);     // not its path: everybody can read the log, and some have a key there
        }
        if (!writers) return say("speech: nobody could write it down: no ears.bin on the card, no send_to in flow.txt");
        room = (int16_t *)memory(LONGEST * sizeof *room);
        if (!room) return say("speech: there is not enough memory for it");
        if (screen.w) new Page;
        ready = true;
        speech_turn(true);
        static int16_t some[480][2];
        unsigned turns = 0;
        uint64_t at = mic_frames();
        for (;; let_others(20)) {
            struct mic m = mic();
            if (!on || !m.there || m.silent || reads) {        // silent: plugged in, but it sends nothing. Then no pause ever ends a phrase
                if (!reads) hear_end();
                at = m.frames;
                continue;
            }
            if (m.rate != cut_rate) hear_begin(m.rate);
            while (at < m.frames && on && !reads) {            // both can change while the others have their turn
                unsigned n = m.frames - at < 480 ? (unsigned)(m.frames - at) : 480;
                if (!mic_copy(at, some, n)) {
                    const uint64_t newest = mic_frames();
                    say("speech: too late, %.1f s of sound are lost", (double)(newest - at) / m.rate);
                    hear_begin(m.rate);
                    at = newest;
                    break;
                }
                upto = now() - (uint32_t)((mic_frames() - at - n) * 1000 / m.rate);
                hear(some, (int)n);
                at += n;
                if (++turns > (mic_frames() - at) * 8 / m.rate) turns = 0, let_others();     // the more of it waits, the more at once
            }
        }
    }
};

void speech_start(void)
{
    if (settings.speech) new Listener;
}
