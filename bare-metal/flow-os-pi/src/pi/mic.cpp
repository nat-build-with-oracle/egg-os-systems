// The microphone: any USB sound device that records, such as the Samson Go Mic, and without one the two on the ReSpeaker HAT, if that sits
// on the pins. What it hears comes in an interrupt, once in a millisecond from USB, every 5 ms from the HAT. Here it goes into a ring that
// is long enough for whoever is late.
#include "pi.h"
#include <circle/devicenameservice.h>
#include <circle/sched/scheduler.h>
#include <circle/sound/usbsoundbasedevice.h>
#include <circle/usb/usbaudiostreaming.h>
#include <math.h>
#include <string.h>

#define FRAMES (1u << 18)                                      // 5.4 seconds at 48000 Hz

static int16_t ring[FRAMES][2];
static uint64_t written;                                       // frames since the start
static volatile uint32_t heard;                                // when the last ones came, in ms
static volatile float louder = 1 / 65536.f;
static volatile int decibels;
static struct mic facts;
static volatile bool usb;                                      // a USB microphone is at work: the HAT keeps quiet

static void put(const int16_t *from, unsigned channels, unsigned n)            // from an interrupt: nobody else writes at this moment
{
    uint64_t at = written;
    for (unsigned i = 0; i < n; i++, from += channels) {
        ring[(at + i) % FRAMES][0] = from[0];
        ring[(at + i) % FRAMES][1] = from[channels > 1];       // one channel is heard on both sides
    }
    __atomic_store_n(&written, at + n, __ATOMIC_RELEASE);
    heard = now();
}

// ---- from USB

class Microphone : public CUSBSoundBaseDevice
{
public:
    Microphone(unsigned rate, unsigned device) : CUSBSoundBaseDevice(rate, DeviceModeRXOnly, device) { }
    void PutChunk(const s16 *from, unsigned words) override
    {
        unsigned channels = GetHWRXChannels();
        usb = true;
        put(from, channels, words / channels);
    }
};

static Microphone *microphone;
static volatile bool gone;

static void removed(CDevice *, void *) { gone = true; }

static CUSBAudioStreamingDevice *find(unsigned *number)        // the next one that records, from this number on. Others are loudspeakers
{
    for (; *number < 16; ++*number)
        for (unsigned i = 1; ; i++) {
            char name[20];
            text(name, sizeof name, "uaudio%u-%u", *number + 1, i);
            auto device = (CUSBAudioStreamingDevice *)CDeviceNameService::Get()->GetDevice(name, FALSE);
            if (!device) break;
            if (!device->GetDeviceInfo().IsOutput) return device;
        }
    return NULL;
}

static bool offers(const CUSBAudioStreamingDevice *device, unsigned rate)
{
    auto info = device->GetDeviceInfo();
    for (unsigned i = 0; i < info.SampleRateRanges; i++)
        if (info.SampleRateRange[i].Min <= rate && rate <= info.SampleRateRange[i].Max) return true;
    return false;
}

void mic_look(bool changed)
{
    static uint32_t tried, pause;
    if (settings.microphone == settings.MICROPHONE_HAT) return;
    if (changed) tried = 0;                                    // a new one need not wait because another one refuses
    if (microphone && !gone) {
        bool silent = ago(heard) > 2000;                       // even silence comes as numbers, a thousand times a second
        if (silent != facts.silent) say("microphone: %s", silent ? "nothing comes from it any more. Pull it out and plug it in again" : "it is back");
        facts.silent = silent;
    }
    if (microphone && gone) {
        if (microphone->IsActive()) return;                    // its last request is still on the way
        delete microphone;
        microphone = NULL;
        say("microphone: %s is gone", facts.name);
        facts.there = facts.silent = usb = false;
    }
    if (microphone || (tried && ago(tried) < pause)) return;
    unsigned number = 0;
    CUSBAudioStreamingDevice *device = find(&number);
    if (!device) {
        tried = 0;
        return;
    }
    static const unsigned rates[] = { 48000, 44100, 32000, 24000, 22050, 16000 };      // the best first
    for (; device; number++, device = find(&number)) for (unsigned rate : rates) {
        if (!offers(device, rate)) continue;
        gone = false;
        microphone = new Microphone(rate, number);
        if (!microphone->Start()) {
            delete microphone;
            microphone = NULL;
            usb = false;
            continue;
        }
        device->RegisterRemovedHandler(removed);
        const char *maker = device->GetProperty(CDevice::PropertyVendor), *product = device->GetProperty(CDevice::PropertyProduct);
        const char *end = strchr(maker, ' ');
        bool twice = !strncmp(product, maker, end ? end - maker : strlen(maker));      // "Samson Technologies" "Samson GoMic"
        text(facts.name, sizeof facts.name, "%s%s%s", twice ? "" : maker, twice ? "" : " ", *product ? product : "USB microphone");
        facts.rate = rate;
        facts.channels = microphone->GetHWRXChannels();
        facts.there = usb = true;
        facts.hat = facts.silent = false;
        heard = now();
        tried = 0;
        say("microphone: %s, %u Hz, %u channel%s", facts.name, rate, facts.channels, facts.channels == 1 ? "" : "s");
        return;
    }
    if (!tried) say("microphone: it is there, but it does not start");
    pause = !tried ? 1000 : pause < 60000 ? pause * 2 : pause; // each try writes some lines into the log
    tried = now();
}

// ---- from the HAT. Its button and its lights also work while a USB microphone is the one that counts

static struct hat known;
struct hat hat(void) { return known; }

static void from_hat(const int16_t (*from)[2], unsigned n) { if (!usb) put(*from, 2, n); }

class Hat : public CTask
{
public:
    Hat(void) { SetName("hat"); }
    void Run(void) override
    {
        known.there = hat_find(known.name, sizeof known.name);
        say("hat: %s%s", known.there ? "" : "none, ", known.name);
        speaker_start();
        for (; known.there; let_others(20)) {
            listen();
            speaker_rest();
            bool pressed = hat_button();
            if (pressed && !known.button) flip_look();
            known.button = pressed;
            shine();
        }
    }

private:
    void listen(void)
    {
        bool broken = listens && !usb && ago(heard) > 2000;
        if (broken) say("microphone: nothing comes from the HAT any more");
        if (listens && (usb || broken)) {
            hat_stop();
            listens = false;
            if (facts.hat) facts.hat = facts.there = false;    // if not, they are those of a USB microphone already
        }
        if (usb) quiet = now();
        if (!listens && !usb && ago(quiet) >= wait) {
            listens = hat_listen(from_hat);
            quiet = now();
            if (listens) heard = quiet;
            wait = listens || !wait ? 2000 : wait < 60000 ? wait * 2 : wait;
            if (!listens && !usb) say("microphone: the HAT does not start");
        }
        if (!listens || usb || facts.hat) return;              // a USB microphone may have come and gone while the HAT started
        text(facts.name, sizeof facts.name, "%s", known.name);
        facts.rate = 48000, facts.channels = 2;
        facts.hat = facts.there = true;
        facts.silent = false;
        say("microphone: %s, 48000 Hz, 2 channels", facts.name);
    }

    void shine(void)                                           // the lights: the one in the middle first, then the two beside it, as the orb grows
    {
        enum { MOST = 80 };                                    // of 255: they are very bright
        float level = picture().sound.level * 2;
        uint32_t c = look.voice ? 0x9ee6ff : 0xffd257, to[3];
        for (int i = 0; i < 3; i++) {
            float part = i == 1 ? level : level - 1;
            part = part < 0 ? 0 : part > 1 ? 1 : part;
            uint32_t f = (uint32_t)(part * part * MOST);
            to[i] = (c >> 16 & 255) * f / 255 << 16 | (c >> 8 & 255) * f / 255 << 8 | (c & 255) * f / 255;
        }
        if (memcmp(to, shown, sizeof shown)) hat_lights(to);
        memcpy(shown, to, sizeof shown);
    }

    bool listens = false;
    uint32_t quiet = 0;                                        // when there was a USB microphone, or the last try with the HAT
    uint32_t wait = settings.microphone == settings.MICROPHONE_HAT ? 0 : 2000;          // for one in a USB socket: that one comes first
    uint32_t shown[3] = { };
};

// ---- how quiet is it? What the orb is drawn from holds a tone and moves on a spring. This is measured anew each time, before gain, and for
// each microphone alone: so one that is covered, or a chip that hums, can be told from a quiet room

static struct noise calm;
struct noise mic_noise(void) { return calm; }

class Quiet : public CTask
{
public:
    Quiet(void) { SetName("quiet"); }
    void Run(void) override
    {
        for (bool told = false; ; let_others(told ? 10000 : 500)) {
            if (!facts.there || facts.silent) { calm.known = told = false, from = mic_frames(); continue; }
            if (mic_frames() - from < facts.rate * 5 + facts.rate / 10 || !measure(facts.rate / 10) || told) continue;
            told = true;
            say("microphone: the quietest second: left %.1f dB, right %.1f dB, strongest tone %d Hz with %.1f dB", calm.left, calm.right, calm.hz, calm.tone);
        }
    }

private:
    enum { TENTHS = 50, LOWEST = 5, HIGHEST = 350, FEWER = 6 };       // tones from 50 to 3500 Hz, 10 Hz apart, as a tenth of a second tells them apart
    static float db(double power) { return power > 1e-12 ? (float)(10 * log10(power)) : -120; }

    bool measure(unsigned n)                                   // n: frames in a tenth of a second
    {
        static int16_t some[4800][2];
        static float mono[10][4800 / FEWER];
        double power[TENTHS][2];
        const uint64_t begin = mic_frames() - TENTHS * n;
        if (n > 4800) return false;
        for (int t = 0; t < TENTHS; t++) {
            if (!mic_copy(begin + (unsigned)t * n, some, n)) return false;
            double sum[2] = { }, square[2] = { };
            for (unsigned i = 0; i < n; i++) for (int s = 0; s < 2; s++) sum[s] += some[i][s], square[s] += (double)some[i][s] * some[i][s];
            for (int s = 0; s < 2; s++) power[t][s] = (square[s] / n - sum[s] / n * sum[s] / n) / 32768 / 32768;
        }
        int best = 0;
        double least = 1e9, both[2] = { };
        for (int t = 0; t + 10 <= TENTHS; t++) {
            double all[2] = { };
            for (int i = 0; i < 10; i++) for (int s = 0; s < 2; s++) all[s] += power[t + i][s] / 10;
            if (all[0] + all[1] < least) least = all[0] + all[1], best = t, both[0] = all[0], both[1] = all[1];
        }
        const unsigned m = n / FEWER;
        for (int t = 0; t < 10; t++) {
            if (!mic_copy(begin + (unsigned)(best + t) * n, some, n)) return false;
            for (unsigned i = 0; i < m; i++) {
                int sum = 0;
                for (int k = 0; k < FEWER; k++) sum += some[i * FEWER + k][0] + some[i * FEWER + k][1];
                mono[t][i] = (float)sum / (FEWER * 2 * 32768.f);
            }
        }
        double strongest = 0;
        int at = 0;
        for (int hz = LOWEST; hz <= HIGHEST; hz++) {
            const float turn = 2 * cosf(6.2831853f * (float)hz / (float)m);        // Goertzel: one tone only
            double sum = 0;
            for (int t = 0; t < 10; t++) {
                float a = 0, b = 0;
                for (unsigned i = 0; i < m; i++) { const float c = mono[t][i] + turn * a - b; b = a, a = c; }
                sum += (double)(a * a + b * b - turn * a * b) * 2 / m / m / 10;
            }
            if (sum > strongest) strongest = sum, at = hz;
            if (hz % 8 == 0) let_others();                     // about 0.5 ms of work each time
        }
        calm = { true, db(both[0]), db(both[1]), db(strongest), at * 10 };
        return true;
    }

    uint64_t from = 0;
};

void mic_start(void)
{
    new Quiet;
    bool wanted = settings.microphone != settings.MICROPHONE_USB;
    text(known.name, sizeof known.name, "%s", wanted ? "it is being looked for" : "flow.txt says microphone = usb");
    if (wanted) new Hat;                                       // if not, no pin gets touched
}

// ---- for everybody else

struct mic mic(void)
{
    struct mic m = facts;
    m.frames = mic_frames();
    return m;
}

uint64_t mic_frames(void) { return __atomic_load_n(&written, __ATOMIC_ACQUIRE); }

bool mic_copy(uint64_t from, int16_t (*to)[2], unsigned n)
{
    if (from + n > mic_frames()) return false;
    for (unsigned i = 0; i < n; i++) to[i][0] = ring[(from + i) % FRAMES][0], to[i][1] = ring[(from + i) % FRAMES][1];
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return mic_frames() - from <= FRAMES - 1000;               // nothing was written over it meanwhile
}

void mic_newest(float *to, int n)
{
    uint64_t end = mic_frames();
    float g = ago(heard) < 250 ? louder : 0;                   // after that it is silence, not the last sound again and again
    for (int i = 0; i < n; i++) {
        const int16_t *f = ring[(end - (uint64_t)n + (uint64_t)i) % FRAMES];
        to[i] = (float)(f[0] + f[1]) * g;
    }
}

void mic_gain(int db)
{
    db = db < -20 ? -20 : db > 40 ? 40 : db;
    decibels = db;
    louder = powf(10, (float)db / 20) / 65536;
}

int mic_gain(void) { return decibels; }
