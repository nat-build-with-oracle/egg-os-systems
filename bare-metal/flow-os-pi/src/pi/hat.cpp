// The ReSpeaker 2-Mics Pi HAT sits on the pins of the Pi: two microphones with a sound chip (the codec), a button and three lights. There
// are two versions with different codecs, and maybe another HAT sits there, or none: hat_find asks, before anything on the pins is touched.
//
// Both codecs have a crystal of their own and make the clocks of the sound from it. The Pi only listens: it cannot ask for a sample, and if
// the clocks stop, nothing comes any more. So nobody here waits for a sample without a limit.
#include "pi.h"
#include <circle/bcm2835.h>
#include <circle/gpiopin.h>
#include <circle/i2cmaster.h>
#include <circle/memio.h>
#include <circle/sound/i2ssoundbasedevice.h>
#include <circle/sound/tlv320aic3104soundcontroller.h>
#include <circle/sound/wm8960soundcontroller.h>
#include <circle/timer.h>
#include <math.h>

#define RATE 48000                                             // Hz
#define CHUNK 256                                              // frames for each interrupt: every 5.3 ms
#define CHUNK_OUT 1024                                         // the same for what goes out: every 21 ms, and as late it may be
#define LOUD 0                                                 // dB, for the loudspeaker. The limit is another one, and fixed when it is built: LINE_OUT_STEPS, patches/90-hat-speaks.patch

enum { I2C_DATA = 2, I2C_CLOCK = 3, LIGHT_DATA = 10, LIGHT_CLOCK = 11, BUTTON = 17 };  // the pins (GPIO). 18 to 20 are Circle's: the sound

// What the two versions need. The microphone of version 2 is 10 dB louder than that of version 1, its codec is full 3 dB earlier, and it
// has no fixed gain of 29 dB before the converter: so both reach full scale at the same loudness, 95 dB. For version 1 this is what Seeed
// takes.
//
// The microphones come through a capacitor (10 uF), which has to be charged first through the input of the codec, or the first second is a
// deep thump. The WM8960 is quickest with its highest gain (3 kOhm), the other one with its lowest: it does not clip then (20 kOhm).
static const struct version {
    const char *name;
    uint8_t address;
    int charge, gain;                                          // in dB
    unsigned charging, settling;                               // in ms
} versions[] = {
    { "ReSpeaker 2-Mics Pi HAT V1 (WM8960)", CWM8960SoundController::DefaultI2CAddress, 30, 12, 800, 300 },
    { "ReSpeaker 2-Mics Pi HAT V2.0 (TLV320AIC3104)", CTLV320AIC3104SoundController::DefaultI2CAddress, 0, 28, 1200, 100 },
};

static const struct version *version;                          // that was found

// The functions for tasks sleep in between, and another task could come in
struct turn {
    turn(void) { while (busy) let_others(5); busy = true; }
    ~turn(void) { busy = false; }
    static bool busy;
};
bool turn::busy;

// ---- the I2C bus

static CI2CMaster *bus;
static bool stuck;                                             // its clock line: no transfer ends

static bool answers(uint8_t address)
{
    int result = bus->Write(address, NULL, 0);
    stuck = result == -I2C_MASTER_TIMEOUT;
    return result >= 0;
}

static void open_bus(void)
{
    delete bus;                                                // the pins are inputs then, as before
    bus = new CI2CMaster(1);
    bus->Initialize();
}

// A chip that was sending when the Pi started again, or gave up, still waits for the clocks of the rest of its byte, and may hold the data
// line down until it gets them. Then every address seems to answer, also one that no chip may have, and nobody hears what gets written.
static bool everybody_answers(void) { return answers(0x7f); }

static void free_bus(void)                                     // high: both sides let the line go, and the resistors of the Pi pull it up
{
    delete bus;
    bus = NULL;
    CGPIOPin data(I2C_DATA, GPIOModeInput), clock(I2C_CLOCK, GPIOModeInput);
    auto set = [](CGPIOPin &pin, bool high) { pin.SetMode(high ? GPIOModeInput : GPIOModeOutput); CTimer::SimpleusDelay(5); };
    for (int i = 0; i < 9; i++) set(clock, false), set(clock, true);
    set(clock, false), set(data, false), set(clock, true), set(data, true);    // the end of a transfer, for everybody
    open_bus();
}

// ---- the sound

static hat_put *volatile receiver;
static CSpinLock lock;
static uint64_t frames, came;                                  // how many since the start, and when the last ones came, in us

static hat_get *speaker;                                       // hat_speaks(). NULL: nothing goes to the HAT, and its outputs stay off
static volatile bool unmuted;

class Microphones : public CI2SSoundBaseDevice
{
public:
    Microphones(uint8_t address, bool out) :
        CI2SSoundBaseDevice(CInterruptSystem::Get(), RATE, CHUNK * 2, true, bus, address, out ? DeviceModeTXRX : DeviceModeRXOnly, 2, CHUNK_OUT * 2), speaks(out) { }
    const bool speaks;

    // Nothing says whether the first word goes out left or right. So both sides get the same. The codec plays the left one
    unsigned GetChunk(u32 *to, unsigned words) override
    {
        const unsigned n = words / 2;
        speaker(some, n);
        for (unsigned i = 0; i < n; i++) to[2 * i] = to[2 * i + 1] = unmuted ? (u32)((int32_t)some[i] * 256) : 0;
        return words;                                          // always: without it the codec would get the last ones again and again
    }

    void PutChunk(const u32 *from, unsigned words) override    // 24 bits with sign, left and right in turns
    {
        if (IsOverrun()) return;                               // left and right may have changed places: better silence, that gets noticed
        int16_t to[CHUNK][2];
        unsigned n = words / 2;
        for (unsigned i = 0; i < n; i++) for (int side = 0; side < 2; side++) {
            int32_t sample = ((int32_t)from[2 * i + side] + 128) >> 8;
            to[i][side] = (int16_t)(sample > INT16_MAX ? INT16_MAX : sample);
        }
        {
            alone me(lock);
            frames += n;
            came = clock_us();
        }
        if (hat_put *put = receiver) put(to, n);
    }

private:
    int16_t some[CHUNK_OUT];
};

static Microphones *microphones;

static uint64_t so_far(uint64_t *us) { alone me(lock); *us = came; return frames; }

static bool gain(int db)
{
    CSoundController *codec = microphones->GetController();
    return codec &&
        codec->SetControl(CSoundController::ControlVolume, CSoundController::JackMicrophone, CSoundController::ChannelAll, db) &&
        !everybody_answers();
}

static bool mute(bool on)                                      // the codec goes there in small steps, in 3 ms
{
    CSoundController *codec = microphones && microphones->speaks ? microphones->GetController() : NULL;
    if (on) unmuted = false;
    if (!codec) return false;
    const bool good = codec->SetControl(CSoundController::ControlMute, CSoundController::JackLineOut, CSoundController::ChannelAll, on);
    let_others(5);
    if (!on) unmuted = good;
    return good;
}

static void stop(void)
{
    receiver = NULL;
    if (!microphones) return;
    mute(true);                                                // before its samples stop
    microphones->Stop();                                       // no interrupt of it from here on
    delete microphones;                                        // this also switches the codec off
    microphones = NULL;
}

static bool frames_come(void)
{
    frames = 0;                                                // nobody else is there who counts
    uint64_t us;
    if (microphones->Start()) for (int i = 0; i < 200; i++, let_others(1)) if (so_far(&us)) return true;
    return false;
}

static bool start(uint8_t address)                             // the codec, and its clocks run
{
    if (everybody_answers()) free_bus();
    microphones = new Microphones(address, speaker && address == versions[1].address);
    if (frames_come() && (!microphones->speaks || microphones->GetController()->SetControl(CSoundController::ControlVolume, CSoundController::JackLineOut,
        CSoundController::ChannelAll, LOUD))) {
        static bool said;
        if (microphones->speaks && !said) said = true, say("hat: the loudspeaker gets %d mV at most", (int)(4000 * powf(10, -LINE_OUT_STEPS / 40.f)));
        return true;
    }
    stop();
    return false;
}

// Left and right come in turns, and nothing says which is which. If the clocks began while the Pi was listening already, half a frame may
// be missing: then the two have changed places, for ever. So when the clocks are steady, listen anew, from the beginning of a frame.
static bool in_step(void)
{
    microphones->Stop();                                       // the codec goes on
    return frames_come();
}

static bool right_rate(void)                                   // of the frames, which the codec makes from its crystal
{
    for (int i = 0; i < 50; i++) {                             // an interrupt can be late, on a busy emulated Pi again and again
        uint64_t from, to, n = so_far(&from);
        let_others(40);
        n = so_far(&to) - n;
        if (to > from && n * 1000000 / (to - from) > RATE * 9 / 10 && n * 1000000 / (to - from) < RATE * 11 / 10) return true;
    }
    return false;
}

bool hat_listen(hat_put *put)
{
    if (!version && !hat_find(NULL, 0)) return false;
    turn mine;
    auto wait = [](unsigned ms) { let_others(ms); return true; };
    stop();
    for (int i = 0; i < 2; i++) {
        if (start(version->address) && gain(version->charge) && wait(version->charging) && gain(version->gain) && wait(version->settling) &&
            right_rate() && in_step()) {
            receiver = put;
            return true;
        }
        stop();
    }
    return false;
}

void hat_speaks(hat_get *get) { speaker = get; }

bool hat_open(void) { return unmuted; }
bool hat_voice(void) { return microphones && microphones->speaks && receiver; }

bool hat_mute(bool on)
{
    turn mine;
    return hat_voice() && mute(on);
}

void hat_stop(void)
{
    turn mine;
    stop();
}

// ---- is it there?

static const struct version *who_is_there(const char **why)
{
    open_bus();
    bool one = answers(versions[0].address), two = answers(versions[1].address);
    if (one && two && everybody_answers()) {
        free_bus();
        if (everybody_answers()) {
            *why = "the data line of the I2C bus is held down";
            return NULL;
        }
        one = answers(versions[0].address), two = answers(versions[1].address);
    }
    *why = stuck ? "the clock line of the I2C bus is held down" : "nobody answers at the I2C addresses 0x1a and 0x18";
    if (two) {                                                 // this codec can be read: ask it for its registers, and change nothing
        if (CTLV320AIC3104SoundController(bus, 0, RATE, FALSE, TRUE, TRUE).IsPresent()) return &versions[1];
        *why = "the chip at the I2C address 0x18 is something else than a TLV320AIC3104";
    }
    if (one) {                                                 // and this one cannot. But if it is the one, it makes the right clocks
        *why = "the chip at the I2C address 0x1a is something else than a WM8960 with a crystal of 24 MHz";
        if (!CWM8960SoundController(bus, 0, RATE, FALSE, TRUE, TRUE).IsPresent()) return NULL;
        bool right = start(versions[0].address) && right_rate();
        stop();
        if (right) return &versions[0];
        for (int pin = 18; pin <= 20; pin++) CGPIOPin(pin, GPIOModeInputPullDown);             // as after a reset
    }
    return NULL;
}

bool hat_find(char *name, size_t size)
{
    turn mine;
    const char *why = "";
    if (!version && ((version = who_is_there(&why)) || (version = who_is_there(&why)))) {      // once more: some noise on the bus is enough
        CGPIOPin(BUTTON, GPIOModeInputPullUp);
        CGPIOPin(LIGHT_DATA, GPIOModeAlternateFunction0), CGPIOPin(LIGHT_CLOCK, GPIOModeAlternateFunction0);
        static const uint32_t off[3] = { };
        hat_lights(off);                                       // they may still shine from before a restart
    }
    if (!version) {
        delete bus;
        bus = NULL;
        CGPIOPin(I2C_DATA, GPIOModeInputPullUp), CGPIOPin(I2C_CLOCK, GPIOModeInputPullUp);     // as after a reset: nothing has changed
    }
    if (name) text(name, size, "%s", version ? version->name : why);
    return version;
}

// ---- the button and the lights

bool hat_button(void)
{
    static bool pressed, last;
    static uint32_t since;
    if (!version) return false;
    bool down = !(read32(ARM_GPIO_GPLEV0) >> BUTTON & 1);      // it connects the pin with ground
    if (down != last) last = down, since = now();
    else if (ago(since) >= 10) pressed = down;                 // it bounces for some milliseconds
    return pressed;
}

// APA102, one after the other: 32 zeros, then for each light 0xff (it shines all the time) blue green red. Each passes the bits on half a
// clock late, so some more clocks have to follow. The bytes go into the queue of the SPI block (64 bytes), and it sends them alone.
void hat_lights(const uint32_t colour[3])
{
    enum { SPI = ARM_IO_BASE + 0x204000, CS = SPI, FIFO = SPI + 4, CLK = SPI + 8, TA = 1 << 7, CLEAR = 3 << 4, DONE = 1 << 16 };
    if (!version) return;
    if (read32(CS) & TA)
        for (unsigned begin = CTimer::GetClockTicks(); !(read32(CS) & DONE) && CTimer::GetClockTicks() - begin < 1000; ) { }
    write32(CS, CLEAR);
    write32(CLK, 512);                                         // about 1 MHz
    write32(CS, TA);
    for (int i = 0; i < 4; i++) write32(FIFO, 0);
    for (int i = 0; i < 3; i++) {
        write32(FIFO, 0xff);
        for (int shift = 0; shift < 24; shift += 8) write32(FIFO, colour[i] >> shift & 0xff);
    }
    for (int i = 0; i < 5; i++) write32(FIFO, 0);
}
