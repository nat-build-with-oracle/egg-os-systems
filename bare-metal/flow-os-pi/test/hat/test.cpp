// The driver of the HAT, src/pi/hat.cpp and what it uses of Circle, on a normal computer: against the registers of a Raspberry Pi and of the
// two codecs, as board.cpp has them from the data sheets. What gets written to the codecs is compared with a table, which says why.
#include "../../src/pi/hat.cpp"
#include "board.h"
#include <math.h>
#include <sanitizer/common_interface_defs.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

// ---- what the kernel has in main.cpp

uint64_t clock_us(void) { return board_ns() / 1000; }
uint32_t now(void) { return (uint32_t)(clock_us() / 1000); }
uint32_t ago(uint32_t when) { uint32_t ms = now() - when; return ms > UINT32_MAX - 1000 ? 0 : ms; }

static int failed;
static void check(bool good, const char *fmt, ...)
{
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("%s %s\n", good ? "ok     " : "FAILED ", line);
    if (!good) failed++;
}

// ---- the table. A number of 0 for ms: at once. READ: the register is only asked for

enum { READ = -1 };
struct row { int reg, value; unsigned ms; const char *page, *why; };      // ms: at least so long after the one before

static const struct row v1_on[] = {                            // WM8960, Production Data Rev 4.2
    { 15, 0x000, 0, "72", "reset: the codec may still run from before a restart" },
    { 27, 0x040, 0, "41, 76", "VROI: outputs, which are off, hang on the reference through 20 kOhm: no pop. ADC_ALC_SR 000: 44.1 and 48 kHz" },
    { 28, 0x09c, 0, "76, 77", "against pops: POBCTRL, BUFDCOPEN, BUFIOEN, SOFT_ST" },
    { 25, 0x180, 0, "64", "VMIDSEL 11, 2 x 5 kOhm: charges the 10 uF at VMID with 25 ms instead of 250 ms" },
    { 25, 0x1c0, 75, "64", "VREF, necessary for all other functions, after three times those 25 ms" },
    { 28, 0x008, 0, "77", "BUFIOEN alone stays: inputs and outputs keep their bias" },
    { 52, 0x038, 0, "60, 61", "PLL: SDM 1 fractional, PLLPRESCALE 1: 24 MHz / 2, N = 8" },
    { 53, 0x031, 0, "60, 61", "K = 0x3126e9: 12 MHz * (8 + K / 2^24) = 98.304 MHz" },
    { 54, 0x026, 0, "60, 61", "K" },
    { 55, 0x0e9, 0, "60, 61", "K" },
    { 26, 0x001, 0, "65", "PLL_EN. The other bits are 0: both DACs and all outputs stay off" },
    { 4, 0x005, 10, "57", "CLKSEL 1: the PLL (it has settled), SYSCLKDIV 10: / 2 = 12.288 MHz, ADCDIV 000: SYSCLK / 256 = 48000 Hz" },
    { 8, 0x1c4, 0, "58", "BCLKDIV 0100: SYSCLK / 4 = 3.072 MHz = 64 * 48000 Hz. DCLKDIV 111 as after a reset" },
    { 7, 0x04a, 0, "52", "MS 1: master. WL 10: 24 bits. FORMAT 10: I2S" },
    { 9, 0x040, 0, "47, 48", "ALRCGPIO: ADCLRC becomes an input, because the board ties it to the output DACLRC" },
    { 24, 0x004, 0, "53, 54", "LRCM: DACLRC also runs when only the ADC is on" },
    { 32, 0x138, 0, "21, 23", "LMN1: LINPUT1 (MIC1) to the PGA, LMICBOOST 11: +29 dB, LMIC2B: PGA to the boost mixer" },
    { 33, 0x138, 0, "21, 23", "the same for RINPUT1 (MIC2)" },
    { 0, 0x117, 0, "22", "left PGA 0 dB, not muted; IPVU takes both over" },
    { 1, 0x117, 0, "22", "right" },
    { 47, 0x030, 0, "20, 65", "LMIC, RMIC: the PGAs. LOMIX, ROMIX stay off" },
    { 25, 0x0fc, 0, "64", "VMIDSEL 01: 2 x 50 kOhm, VREF, AINL, AINR, ADCL, ADCR: now the clocks run. MICB stays off, the microphones hang on AVDD" },
    { 0, 0x13f, 5, "6, 22", "PGA +30 dB: its input has 3 kOhm then, and charges the 10 uF before the microphone quickest" },
    { 1, 0x13f, 0, "6, 22", "right" },
    { 0, 0x127, 750, "22", "PGA +12 dB, with the boost 41 dB: 94 dB SPL at a microphone of -42 dBV/Pa are -1 dB of full scale" },
    { 1, 0x127, 0, "22", "right" },
};
static const struct row v1_off[] = {
    { 25, 0x0f0, 0, "64", "both ADCs off: the clocks stop" },
    { 47, 0x000, 1, "65, 66", "PGAs off, 1 ms later" },
    { 26, 0x000, 0, "65", "PLL off" },
    { 28, 0x09c, 0, "76, 77", "against pops, while the reference goes down" },
    { 25, 0x000, 0, "64", "everything off" },
};
static const struct row v2_on[] = {                            // TLV320AIC3104, SLAS510G
    { 0, READ, 0, "48", "which page?" },
    { 17, READ, 0, "55", "0xff after a reset: is it this chip?" },
    { 18, READ, 0, "55", "0xff" },
    { 21, READ, 0, "56", "0x78" },
    { 24, READ, 0, "57", "0x78" },
    { 102, READ, 0, "75", "0x02" },
    { 107, READ, 0, "77", "two ones in the middle" },
    { 0, 0x00, 0, "48", "page 0" },
    { 1, 0x80, 0, "48", "reset: the codec may still run from before a restart" },
    { 0, READ, 1, "48", "0x00: are these the values that a reset leaves?" },
    { 3, READ, 0, "49", "0x10" },
    { 15, READ, 0, "54", "0x80" },
    { 16, READ, 0, "54", "0x80" },
    { 19, READ, 0, "56", "0x78" },
    { 22, READ, 0, "57", "0x78" },
    { 43, READ, 0, "64", "0x80" },
    { 44, READ, 0, "64", "0x80" },
    { 3, 0x20, 0, "27, 49", "PLL off, Q = 4: 24.576 MHz / (128 * 4) = 48000 Hz" },
    { 102, 0x02, 0, "75", "CLKDIV_IN is MCLK, the crystal" },
    { 101, 0x01, 0, "75", "the codec's clock comes from CLKDIV, not from the PLL" },
    { 8, 0xc0, 0, "50", "BCLK and WCLK are outputs: master" },
    { 9, 0x30, 0, "22, 50", "I2S, 32 bits for each side: with 24 the bit clock would not be even" },
    { 0, 0x01, 0, "48", "page 1: the filter that takes away what is lower than 20 Hz. The one that is built in begins at 216 Hz" },
    { 65, 0x7f, 0, "29, 85", "left N0 = (32768 + D1) / 2 = 32725 = 0x7fd5" }, { 71, 0x7f, 0, "86", "right, the same" },
    { 66, 0xd5, 0, "85", "" }, { 72, 0xd5, 0, "86", "" },
    { 67, 0x80, 0, "29, 85", "N1 = -N0 = 0x802b" }, { 73, 0x80, 0, "86", "" },
    { 68, 0x2b, 0, "86", "" }, { 74, 0x2b, 0, "86", "" },
    { 69, 0x7f, 0, "29, 86", "D1 = 32768 * exp(-2 pi 20 Hz / 48000 Hz) = 32682 = 0x7faa" }, { 75, 0x7f, 0, "86", "" },
    { 70, 0xaa, 0, "86", "" }, { 76, 0xaa, 0, "87", "" },
    { 0, 0x00, 0, "48", "page 0" },
    { 107, 0xf0, 0, "77", "both sides take these numbers; the two ones have to stay" },
    { 12, 0x50, 0, "52", "the filter is on, left and right" },
    { 25, 0x80, 0, "41, 58", "MICBIAS 2.5 V: the microphones get their power" },
    { 15, 0x00, 0, "54", "left PGA 0 dB, not muted" },
    { 16, 0x00, 0, "54", "right" },
    { 19, 0x04, 0, "56", "LINE1LP (MIC1) alone, 0 dB, to the left ADC, which is on: now the clocks run" },
    { 22, 0x04, 0, "57", "LINE1RP (MIC2) to the right ADC" },
    { 15, 0x00, 5, "54", "still 0 dB, while the 10 uF before the microphone get charged through 20 kOhm: it must not clip" },
    { 16, 0x00, 0, "54", "right" },
    { 15, 0x38, 1100, "54", "PGA +28 dB: 94 dB SPL at a microphone of -32 dBV/Pa are -1 dB of full scale (0.707 V)" },
    { 16, 0x38, 0, "54", "right" },
};
static const struct row v2_off[] = {
    { 0, 0x00, 0, "48", "page 0" },
    { 1, 0x80, 0, "22, 48", "reset: ADCs and MICBIAS off, the clock pins are inputs again" },
};

template <int N> static bool as_the_table_says(const struct row (&table)[N], uint8_t address, bool print = false)
{
    const struct written *w;
    int n = board_written(&w), wide = address == 0x1a;         // the WM8960 has registers of 9 bits, and the 9th comes with the number
    for (int i = 0; i < N || i < n; i++) {
        const struct row *t = i < N ? &table[i] : NULL;
        int reg = i >= n ? -2 : wide ? w[i].byte[0] >> 1 : w[i].byte[0], bytes = i < n ? w[i].n : 0;
        int value = i >= n ? -2 : bytes == 1 ? READ : wide ? (w[i].byte[0] & 1) << 8 | w[i].byte[1] : w[i].byte[1];
        if (t && i < n && w[i].address == address && reg == t->reg && value == t->value && bytes == (value == READ ? 1 : 2) && w[i].us >= t->ms * 1000) {
            if (print) printf("        %3d = %s%03x  p. %-7s %s\n", reg, value == READ ? "?" : "0x", value == READ ? 0 : value, t->page, t->why);
            continue;
        }
        if (t) printf("        row %d: register %d = %x, at least %u ms later (page %s: %s)\n", i, t->reg, t->value, t->ms, t->page, t->why);
        else printf("        row %d: nothing more\n", i);
        if (i < n) printf("        but it was: address %02x register %d = %x, %u us later, %d bytes\n", w[i].address, reg, value, (unsigned)w[i].us, bytes);
        else printf("        but nothing came\n");
        return false;
    }
    return true;
}

// ---- who listens. The codec sends numbers that show at once which frame they belong to

static struct { uint64_t frames, next, lost, wrong, twice; bool begun; } ear;

static void expected(uint64_t frame, int16_t to[2])
{
    int32_t s[2];
    board_sample(frame, s);
    for (int side = 0; side < 2; side++) {
        double x = (double)s[side] / 256, r = x - (int64_t)x;  // to the nearest, a half goes up
        long n = (long)(r >= 0.5 || (r < 0 && r >= -0.5) ? (r >= 0.5 ? (int64_t)x + 1 : (int64_t)x) : r < -0.5 ? (int64_t)x - 1 : (int64_t)x);
        to[side] = (int16_t)(n > 32767 ? 32767 : n);
    }
}

static bool same(uint64_t frame, const int16_t (*from)[2], unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        int16_t e[2];
        expected(frame + i, e);
        if (e[0] != from[i][0] || e[1] != from[i][1]) return false;
    }
    return true;
}

static void listener(const int16_t (*from)[2], unsigned n)
{
    if (!ear.begun || !same(ear.next, from, n)) {              // the first, or something is missing: where are we?
        uint64_t newest = board_frame(), at = newest;
        while (at && newest - at < 8000 && !same(at, from, n)) at--;
        if (!same(at, from, n)) { ear.wrong++; return; }
        if (ear.begun && at < ear.next) { ear.twice++; return; }
        if (ear.begun) ear.lost += at - ear.next;
        ear.begun = true, ear.next = at;
    }
    ear.next += n;
    ear.frames += n;
}

static bool heard_for(unsigned ms)                             // everything, in the right order, without a gap?
{
    uint64_t n = ear.frames, begin = board_ns();
    let_others(ms);
    double rate = (double)(ear.frames - n) * 1e9 / (double)(board_ns() - begin);
    return !ear.lost && !ear.wrong && !ear.twice && fabs(rate - 48000) < 48000. * 12 / ms;     // chunks of 5.3 ms come before or after the end
}

static void forget_everything(void)                            // the Pi starts again: hat.cpp is new, the HAT is not
{
    board_restart();
    version = NULL, bus = NULL, microphones = NULL, receiver = NULL, turn::busy = false, frames = came = 0;
    ear = {};
}

static void begin(enum plug hat) { board_on(hat); forget_everything(); }

// Everything of the Pi that is not wanted for the I2C bus is as it was
static bool untouched(void)
{
    for (int pin = 0; pin < 54; pin++) if (board_pins(pin) || (pin < 28 && board_pull(pin) != (pin < 9 ? 1 : 2))) return false;
    return !board_dma() && !board_light_bytes();
}

static double milliseconds(uint64_t since) { return (double)(board_ns() - since) / 1e6; }

// ---- the tests

static const enum plug both[] = { V1, V2 };
static const char *const called[] = { "nothing", "V1", "V2", "an accelerometer", "a WM8731", "a chip that can be read at 0x1a",
    "a chip without a clock at 0x1a", "0xff at 0x18" };

static void nothing_there(void)
{
    begin(NOTHING);
    char name[100] = "";
    uint64_t t = board_ns();
    int objects = board_objects();
    check(!hat_find(name, sizeof name) && strstr(name, "nobody"), "without a HAT: \"%s\", after %.2f ms", name, milliseconds(t));
    check(milliseconds(t) < 1 && untouched() && board_objects() == objects, "and nothing of the Pi has changed");
    uint32_t red[3] = { 0xff0000, 0xff0000, 0xff0000 };
    hat_lights(red);
    t = board_ns();
    check(!hat_listen(listener) && milliseconds(t) < 2 && untouched(), "no light, no sound: %.2f ms", milliseconds(t));
    board.button = true;
    bool pressed = false;
    for (int i = 0; i < 9; i++, let_others(20)) pressed |= hat_button();
    check(!pressed, "and nobody presses a button that is not there");
    hat_stop();
}

static void tables(void)
{
    for (enum plug hat : both) {
        begin(hat);
        char name[100] = "";
        uint64_t t = board_ns();
        bool found = hat_find(name, sizeof name);
        check(found && strstr(name, hat == V1 ? "V1 (WM8960)" : "V2.0 (TLV320AIC3104)"), "%s is found, as \"%s\", in %.0f ms", called[hat], name, milliseconds(t));
        check(hat == V1 || board_sound().rate == 0, "%s: finding it does not switch it on", called[hat]);
        board_forget();
        t = board_ns();
        bool listens = hat_listen(listener);
        check(listens, "%s listens, after %.0f ms", called[hat], milliseconds(t));
        bool print = getenv("TABLE");
        check(hat == V1 ? as_the_table_says(v1_on, 0x1a, print) : as_the_table_says(v2_on, 0x18, print),
            "%s: every value in every register, in the right order", called[hat]);
        struct path s = board_sound();
        check(s.master && s.rate == 48000 && s.i2s && s.slot == 32 && s.bits >= 24 && !s.trouble,
            "%s: that makes %u frames a second, I2S, %u bits in %u clocks, by the codec%s%s", called[hat], s.rate, s.bits, s.slot,
            s.trouble ? ", but: " : "", s.trouble ? s.trouble : "");
        check(s.gain[0] == (hat == V1 ? 4100 : 2800) && s.gain[1] == s.gain[0], "%s: %.2f and %.2f dB for the two microphones",
            called[hat], s.gain[0] / 100., s.gain[1] / 100.);
        check(s.outputs_off && s.highpass > 1 && s.highpass < 25, "%s: all outputs are off, and what is lower than %.1f Hz goes away", called[hat], s.highpass);
        check(heard_for(1000), "%s: a second later every frame has come, bit for bit, left and right (%llu, lost %llu, wrong %llu)",
            called[hat], (unsigned long long)ear.frames, (unsigned long long)ear.lost, (unsigned long long)ear.wrong);
        board_forget();
        t = board_ns();
        uint64_t n = ear.frames;
        hat_stop();
        double took = milliseconds(t);
        let_others(100);
        check(ear.frames == n && !board_dma() && board_sound().rate == 0, "%s: hat_stop ends it at once, in %.2f ms, and gives everything back", called[hat], took);
        check(hat == V1 ? as_the_table_says(v1_off, 0x1a) : as_the_table_says(v2_off, 0x18), "%s: switched off in the right order", called[hat]);
        for (int i = 0; i < 3; i++) {
            ear = {};
            int objects = board_objects();
            listens = hat_listen(listener) && heard_for(100);
            hat_stop();
            listens = listens && board_objects() == objects && !board_dma();
        }
        check(listens, "%s: and again, three times, without losing memory", called[hat]);
        hat_listen(listener);
        ear = {};
        check(hat_listen(listener) && heard_for(100), "%s: hat_listen while it listens begins again", called[hat]);
        hat_stop(), hat_stop();
    }
}

static void volumes(void)
{
    for (enum plug hat : both) {
        begin(hat);
        hat_find(NULL, 0);
        start(version->address);
        int from = hat == V1 ? -17 : 0, to = hat == V1 ? 30 : 59, fixed = hat == V1 ? 29 : 0, good = 0;
        double worst = 0;
        for (int db = from; db <= to; db++) {
            bool set = gain(db);
            const struct path s = board_sound();
            double off = fabs(s.gain[0] / 100. - fixed - db);
            if (off > worst) worst = off;
            good += set && s.gain[0] == s.gain[1];
        }
        board_forget();
        const struct written *w;
        bool refused = !gain(from - 1) && !gain(to + 1) && !board_written(&w);
        check(good == to - from + 1 && worst <= (hat == V1 ? 0.376 : 0) && refused,
            "%s: each gain from %d to %d dB, at most %.2f dB beside it, and no other", called[hat], from, to, worst);
        CSoundController *codec = microphones->GetController();
        auto mute = [&](int on) { return codec->SetControl(CSoundController::ControlMute, CSoundController::JackMicrophone, CSoundController::ChannelAll, on); };
        bool quiet = mute(1) && board_sound().gain[0] == -10000, loud = mute(0) && board_sound().gain[1] >= to * 100;
        check(quiet && loud, "%s: silent, and as loud as before", called[hat]);
        stop();
    }
}

static unsigned pieces, words_wrong;
static uint64_t piece_at;
static void by_itself(void)                                    // the class of Circle without hat.cpp, and without an address
{
    struct Any : public CI2SSoundBaseDevice {
        Any(CI2CMaster *bus) : CI2SSoundBaseDevice(CInterruptSystem::Get(), RATE, 512, true, bus, 0, DeviceModeRXOnly) { }
        void PutChunk(const u32 *from, unsigned n) override
        {
            if (!pieces++) for (piece_at = board_frame(); piece_at && !right(from, 0); piece_at--) { }
            for (unsigned i = 0; i < n; i += 2, piece_at++) words_wrong += !right(from + i, 0);
        }
        static bool right(const u32 *from, unsigned i)
        {
            int32_t s[2];
            board_sample(piece_at + i, s);
            return s[0] == (int32_t)from[0] && s[1] == (int32_t)from[1];
        }
    };
    for (enum plug hat : both) {
        begin(hat);
        CI2CMaster any(1);
        any.Initialize();
        Any *device = new Any(&any);
        pieces = words_wrong = 0;
        bool good = device->Start();
        let_others(100);
        good = good && pieces >= 17 && pieces <= 19 && device->IsActive();
        device->Cancel();                                      // the old way to stop: at the end of a piece
        let_others(20);
        unsigned n = pieces;
        good = good && !device->IsActive();
        let_others(50);
        check(good && pieces == n && !words_wrong,
            "%s: Circle finds it without being told the address, all 24 bits are right from the first piece on, and Cancel works, too (%u wrong)",
            called[hat], words_wrong);
        delete device;
        check(!board_dma(), "%s: nothing is left", called[hat]);
    }
    begin(ACCELEROMETER);
    CI2CMaster any(1);
    any.Initialize();
    Any *device = new Any(&any);
    device->Start(), device->Stop();                           // it cannot know that nobody is there: some sound chips have no I2C
    delete device;
    const struct written *w;
    int n = board_written(&w), values = 0;
    for (int i = 0; i < n; i++) values += w[i].n > 1;
    check(!values, "and it writes nothing into an accelerometer");
}

static void strangers(void)
{
    for (enum plug hat : { ACCELEROMETER, WM8731, READABLE_1A, SILENT_1A, DEAF_18 }) {
        begin(hat);
        char name[100] = "";
        uint64_t t = board_ns();
        int objects = board_objects();
        bool found = hat_find(name, sizeof name);
        double took = milliseconds(t);
        const struct written *w;
        int n = board_written(&w), values = 0;
        for (int i = 0; i < n; i++) values += w[i].n > 1;
        check(!found && strstr(name, "something else") && took < 2000, "%s: \"%s\" (%.0f ms)", called[hat], name, took);
        if (hat == WM8731 || hat == SILENT_1A)                 // these cannot be told from a WM8960 without trying, but then they get left alone
            check(n && w[n - 1].byte[1] == 0 && w[n - 1].byte[0] == 25 << 1, "%s: %d registers were tried, and switched off again", called[hat], values);
        else check(!values, "%s: nothing was written into it", called[hat]);
        check(untouched() && board_objects() == objects && !hat_listen(listener) && untouched(), "%s: everything else as before", called[hat]);
    }
}

static void clocks_begin(void)
{
    for (enum plug hat : both) for (unsigned ms : { 0, 1, 5, 20, 60, 150 }) {
        begin(hat);
        board.begins = ms * 1000000ull;
        check(hat_find(NULL, 0) && hat_listen(listener) && heard_for(50), "%s: its clocks begin after %u ms, with half a frame: left is left", called[hat], ms);
        hat_stop();
    }
}

static void other_crystal(void)                                // the right chip, but these numbers would make the wrong pitch
{
    begin(V1);
    board.crystal = 12288000;
    char name[100] = "";
    uint64_t t = board_ns();
    bool found = hat_find(name, sizeof name);
    double took = milliseconds(t);
    check(!found && strstr(name, "24 MHz") && took < 5000 && !board_dma() && !hat_listen(listener),
        "a WM8960 with another crystal: \"%s\" (%.0f ms)", name, took);
    begin(V2);
    board.crystal = 12.288e6;
    check(hat_find(NULL, 0) && !hat_listen(listener) && !ear.frames && !board_dma(),
        "V2 with another crystal: it is found, but does not start. Silence is better than everything an octave too high");
}

static void restarts(void)
{
    for (enum plug hat : both) {
        begin(hat);
        bool good = hat_find(NULL, 0) && hat_listen(listener) && heard_for(50);
        uint32_t white[3] = { 0xffffff, 0xffffff, 0xffffff }, seen[3];
        int bright[3];
        hat_lights(white);
        board_time(1000000);
        forget_everything();
        good = good && hat_find(NULL, 0);
        let_others(1);
        good = good && board_lights(seen, bright) && !seen[0] && !seen[1] && !seen[2];
        check(good && hat_listen(listener) && heard_for(100),
            "%s: the Pi starts again while the codec runs and the lights shine: found, silent, dark, then it listens", called[hat]);
        hat_stop();
    }
    begin(V2);
    bus = NULL;
    open_bus();
    const uint8_t page[] = { 0, 1 };
    bus->Write(0x18, page, 2);
    forget_everything();
    check(hat_find(NULL, 0) && hat_listen(listener) && heard_for(100), "V2: the Pi started again while the other page of registers was open");
    hat_stop();
}

static unsigned storms = 8, first_storm;                       // from 40 on it tries every place, which takes a minute
static unsigned few(unsigned step) { return storms < 40 ? step : 1; }

// One thing goes wrong at a time, in each place where it can. Whatever happens: it ends, and when the fault is gone, everything works
static void one_by_one(enum plug hat, const char *what, bool lasts, void (*fault)(int))
{
    begin(hat);
    hat_find(NULL, 0);
    hat_listen(listener);
    const struct written *w;
    int transfers = board_written(&w) + 10, tried = 0, good = 0, heard = 0;
    hat_stop();
    double longest = 0;
    for (int n = 0; n < transfers; n += (int)few(7), tried++) {
        begin(hat);
        fault(n);
        uint64_t t = board_ns();
        bool listens = hat_find(NULL, 0) && hat_listen(listener);
        if (milliseconds(t) > longest) longest = milliseconds(t);
        heard += listens;
        if (listens && !heard_for(50)) continue;               // it says that it works, but it does not
        board.refuse = board.hang = -1;
        if (board.clock_down) board.clock_down = false;
        ear = {};
        bool again = hat_find(NULL, 0) && hat_listen(listener) && heard_for(50) && board_sound().gain[0] == (hat == V1 ? 4100 : 2800);
        hat_stop();
        good += again && !board_dma();
        if (!again) printf("        after transfer %d\n", n);
    }
    check(good == tried && (lasts || heard == tried) && longest < 6000, "%s: %s, at %d of %d places: %d times it still listens, afterwards always; at most %.1f s",
        called[hat], what, tried, transfers, heard, longest / 1000);
}

static void bad_bus(void)
{
    for (enum plug hat : both) {
        one_by_one(hat, "one transfer is not acknowledged", false, [](int n) { board.refuse = n; });
        one_by_one(hat, "a chip holds the clock of the bus down from then on", true, [](int n) { board.hang = n; });
        begin(hat);
        board.data_down = true;
        check(hat_find(NULL, 0) && hat_listen(listener) && heard_for(50), "%s: the data line is held down until its chip gets 9 clocks", called[hat]);
        hat_stop();
    }
    begin(V2);
    board.clock_down = true;
    char name[100];
    uint64_t t = board_ns();
    check(!hat_find(name, sizeof name) && milliseconds(t) < 300 && !board_dma(), "the clock is held down for ever: \"%s\", after %.0f ms", name, milliseconds(t));
    begin(NOTHING);
    board.data_down = true;
    t = board_ns();
    check(!hat_find(name, sizeof name) && milliseconds(t) < 100, "the data line is held down, and then nobody is there: \"%s\"", name);
}

static void silence(void)                                      // in the middle
{
    for (enum plug hat : both) {
        begin(hat);
        bool good = hat_find(NULL, 0) && hat_listen(listener) && heard_for(50);
        board.stops = true;
        board_look();
        let_others(10);
        uint64_t n = ear.frames, t = board_ns();
        let_others(500);
        good = good && ear.frames == n;
        hat_stop();
        double off = milliseconds(t) - 500;
        t = board_ns();
        bool listens = hat_listen(listener);
        check(good && !listens && off < 5 && milliseconds(t) < 2000 && !board_dma(),
            "%s: its clock stops: no frames, hat_stop takes %.1f ms, and hat_listen says no after %.0f ms",
            called[hat], off, milliseconds(t));
        board.stops = false;
        ear = {};
        check(hat_listen(listener) && heard_for(100), "%s: its clock runs again, and so does the sound", called[hat]);

        board_plug(NOTHING);
        n = ear.frames;
        let_others(100);
        good = ear.frames == n;
        hat_stop();
        t = board_ns();
        check(good && !hat_listen(listener) && milliseconds(t) < 50, "%s: somebody pulls the HAT off while it listens: hat_listen says no after %.1f ms",
            called[hat], milliseconds(t));
        board_plug(hat);
        ear = {};
        check(hat_listen(listener) && heard_for(100), "%s: and puts it on again", called[hat]);
        hat_stop();
    }
}

static void interrupts_late(void)
{
    for (unsigned ms : { 3, 10, 25, 36 }) {
        begin(V2);
        bool good = hat_find(NULL, 0) && hat_listen(listener);
        good = good && heard_for(100);
        board.late = ms * 1000000ull;
        let_others(300);
        board.late = 0;
        let_others(100);
        check(good && !ear.lost && !ear.wrong && ear.frames > 400 * 48 - 1000, "interrupts come %u ms late for a while: nothing is lost", ms);
        hat_stop();
    }
    for (unsigned ms : { 45, 70, 200 }) {
        begin(V1);
        bool good = hat_find(NULL, 0) && hat_listen(listener);
        board.late = ms * 1000000ull;
        let_others(400);
        board.late = 0;
        let_others(50);
        uint64_t wrong = ear.wrong;
        let_others(200);
        check(good && ear.lost && wrong <= 2 && ear.wrong == wrong,
            "%u ms late, more than the buffers hold: %llu frames are missing, and afterwards everything is right again (%llu pieces were torn)",
            ms, (unsigned long long)ear.lost, (unsigned long long)wrong);
        hat_stop();
    }
    begin(V1);
    board.write_time = 5000;                                   // the last word of a piece gets to the memory late, its interrupt too
    bool good = hat_find(NULL, 0) && hat_listen(listener);
    for (int i = 0; i < 100; i++) {
        board.late = 5325000 + i * 100;                        // the handler of one piece comes just when the next one is finished
        let_others(20);
    }
    board.late = 0;
    check(good && heard_for(100), "the memory is slow, and the handler comes just then: no old sample, nothing twice (lost %llu, wrong %llu)",
        (unsigned long long)ear.lost, (unsigned long long)ear.wrong);
    hat_stop();
}

static void stops_meanwhile(void)                              // while hat_listen waits
{
    int good = 0, tried = 0;
    static unsigned at;
    for (enum plug hat : both) for (at = 0; at < 1600; at += 40 * few(5), tried++) {
        begin(hat);
        bool found = hat_find(NULL, 0);
        board_task([] { let_others(at); board.stops = true; board_look(); });
        uint64_t t = board_ns();
        bool listens = hat_listen(listener);
        double ms = milliseconds(t);
        uint64_t n = ear.frames;
        while (board_task_runs()) let_others(100);
        hat_stop();
        board.stops = false;
        ear = {};
        bool again = hat_listen(listener) && heard_for(50);
        hat_stop();
        if (found && ms < 4000 && (listens ? at > 1000 : !n) && again && !board_dma()) good++;
        else printf("        %s after %u ms\n", called[hat], at);
    }
    check(good == tried, "the clock stops at %d different moments while hat_listen waits: it says no, nothing hangs, and later it works", tried);
}

static void deaf_meanwhile(void)                               // all writes look good then, but the codec does not get them
{
    int good = 0, tried = 0;
    static unsigned at;
    for (enum plug hat : both) for (at = 0; at < 1600; at += 40 * few(5), tried++) {
        begin(hat);
        bool found = hat_find(NULL, 0);
        board_task([] { let_others(at); board.data_down = true; });
        bool listens = hat_listen(listener);
        int gain = board_sound().gain[0];
        while (board_task_runs()) let_others(100);
        if (found && listens && gain == (hat == V1 ? 4100 : 2800) && heard_for(50)) good++;
        else printf("        %s after %u ms: %d, %.2f dB\n", called[hat], at, listens, gain / 100.);
        hat_stop();
    }
    check(good == tried, "the data line goes down at %d different moments while hat_listen waits: it listens all the same, with the right gain", tried);
}

static void spurious(void)                                     // some DMA channels have one interrupt together
{
    begin(V2);
    bool good = hat_find(NULL, 0) && hat_listen(listener);
    for (int i = 0; i < 1000; i++) board_interrupt(), board_time(77777);
    for (int before = 0; before < 2000; before += 50) {        // and just when a buffer gets full
        board_time(board_piece() + 5333333 - (unsigned)before - board_ns());
        board_interrupt();
        board_time(1000000);
    }
    good = good && heard_for(100);
    check(good, "a thousand interrupts of another DMA channel at the same line change nothing, at any moment (%llu frames, lost %llu, wrong %llu)",
        (unsigned long long)ear.frames, (unsigned long long)ear.lost, (unsigned long long)ear.wrong);
    hat_stop();
}

// Anything at any time, again and again. Whatever comes through is right, nothing hangs, and in the end it works
static uint64_t dice = 1;
static unsigned roll(unsigned n) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (unsigned)(dice >> 20) % n; }

static enum plug under;                                        // what is plugged in
static void weather(void)
{
    for (int i = 0; i < 60; i++) {
        switch (roll(26)) {
        case 0: board.refuse = (int)roll(20); break;
        case 1: board.hang = (int)roll(20); break;
        case 2: board.data_down = true; break;
        case 3: board.clock_down = !board.clock_down; break;
        case 4: board.stops = !board.stops, board_look(); break;
        case 5: board.late = roll(3) ? roll(37000000) : roll(200000000); break;
        case 6: board.write_time = roll(5000); break;
        case 7: board.stall = 1 + roll(100); break;
        case 8: board.interrupt_at = board_accesses() + roll(2000), board.interrupt_for = 1 + roll(3000000); break;
        case 9: board_interrupt(); break;
        case 10: board_plug(NOTHING), let_others(1 + roll(300)), board_plug(under); break;
        case 11: board.spi_stops = !board.spi_stops; break;
        case 12: board.button = !board.button; break;
        default:
            board.refuse = board.hang = -1, board.late = 0, board.clock_down = board.stops = false;
            board_look();
        }
        let_others(1 + roll(roll(3) ? 60 : 1500));
    }
    board.refuse = board.hang = -1, board.late = board.write_time = board.stall = 0;
    board.clock_down = board.stops = board.spi_stops = board.button = false;                  // the data line stays as it is: the driver can free it
    board_look();
}

static void storm(void)
{
    unsigned good = 0;
    uint64_t heard = 0;
    for (unsigned i = first_storm; i < first_storm + storms; i++) {
        enum plug hat = i % 8 == 7 ? NOTHING : i % 2 ? V2 : V1;
        begin(under = hat);
        dice = 0x9e3779b97f4a7c15 * (i + 1);
        int objects = board_objects();
        if (roll(4)) hat_find(NULL, 0);
        board_task(weather);
        while (board_task_runs()) {
            uint32_t colours[3] = { roll(1 << 24), roll(1 << 24), roll(1 << 24) };
            uint64_t n = ear.frames;
            switch (roll(12)) {
            case 0: hat_find(NULL, 0); break;
            case 1: hat_stop(); break;
            case 2: case 3: hat_listen(listener); break;
            case 4: case 5: hat_lights(colours); break;
            case 6: hat_button(); break;
            default:                                           // as the kernel does it: if nothing comes any more, begin again
                let_others(200);
                if (ear.frames == n) hat_listen(listener);
            }
            let_others(1 + roll(roll(3) ? 20 : 500));
        }
        let_others(250);
        heard += ear.frames;
        bool right = !ear.wrong && !ear.twice, works;
        hat_stop();
        ear = {};
        works = hat == NOTHING ? !hat_listen(listener) :
            hat_find(NULL, 0) && hat_listen(listener) && heard_for(100) && board_sound().gain[0] == (hat == V1 ? 4100 : 2800);
        hat_stop();
        bool clean = !board_dma() && !board_failures && board_objects() - objects <= (bus ? 1 : 0);
        good += right && works && clean;
        if (!right || !works || !clean) printf("        storm %u, %s: right %d, works %d, clean %d\n", i, called[hat], right, works, clean);
        if (board_failures) break;
    }
    check(good == storms, "%u storms of 60 random faults while the functions get called at random: what came was right (%.0f s of sound), and in the end it works",
        storms, (double)heard / 48000);
}

static void overrun(void)
{
    begin(V1);
    bool good = hat_find(NULL, 0) && hat_listen(listener) && heard_for(100);
    board.stall = 77;                                          // the DMA controller gets no turn: the queue of the sound block runs over
    let_others(20);
    uint64_t n = ear.frames;
    let_others(200);
    check(good && ear.frames == n && !ear.wrong, "the sound block lost something: left and right could be swapped, so nothing comes any more");
    ear = {};
    check(hat_listen(listener) && heard_for(100), "and after hat_listen it is all right again");
    hat_stop();
}

static void another_interrupt(enum plug hat, uint64_t length)
{
    begin(hat);
    uint64_t from = board_accesses();
    hat_find(NULL, 0);
    hat_listen(listener);
    uint64_t accesses = board_accesses() - from, tried = 0, good = 0, step = accesses / 400 * few(8) + 1;
    hat_stop();
    for (uint64_t at = 0; at < accesses; at += step, tried++) {
        begin(hat);
        board.interrupt_at = board_accesses() + at, board.interrupt_for = length;
        bool listens = hat_find(NULL, 0) && hat_listen(listener) && heard_for(30) && board_sound().gain[1] == (hat == V1 ? 4100 : 2800) && !board_sound().trouble;
        hat_stop();
        good += listens && !board_dma();
        if (!listens) printf("        at access %llu of %llu\n", (unsigned long long)at, (unsigned long long)accesses);
    }
    check(good == tried, "%s: another interrupt takes %.1f ms, at %llu different moments: it never matters",
        called[hat], (double)length / 1e6, (unsigned long long)tried);
}

static void repeated_start(void)                               // the second half of the transfer has to be asked for before the first one ends
{
    begin(V2);
    CI2CMaster any(1);
    any.Initialize();
    const uint8_t at = 17;
    uint8_t value;
    uint64_t from = board_accesses(), tried = 0, good = 0;
    any.WriteReadRepeatedStart(0x18, &at, 1, &value, 1);
    uint64_t accesses = board_accesses() - from;
    for (bool frozen : { false, true }) for (uint64_t length : { 20000, 90000, 200000, 300000, 2000000 }) for (uint64_t i = 0; i < accesses; i++, tried++) {
        board.interrupt_at = board_accesses() + i, board.interrupt_for = length, board.frozen = frozen;
        value = 0;
        good += any.WriteReadRepeatedStart(0x18, &at, 1, &value, 1) == 1 && value == 0xff;
        board.interrupt_for = 0;
    }
    check(good == tried, "a register is read %llu times, with another interrupt or a standstill at each place: %llu times right",
        (unsigned long long)tried, (unsigned long long)good);
}

static void other_speed(void)
{
    for (enum plug hat : both) for (double mhz : { 150, 200, 250, 550, 1000 }) {
        begin(hat);
        board.core = mhz * 1e6;
        uint32_t colours[3] = { 0x112233, 0xabcdef, 0xfedcba }, seen[3];
        int bright[3];
        bool good = hat_find(NULL, 0) && hat_listen(listener) && heard_for(50);
        hat_lights(colours);
        board_time(2000000);
        check(good && board_lights(seen, bright) && !memcmp(seen, colours, sizeof seen),
            "%s: the clock of I2C and SPI runs at %.0f MHz, not at 500 MHz as the firmware says: it works", called[hat], mhz);
        hat_stop();
    }
}

static void two_tasks(void)
{
    begin(V2);
    hat_find(NULL, 0);
    static bool done;
    done = false;
    board_task([] { let_others(300); hat_stop(); done = true; });              // in the middle of hat_listen
    bool listens = hat_listen(listener);
    let_others(100);
    uint64_t n = ear.frames;
    let_others(100);
    check(listens && done && ear.frames == n && !board_dma(), "another task says hat_stop while hat_listen still waits: it gets its turn after that");
}

static void button(void)
{
    begin(V1);
    hat_find(NULL, 0);
    check(!hat_button(), "the button is not pressed");
    int changes = 0;
    bool was = false;
    uint64_t t = board_ns(), seen = 0;
    static const unsigned bounces[] = { 0, 1, 2, 4, 5, 7, 8 };                 // ms: down, up, down, up...
    for (int i = 0; i < 200; i++) {
        double ms = milliseconds(t);
        board.button = false;
        for (unsigned b : bounces) if (ms >= b) board.button = !board.button;
        if (ms > 100) board.button = false;
        for (unsigned b : bounces) if (ms >= 100 + b) board.button = !board.button;
        if (ms > 109) board.button = false;
        bool is = hat_button();
        if (is != was) { changes++; if (is) seen = board_ns(); }
        was = is;
        let_others(1);
    }
    check(changes == 2 && !was, "it is pressed once, and bounces: one change to pressed after %.0f ms, one back (%d changes)", (double)(seen - t) / 1e6, changes);
    board.button = true;
    let_others(50), hat_button(), let_others(50);
    bool slow = hat_button();
    uint64_t a = board_accesses();
    hat_button();
    check(slow && board_accesses() - a == 1, "with a look every 50 ms it is seen at the second one. A look costs one register");
}

static void lights(void)
{
    begin(V2);
    hat_find(NULL, 0);
    let_others(1);
    uint32_t seen[3];
    int bright[3];
    check(board_lights(seen, bright) && !seen[0] && !seen[1] && !seen[2], "the lights are dark after the HAT was found");
    const uint32_t colours[3] = { 0xff0102, 0x03fe04, 0x0506fd };
    uint64_t t = board_ns(), a = board_accesses();
    hat_lights(colours);
    double us = (double)(board_ns() - t) / 1000;
    a = board_accesses() - a;
    board_time(1000000);
    check(board_lights(seen, bright) && !memcmp(seen, colours, sizeof seen) && bright[0] == 31 && bright[1] == 31 && bright[2] == 31,
        "three colours arrive: %06x %06x %06x", seen[0], seen[1], seen[2]);
    check(a < 30, "that costs the processor %llu registers, %.1f us at 0.1 us each", (unsigned long long)a, us);
    unsigned bytes = board_light_bytes();
    const uint32_t other[3] = { 1, 0x200, 0x30000 };
    hat_lights(colours), hat_lights(other), hat_lights(colours), hat_lights(other);           // faster than the wire
    board_time(1000000);
    check(board_lights(seen, bright) && !memcmp(seen, other, sizeof seen) && board_light_bytes() - bytes == 4 * 21,
        "four times without a pause: all of it is sent, the last one stays");
    board.spi_stops = true;
    hat_lights(colours);
    t = board_ns();
    hat_lights(other);
    double ms = milliseconds(t);
    board.spi_stops = false;
    hat_lights(colours);
    board_time(1000000);
    check(ms < 1.1 && board_lights(seen, bright) && !memcmp(seen, colours, sizeof seen),
        "the SPI block sends nothing: it takes %.2f ms, and later it works again", ms);
}

int main(int argc, char **argv)                                // [NAME [STORMS [THE FIRST ONE]]]
{
    if (argc > 2) storms = (unsigned)atoi(argv[2]);
    if (argc > 3) first_storm = (unsigned)atoi(argv[3]);
    static const struct { const char *name; void (*run)(void); } all[] = {
        { "nothing", nothing_there }, { "tables", tables }, { "volumes", volumes }, { "itself", by_itself }, { "strangers", strangers },
        { "begins", clocks_begin }, { "crystal", other_crystal }, { "restarts", restarts }, { "bus", bad_bus }, { "silence", silence }, { "late", interrupts_late },
        { "overrun", overrun }, { "storm", storm }, { "meanwhile", stops_meanwhile }, { "deaf", deaf_meanwhile }, { "spurious", spurious },
        { "interrupt1", [] { another_interrupt(V1, 2000000); another_interrupt(V1, 300000); } },
        { "interrupt2", [] { another_interrupt(V2, 2000000); another_interrupt(V2, 300000); } },
        { "repeated", repeated_start }, { "speed", other_speed }, { "tasks", two_tasks }, { "button", button }, { "lights", lights },
    };
    enum { TESTS = sizeof all / sizeof *all };
    pid_t child[TESTS] = {};
    FILE *said[TESTS];
    for (int i = 0; i < TESTS; i++) {
        if (argc > 1 && *argv[1] && strcmp(argv[1], all[i].name)) continue;
        said[i] = tmpfile();
        fflush(stdout);
        child[i] = fork();                                     // each one with a new driver, all at the same time
        if (child[i]) continue;
        dup2(fileno(said[i]), 1), dup2(fileno(said[i]), 2);
        signal(SIGALRM, [](int) { puts("FAILED it hangs, here:"), fflush(stdout), __sanitizer_print_stack_trace(), _exit(1); });
        alarm(getenv("SECONDS_EACH") ? (unsigned)atoi(getenv("SECONDS_EACH")) : 600);
        all[i].run();
        check(!board_failures, "%s: the board has nothing to complain about", all[i].name);
        fflush(stdout);
        _exit(failed ? 1 : 0);
    }
    int bad = 0;
    for (int i = 0; i < TESTS; i++) {
        if (!child[i]) continue;
        int status;
        waitpid(child[i], &status, 0);
        rewind(said[i]);
        for (char line[1000]; fgets(line, sizeof line, said[i]); ) if (!strstr(line, "doesn't fully support makecontext")) fputs(line, stdout);
        if (status) printf("FAILED  %s\n", all[i].name), bad++;
    }
    puts(bad ? "some failed" : "all passed");
    return bad;
}
