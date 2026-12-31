// The 3.5 mm socket of a Raspberry Pi 3: two PWM channels, which Circle's DMA fills. The HAT shares nothing with it: its sound has the crystal of
// the codec as its clock, and pins, DMA channel and interrupt of its own.
//
// Nothing here is touched before somebody has something to play, and if it does not start, all the rest goes on without it. The socket is at 0 V
// while it is silent. For sound the pins have to stand in the middle: they go there slowly, and back, or each word would begin with a crack.
//
// With "voice = hat" in flow.txt it is the loudspeaker at the ReSpeaker HAT V2.0 instead, and the socket stays as it is. Then hat.cpp takes the samples. How loud
// that can get at most is fixed in the codec, not here. Its amplifier is always on, so the codec is muted whenever there is nothing to say.
#include "shell.h"
#include <circle/interrupt.h>
#include <circle/sound/pwmsoundbasedevice.h>
#include <math.h>

#define RATE 48000                                             // Hz
#define CHUNK 1024                                             // frames for each interrupt: every 21 ms. There are two, so it may be so late
#define ROOM (1u << 17)                                        // samples: 2.7 s

enum { LOUDEST = 3,                                            // a third of what the socket can do, whatever gets played
       SLOPE = RATE / 10,                                      // from 0 V to the middle, in samples
       LINGER = RATE / 2,                                      // it stays there for so long: there may come more
       FADE = RATE / 100 };                                    // speaker_stop(): the sound goes away in 10 ms

static int16_t queue[ROOM];
static uint32_t given, played;                               // samples since the start: given by tasks, played by the interrupt
static volatile bool ends;                                     // speaker_stop(): nothing of what is in the queue counts any more
static volatile unsigned holes;                                // so often the sound had to wait for the next sample

static bool at_hat(void) { return settings.says == settings::VOICE_HAT; }

class Socket : public CPWMSoundBaseDevice
{
public:
    Socket(void) : CPWMSoundBaseDevice(CInterruptSystem::Get(), RATE, CHUNK * 2), middle(GetRangeMax() / 2) { }

    unsigned GetChunk(u32 *to, unsigned words) override        // in the interrupt: left and right in turns
    {
        const uint32_t end = __atomic_load_n(&given, __ATOMIC_ACQUIRE);
        uint32_t at = played;
        bool sounds = false;
        for (unsigned i = 0; i < words; i += 2) {
            int sample = 0;
            if (ends && (fade == 0 || at == end)) at = end, fade = FADE, ends = false;
            const bool more = at != end;
            if (more || quiet < LINGER) { if (up < SLOPE) up++; }
            else if (up) up--;
            if (more && up == SLOPE) {
                if (quiet > 0 && quiet < LINGER && begun) holes = holes + 1;
                sample = queue[at++ % ROOM], quiet = 0, begun = true;
                if (ends) sample = sample * --fade / FADE;
            } else if (!more && quiet < LINGER && ++quiet == LINGER) begun = false;
            to[i] = to[i + 1] = (u32)(middle * up / SLOPE + sample * middle / (32768 * LOUDEST));
            sounds = sounds || up;
        }
        __atomic_store_n(&played, at, __ATOMIC_RELEASE);
        return sounds ? words : 0;                             // 0: the DMA stops
    }

private:
    const int middle;
    int up = 0, quiet = LINGER, fade = FADE;
    bool begun = false;
};

static Socket *jack;
static bool broken;

// ---- the loudspeaker at the HAT

enum { SPILL = 45, REST = 500, ECHO = 150, FAINT = 150 };      // ms: what hat.cpp has taken is over so much later, at most; then it stays open for so long; and so long the room may answer. What is fainter, of 32767, is silence
static volatile uint32_t sounded;                              // when hat.cpp took the last sample that is no silence

static void feed(int16_t *to, unsigned n)                      // in the interrupt
{
    static int fade = FADE;
    static unsigned gap = RATE, lead;                          // samples since the last one; and since there is something new
    const uint32_t end = __atomic_load_n(&given, __ATOMIC_ACQUIRE);
    uint32_t at = played;
    const bool open = hat_open();
    // After silence it begins with a tenth of a second in the queue, or when it has waited for so long: whoever writes may be late with the next piece
    const bool waits = open && !ends && at != end && gap >= RATE / 2 && end - at < SLOPE && lead < SLOPE;
    lead = waits ? lead + n : 0;
    for (unsigned i = 0; i < n; i++) {
        if (ends && (!open || fade == 0 || at == end)) at = end, fade = FADE, ends = false;
        to[i] = 0;
        if (!open || waits || at == end) { if (gap < RATE) gap++; continue; }
        if (gap > 0 && gap < RATE / 2) holes = holes + 1;
        gap = 0, to[i] = queue[at++ % ROOM];
        if (ends) to[i] = (int16_t)(to[i] * --fade / FADE);
        if (to[i] > FAINT || to[i] < -FAINT) sounded = now();
    }
    __atomic_store_n(&played, at, __ATOMIC_RELEASE);
}

static bool turns;                                             // a task mutes or unmutes: that takes some ms, and another one could come in

static bool hat_works(void)                                    // and is open when there is something to play
{
    while (turns) let_others(1);
    if (hat_voice() && (hat_open() || __atomic_load_n(&played, __ATOMIC_ACQUIRE) == given)) return true;
    turns = true;
    const bool good = hat_mute(false);
    turns = false;
    if (!good) given = __atomic_load_n(&played, __ATOMIC_ACQUIRE), ends = false;               // or it would be heard whenever it works again
    return good;
}

void speaker_start(void) { if (at_hat()) hat_speaks(feed); }

void speaker_rest(void)
{
    if (!at_hat() || turns || !hat_open() || __atomic_load_n(&played, __ATOMIC_ACQUIRE) != given || ago(sounded) < SPILL + REST) return;
    turns = true;
    hat_mute(true);
    turns = false;
}

bool speaker_near(void) { return at_hat() && sounded && ago(sounded) < SPILL + ECHO; }

// ---- for both

static bool works(void)                                        // and starts it when there is something to play
{
    if (at_hat()) return hat_works();
    if (broken) return false;
    if (!jack) {
        if (RASPPI >= 4) return broken = true, say("speaker: the 3.5 mm socket of this board has not been tried yet"), false;
        jack = new Socket;
    }
    if (jack->IsActive() || __atomic_load_n(&played, __ATOMIC_ACQUIRE) == given) return true;
    if (jack->Start()) return true;
    broken = true;                                             // not deleted: nobody knows what its DMA does
    say("speaker: the 3.5 mm socket does not start");
    return false;
}

int speaker_put(const int16_t *from, unsigned n)
{
    if (ends && (at_hat() ? hat_voice() : jack && jack->IsActive())) return 0;                 // first the old sound goes away
    ends = false;
    const uint32_t room = ROOM - (given - __atomic_load_n(&played, __ATOMIC_ACQUIRE));
    if (n > room) n = room;
    for (unsigned i = 0; i < n; i++) queue[(given + i) % ROOM] = from[i];
    __atomic_store_n(&given, given + n, __ATOMIC_RELEASE);
    return works() ? (int)n : -1;
}

bool speaker_plays(void)
{
    if (at_hat() && hat_open() && sounded && ago(sounded) < SPILL) return true;
    if (broken || __atomic_load_n(&played, __ATOMIC_ACQUIRE) == given) return false;
    return works();                                            // the DMA may have stopped just when the last samples came
}

unsigned speaker_left(void) { return given - __atomic_load_n(&played, __ATOMIC_ACQUIRE); }
void speaker_stop(void) { if (speaker_plays()) ends = true; }

// ---- for the shell

void speaker_tone(Shell *s, char **w)
{
    int hz = 440, seconds = 2;
    if ((*w[1] && !number_read(w[1], 50, 8000, &hz)) || (*w[2] && !number_read(w[2], 1, 60, &seconds)))
        return s->fail(), s->print("tone, or: tone HZ SECONDS, from 50 to 8000 and from 1 to 60\n");
    const float soft = 9830;                                   // of 32767, 10 dB below the loudest there is. The socket gives a third of that: a tenth of what it can do
    const uint32_t from = given;
    const unsigned all = (unsigned)seconds * RATE, before = holes;
    int16_t some[480];
    for (unsigned at = 0; at < all && !s->stopped(); ) {
        unsigned n = least(480, all - at);
        for (unsigned i = 0; i < n; i++) {
            const unsigned edge = least(at + i, all - 1 - at - i);                     // it begins and ends softly, in 20 ms
            const float part = edge < 960 ? (float)edge / 960 : 1;
            some[i] = (int16_t)(soft * part * sinf(6.2831853f * (float)((uint64_t)(at + i) * (unsigned)hz % RATE) / RATE));
        }
        const int done = speaker_put(some, n);
        if (done < 0) return s->fail(), s->print(at_hat() ? "the loudspeaker at the HAT does not work now: it has to be a V2.0, and its microphones have to be on\n" : "the 3.5 mm socket does not work here, see log\n");
        at += (unsigned)done;
        if ((unsigned)done < n) let_others(10);
    }
    if (s->stopped()) speaker_stop();
    while (speaker_plays()) let_others(10);
    s->print("%d Hz, %u samples went to the %s, %u holes\n", hz, given - from, at_hat() ? "loudspeaker at the HAT" : "3.5 mm socket", holes - before);
}
