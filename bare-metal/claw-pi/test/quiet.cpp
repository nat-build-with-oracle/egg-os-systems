// src/quiet.h: less noise in a sentence. On this computer; the sentence comes on standard input, 48000 samples a second (bars.sh). What the ears make of it: README
#include "../src/quiet.h"
#include "noise.h"
#include <cstdio>
#include <vector>
typedef std::vector<int16_t> sound;
static int bad; static void tell(bool good, const char *what, double is) { printf("%s quiet: %s (%.1f)\n", good ? "ok  " : "BAD ", what, is); bad += !good; }
static quiet q;
static sound clean(const sound &in, unsigned step)             // as it comes from the microphone: a piece, and then all that is there so far
{
    sound out(in.size() + 1, 12345); quiet_begin(&q); int ready = 0; sound seen = out;
    for (size_t at = 0; at < in.size(); at += step ? step : in.size()) {
        quiet_go_on(&q, in.data(), (int)at, out.data(), false);
        for (int i = 0; i < ready; i++) if (out[(size_t)i] != seen[(size_t)i]) { tell(false, "what is ready does not change any more", i); return out; }
        ready = q.ready, seen = out;
    }
    quiet_go_on(&q, in.data(), (int)in.size(), out.data(), true);
    if (q.ready != (int)in.size() || out[in.size()] != 12345) tell(false, "at the end all of it is ready, and nothing behind it was touched", q.ready);
    out.pop_back(); return out;
}
static double power(const sound &a, size_t from, size_t to) { double s = 0; for (size_t i = from; i < to; i++) s += (double)a[i] * a[i]; return s / (double)(to - from); }
static double apart(const sound &a, const sound &b) { double s = 0, d = 0; for (size_t i = 0; i < a.size(); i++) s += (double)a[i] * a[i], d += pow((double)b[i] - a[i], 2); return 10 * log10(s / (d + 1)); }
int main()
{
    sound raw(1 << 21); raw.resize(fread(raw.data(), 2, raw.size(), stdin)); if (raw.size() < 96000) return puts("BAD  quiet: no sentence came"), 1;
    sound voice(8000, 0); for (size_t i = 0; i + 2 < raw.size(); i += 3) voice.push_back((int16_t)((raw[i] + raw[i + 1] + raw[i + 2]) / 3 / 4));             // half a second before it, as in a phrase
    const auto room = fan(voice.size()); const double loud = sqrt(power(voice, 8000, voice.size())); sound noisy = voice; for (size_t i = 0; i < noisy.size(); i++) noisy[i] = (int16_t)lrint(voice[i] + room[i] * loud / 2);
    const sound one = clean(noisy, 0), two = clean(noisy, 173), three = clean(voice, 500);
    tell(one == two, "it is the same in one piece and in many", 0);
    const double before = apart(voice, noisy), after = apart(voice, one), less = 10 * log10(power(one, 1000, 7000) / power(noisy, 1000, 7000));
    tell(after > before + 5, "beside a fan, 6 dB below the voice: so many dB nearer to the voice alone", after - before);
    tell(less < -10, "the fan alone, before the voice, in dB", less);
    tell(apart(voice, three) > 35, "a voice without noise stays as it is, dB", apart(voice, three));
    sound talks(voice.begin() + 16000, voice.end()); const double kept = apart(talks, clean(talks, 160)); tell(kept > 10, "somebody speaks from the first moment on: that is not taken for the room, dB", kept);
    for (size_t n : { 0u, 1u, 100u, 511u, 512u, 6399u, 6400u, 6401u }) clean(sound(noisy.begin(), noisy.begin() + (long)n), 100);                                  // too short to know the room
    const sound none = clean(sound(20000, 0), 160); tell(power(none, 0, none.size()) == 0, "a microphone that gives nothing", 0);
    sound top(40000); for (size_t i = 0; i < top.size(); i++) top[i] = i % 50 < 25 ? 32767 : -32768; clean(top, 160); tell(true, "as loud as it can be", 0);
    return bad != 0;
}
