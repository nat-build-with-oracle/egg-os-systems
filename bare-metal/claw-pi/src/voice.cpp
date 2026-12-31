// The answer is heard, too. A part of claw.cpp, which includes it.
//      voice = jack      the bridge makes the sound (GET /speech?phrase=NAME&now), and it comes out of the 3.5 mm socket: speaker.cpp of Flow OS. Each sentence
//                        as soon as the model has written it: so it begins long before the answer is complete, and nobody knows how long it gets
//      voice = hat       the same, out of the loudspeaker at the ReSpeaker HAT V2.0. Only if flow.txt says so: the codec is set up for it at the start, or not at all
//      voice = home      the bridge lets a loudspeaker of the home say it (&to=home), and answers for how many ms that goes on
// While it speaks, also between two sentences, and until the echo is gone, nothing counts that the microphones hear: it would answer itself. Only what is new gets said, and only
// the newest answer: an older one goes when a newer one is there, not when somebody has only said something. Each time an answer is not heard the log says why, and the monitor, too.

namespace {

enum { ECHO = 150, FAINT = 150, AFTER = 500, PAUSE = 2000, FIRST = 12000, LONGEST_MS = 90000 };         // ms without ears after its own voice, for the echo of the room (half.h takes care of the rest); what is fainter, of 32767, is silence; ms after a loudspeaker elsewhere; the same if it soon goes on; samples that are there before it begins; ms
enum { NOISE = 2000, POLITE = 8000 };                          // it lets somebody speak for so many ms at most: as long as no words come of it; and if there are some

const char *const voices[] = { "off", "jack", "home", "hat" };
const char *own_way(void) { return voice == VOICE_HAT ? "ลำโพงบน HAT" : "3.5 mm"; }
const char *no_way(void) { return voice == VOICE_HAT ? "the loudspeaker at the HAT does not work|ลำโพงบน HAT ใช้ไม่ได้" : "the 3.5 mm socket does not work|ช่องเสียง 3.5 mm ใช้ไม่ได้"; }
const char *const NOTHING = "";                                // not a word of it is left to say: no fault

const char *number(const char *name)                           // of an order, as the log has it
{
    for (const char *c = name; *c; c++) if (*c == '-') name = c + 1;
    return name;
}

struct turn *order_of(const char *name)
{
    for (auto &t : turn) if (t.state != LEFT && !strcmp(t.name, name)) return &t;
    return NULL;                                               // long ago
}

void not_said(const char *name, const char *rest, const char *why, const char *thai)
{
    say("claw: order %s: %s not heard: %s", number(name), rest, why);
    if (struct turn *t = order_of(name)) text(t->note, sizeof t->note, "ไม่ได้พูด: %s", thai), fresh = true;
}

class Voice : public CTask
{
public:
    Voice(void) : CTask(0x8000) { SetName("voice"); }
    void Run(void) override
    {
        for (;; let_others(20)) {
            voicing = *to_say;
            if (!voicing) continue;
            const bool more = !strcmp(name, to_say);           // the same answer, once more: maybe it has grown since
            if (!more && pauses && order_of(name) && order_of(name)->state == DONE && !order_of(name)->quiet) not_said(name, "the rest of its answer is", "there is a newer one", "ส่วนที่เหลือ มีคำตอบใหม่กว่าแล้ว");
            if (!more) pauses = false;
            text(name, sizeof name, "%s", to_say);
            *to_say = 0;
            const bool home = voice == VOICE_HOME;
            if (voice == VOICE_OFF || (more && over)) continue;
            hush = false;
            if (home) polite(), begins();                      // it may speak before the bridge answers
            if (!more || !given) begin(home);
            const char *why = say_it(home);
            while (!home && speaker_plays() && !hush && (int)speaker_left() > given - loud) let_others(10), tells(home);           // a voice ends with some silence: nobody has to wait for that
            if (hush) {
                speaker_stop();
                while (speaker_plays()) let_others(5);
            }
            const bool heard = given > 0;
            if (speaks) spoke = now(), speaks = false;
            over = hush || (why && why != NOTHING);            // nobody wants the rest of it, or nobody has it
            const struct turn *t = order_of(name);
            pauses = !over && !home && t && t->state != DONE && t->state != FAILED;     // more of it may come
            if (why == NOTHING) {
                if (heard) continue;
                if (!t || t->state != DONE || *to_say) { *voiced.note = 0, fresh = true; continue; }          // it is asked for again when it is complete
                why = "the bridge has nothing of it to say|bridge ไม่มีอะไรให้พูด";
            }
            const char *thai = why ? strchr(why, '|') + 1 : NULL;                      // in the log in English, on the monitor in Thai
            if (why) say("claw: order %s: this answer is not heard%s: %.*s", number(name), heard ? " to its end" : "", (int)(thai - why) - 1, why), text(voiced.note, sizeof voiced.note, heard ? "พูดไม่จบ: %s" : "ไม่มีเสียง: %s", thai);
            else text(voiced.note, sizeof voiced.note, hush ? "หยุดพูดแล้ว · %s" : "พูดจบแล้ว · %s", voiced.way);
            text(voiced.step, sizeof voiced.step, "%s · %d ms · %.1f s", why ? thai : voiced.way, voiced.ms, voiced.all / 48000.);
            fresh = true;
        }
    }

private:
    void begin(bool home)
    {
        voiced = { };
        text(voiced.way, sizeof voiced.way, home ? "ลำโพงในบ้าน" : own_way());
        text(voiced.note, sizeof voiced.note, "กำลังเตรียมเสียง %s", voiced.way), text(voiced.name, sizeof voiced.name, "%s", name);
        told = started = now(), given = loud = 0, over = false, fresh = true;
    }

    void tells(bool home)                                      // how far it is, a few times a second
    {
        if (!speaks || ago(told) < 250) return;
        told = now(), fresh = true;
        voiced.at = home ? least((int)ago(home_since) * 48, voiced.all) : given - (int)speaker_left();
        if (open) text(voiced.note, sizeof voiced.note, "กำลังพูด %.1f s · %s", voiced.at / 48000., voiced.way);
        else text(voiced.note, sizeof voiced.note, "กำลังพูด %.1f / %.1f s · %s", voiced.at / 48000., voiced.all / 48000., voiced.way);
    }

    void polite(void)                                          // somebody is in the middle of a sentence
    {
        const uint32_t since = now();
        while (cutter.open && ago(since) < (saying.state == HEARS && *saying.question ? POLITE : NOISE) && !hush) let_others(20);
        waited = ago(since);
    }

    static void begins(void) { if (!hush) speaks = fresh = true; }

    const char *say_it(bool home)                              // NULL: it did. Else why not: "English|Thai"
    {
        for (int i = 0; i < 2; i++) {
            CNetSubSystem *net = i ? wifi_net() : cable_net();
            if (!net || !net_link(net).up) continue;
            CIPAddress address;
            CDNSClient names(net);
            if (!names.Resolve(bridge.host, &address)) continue;
            CSocket s(net, IPPROTO_TCP);
            if (s.Connect(address, (u16)bridge.port) < 0) continue;
            return hear(net, &s, home);
        }
        return "no way to the bridge|ติดต่อ bridge ไม่ได้";
    }

    const char *hear(CNetSubSystem *net, CSocket *s, bool home)
    {
        const int asks = text((char *)some, sizeof some, "GET /speech?phrase=%s%s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", name, home ? "&to=home" : "&now",
                              bridge.host, bridge.port);
        s->SetOptionSendTimeout(5000);
        if (s->Send(some, (unsigned)asks, 0) != asks) return "the bridge has hung up|bridge วางสาย";
        head_n = first_n = 0, left = -1, wav = 0, began = open = false;
        uint32_t since = now();                                // the last sign of life
        for (bool ends = false; !ends; ) {
            if (hush) return NULL;
            if (!net_link(net).up) return "the network is gone|เครือข่ายหลุด";
            const int n = s->Receive(some, sizeof some, MSG_DONTWAIT);
            if (n < 0) return open ? "it breaks off|คำตอบขาดกลางทาง" : "the bridge has hung up|bridge วางสาย";
            if (!n) {
                const bool waits = open && !left;              // for the next sentence, which is still being written or made
                if (ago(since) > (left < 0 && home ? 95000u : left < 0 || waits ? 50000u : 10000u)) return "the bridge does not answer|bridge ตอบช้าเกินไป";
                if (waits && first_n) {                        // the end of this one does not wait for it
                    if (put(first, first_n), first_n = 0, broken) return no_way();
                }
                if (waits) tells(false);
                let_others(5);
                continue;
            }
            for (int at = 0; at < n && !ends; ) {
                if (left < 0) {                                // still the head
                    if (head_n == sizeof head - 1) return "that is no bridge|ปลายทางไม่ใช่ bridge";
                    head[head_n++] = (char)some[at++], head[head_n] = 0;
                    if (head_n < 4 || strcmp(head + head_n - 4, "\r\n\r\n")) continue;
                    if (!strncmp(head, "HTTP/1.1 410 ", 13)) return NOTHING;
                    if (strncmp(head, "HTTP/1.1 200 ", 13)) return strncmp(head, "HTTP/1.1 501 ", 13) ? "the bridge has no speech for it|bridge ทำเสียงไม่สำเร็จ" : "the bridge was started without a voice|bridge เปิดไว้โดยไม่มีเสียงพูด";
                    const char *size = strstr(head, "Content-Length: ");
                    open = !size && strstr(head, "Transfer-Encoding: chunked"), left = 0;
                    if (!size && !open) return "that is no bridge|ปลายทางไม่ใช่ bridge";
                    if (size) for (size += 16; *size >= '0' && *size <= '9' && left < 1 << 26; size++) left = left * 10 + *size - '0';
                    if (char *by = strstr(head, "X-Voice: ")) {
                        if (char *end = strchr(by, '\r')) *end = 0;
                        text(voiced.way, sizeof voiced.way, "%s → %s", by + 9, home ? "ลำโพงในบ้าน" : own_way());
                    }
                    if (!voiced.ms) voiced.ms = (int)ago(started);
                    if (!home && !open) voiced.all = (left - 44) / 2;
                    head_n = 0;
                } else if (open && !left) {                    // so many bytes come next, says a line of its own, and an empty one ends them
                    const char c = (char)some[at++];
                    if (c != '\n') { if (c != '\r' && head_n < (int)sizeof size_of - 1) size_of[head_n++] = c; continue; }
                    size_of[head_n] = 0;
                    if (!head_n) continue;
                    head_n = 0;
                    const char *d = size_of;
                    for (; ((*d >= '0' && *d <= '9') || (*d >= 'a' && *d <= 'f')) && left < 1 << 22; d++) left = left * 16 + (*d <= '9' ? *d - '0' : *d - 'a' + 10);
                    if (!left && *d) return "it breaks off|คำตอบขาดกลางทาง";                      // "0;broken"
                    if (!strncmp(d, ";voice=", 7)) text(voiced.way, sizeof voiced.way, "%s → %s", d + 7, own_way());         // the first one has failed, and another goes on
                    ends = !left;
                    continue;
                } else if (home) {                             // a number
                    if (head_n < 8) head[head_n++] = (char)some[at], head[head_n] = 0;
                    at++, left--;
                } else {
                    const int k = least(n - at, left);
                    if (const char *why = sound(some + at, k)) return why;
                    at += k, left -= k;
                }
                ends = !left && !open;
            }
            since = now();                                     // also after a wait for the socket
        }
        if (!home) {
            put(first, first_n), first_n = 0;
            if (open) open = false, voiced.all = given;        // now it is known
            return broken ? no_way() : NULL;
        }
        int ms;
        if (!number_read(head, 0, LONGEST_MS, &ms)) return "that is no bridge|ปลายทางไม่ใช่ bridge";
        voiced.all = ms * 48, home_since = now();
        while (ago(home_since) < (uint32_t)ms && voice == VOICE_HOME) let_others(20), tells(true);
        return NULL;
    }

    const char *sound(const u8 *from, int n)                   // a WAV file, as tools/voice.py makes it: 44 bytes, and then the samples
    {
        for (int i = 0; i < n; i++, wav++) {
            if (wav < 44) {
                head[wav] = (char)from[i];
                static const unsigned char form[] = { 1, 0, 1, 0, 0x80, 0xbb, 0, 0 };                    // whole numbers, one channel, 48000 Hz
                if (wav == 43 && (memcmp(head, "RIFF", 4) || memcmp(head + 20, form, sizeof form) || head[34] != 16)) return "the bridge sends another sound than we can play|bridge ส่งเสียงแบบที่เล่นไม่ได้";
                continue;
            }
            if (!(wav & 1)) { low = from[i]; continue; }
            first[first_n++] = (int16_t)(low | from[i] << 8);
            if (first_n < FIRST) continue;
            put(first, first_n), first_n = 0;
            if (broken) return no_way();
            if (hush) return NULL;
        }
        return NULL;
    }

    void put(const int16_t *from, int n)
    {
        broken = false;
        if (!began) {
            polite(), begins(), began = true;
            const struct turn *t = order_of(name);
            char when[80] = ", the answer is still being written", polite[60] = "";
            if (t && t->state == DONE) text(when, sizeof when, ", %.1f s after the answer", ago(t->ended) / 1000.);
            if (waited > 100) text(polite, sizeof polite, ". It let somebody speak for %.1f s", waited / 1000.);
            if (!given && t && !hush) say("claw: order %s: its first sound after %.1f s%s%s", number(name), ago(t->began) / 1000., when, polite);
        }
        while (n && !hush) {
            const int done = speaker_put(from, (unsigned)n);
            if (done < 0) { broken = true; return; }
            for (int i = 0; i < done; i++) if (from[i] > FAINT || from[i] < -FAINT) loud = given + i + 1;
            from += done, n -= done, given += done;
            if (n) let_others(10);
            tells(false);
        }
    }

    char name[sizeof turn->name] = "", head[600], size_of[120];
    u8 some[FRAME_BUFFER_SIZE], low = 0;
    int16_t first[FIRST];
    uint32_t told = 0, started = 0, home_since = 0, waited = 0;
    int given = 0, loud = 0;                                   // samples for the loudspeaker so far; up to the last one that is no silence
    int head_n = 0, first_n = 0, left = 0, wav = 0;
    bool began = false, broken = false, open = false, over = false;       // open: it has not said how much comes
};

// Its answer is there, or its first words. One that waits already goes only for an answer: what is still being written can fail
void say_next(const struct turn *t)
{
    if (voice == VOICE_OFF) return;
    if (t->quiet) {
        if (struct turn *o = order_of(t->name); o && o->state == DONE && strcmp(voiced.name, o->name)) text(o->note, sizeof o->note, "กดปุ่มให้เงียบแล้ว"), fresh = true;
        return;
    }
    const bool other = *to_say && strcmp(to_say, t->name);
    if (other && t->state != DONE) return;
    if (other && strcmp(to_say, voiced.name)) not_said(to_say, "its answer is", "there is a newer one", "มีคำตอบใหม่กว่าแล้ว");
    text(to_say, sizeof to_say, "%s", t->name);
}

bool sounds(void) { return own_voice() && (speaks || voicing || *to_say); }

// An order of which the words are known, so it is one: a noise in the room must not take the button away from who wants to mute
bool runs(const struct turn &t) { return (t.state == SENDS || t.state == ASKS) && *t.question && !t.quiet; }

bool answers(void)
{
    if (sounds()) return true;
    for (const auto &t : turn) if (own_voice() && runs(t)) return true;
    return false;
}

bool just_quiet(void)                                          // who presses a moment too late, or twice
{
    enum { LATE = 2000 };
    return own_voice() && ((quiet_at && ago(quiet_at) < LATE) || (*voiced.name && ago(spoke) < LATE));
}

void voice_set(int to)
{
    voice = to, fresh = true;
    if (to == VOICE_OFF && *to_say && strcmp(to_say, voiced.name)) not_said(to_say, "its answer is", "the voice was switched off", "ปิดเสียงพูดแล้ว");
    if (to == VOICE_OFF) *to_say = 0, hush = true;
    say("claw: voice %s", voices[to]);
}

}

// No more of the answer that is heard, of the one that waits, and of those that are still being made: not a sound, and nobody asks the bridge for it again. The answer itself
// stands on the monitor all the same, and the microphones go on. False: there was nothing to be quiet about
bool claw_quiet(void)
{
    if (!claw || !answers()) return false;
    for (auto &t : turn) if (runs(t) || (*to_say && !strcmp(t.name, to_say))) t.quiet = true;
    *to_say = 0, hush = true, quiet_at = now() | 1, fresh = true;
    say("claw: no more of this answer");
    return true;
}

void claw_voice_key(void)                                      // off, and again what it was
{
    static int last = settings.says == settings::VOICE_OFF ? (int)VOICE_JACK : (int)settings.says;
    if (!claw) return;
    if (voice != VOICE_OFF) last = voice;
    voice_set(voice == VOICE_OFF ? last : VOICE_OFF);
}

void claw_voice_command(Shell *s, char **w)
{
    if (!claw) return s->fail(), s->print("there is no \"send_to = claw ...\" in flow.txt\n");
    for (int i = 0; *w[1] && i < 4; i++) {
        if (strcmp(w[1], voices[i])) continue;
        const bool hat = settings.says == settings::VOICE_HAT;                         // speaker.cpp goes one way, from the start on
        if (i == (hat ? VOICE_JACK : VOICE_HAT)) return s->fail(), s->print("only with \"voice = %s\" in flow.txt, and a new start\n", voices[i]);
        return voice_set(i);
    }
    if (*w[1]) return s->fail(), s->print("voice off, or: voice jack, voice home, voice hat\n");
    s->print("voice %s%s\n", voices[voice], speaks ? ", it speaks" : "");
}
