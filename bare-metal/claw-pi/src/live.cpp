// See live.h. Three have a part in it, and each picture goes through their hands one after the other ("hands", below):
//   cores 1 to 3   while they draw a picture of the monitor, they leave one here. The large orb moves everywhere: halved, 640x360 of a monitor with 1280x720.
//                  The pages with letters hardly move: in full size, and core 3 takes them from the finished page
//   core 3         makes H.264 of it, with minih264
//   core 0         sends that, and 20 ms of sound again and again, to the browser: ../../rtc-pi/src/rtc.c
//
// Whoever looks can also speak: the page sends "speak" over the data channel, and until it sends "quiet" the sound of the browser takes the place of what the
// microphones of the HAT give, in the interrupt that brings it. Everything behind that is as always. What the Pi says at its 3.5 mm socket goes to the browser, too.
//
// Nobody can come in here: the Pi asks its own bridge whether somebody wants to look (GET /rtc), and says to it how to be found. Only a browser that has got
// this answer knows the password, and only the one that has made the offer has the key for it. The page is on the computer of the bridge: ../tools/rtc_door.py.
//      GET /rtc?state=waits      {"text": ""} after a while, or {"text": "offer ID NAME PASSWORD FINGERPRINT PICTURE SOUND"}
//      GET /rtc?answer=ID,NAME,PASSWORD,FINGERPRINT,ADDRESS,PORT,PICTURE,SOUND      {"text": "ok"}
// In names and passwords "-" stands for "+" and "_" for "/": they are a part of an address here.
#include "pi.h"
#include "claw.h"
#include "live.h"
#include "smaller.h"
#include "../live/rtc.h"
#include "../live/g722.h"
#include "../live/minih264e.h"
#include "../core/ssh.h"
#include <circle/bcm2835.h>
#include <circle/bcmrandom.h>
#include <circle/memio.h>
#include <circle/net/in.h>
#include <circle/net/ipaddress.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <math.h>
#include <string.h>

enum { WIDE = 720, WHOLE = 1280, PORT = 8905, EACH = 66667, HOLDS = 9000, SOUND = 160, RATE = 8000 };    // at most so wide: the large orb, a page with letters; our UDP port; us from one picture to the next: 15 a second;
                                                               // ms that the bridge may hold a question; samples in 20 ms

// ---- the picture

enum { NOBODY, TAKES, WAITS, ENCODES, CODED };                 // in whose hands it is: free; cores 1 to 3 draw; for core 3; core 3; for core 0
static int hands;
static struct shot {                                           // a picture for the browser, and the encoder that knows the one before it
    int factor, w, h, lines;                                   // so many pixels of the monitor for one of ours, each way. lines: h, up to a whole block
    uint8_t *px;                                               // Y, then U, then V
    H264E_persist_t *keep;
    H264E_scratch_t *scratch;
} shots[2], *shot = shots;                                     // of the large orb, of a page with letters. shot: the one in work
static struct { uint32_t *px; int x, y, w, h; } orb;           // the small one, as it was drawn
static const uint32_t *page;                                   // what lies under it; NULL: everything came through live_rows()
static unsigned page_is, shot_has;                             // the number of that page, and of the one that the shot shows already. 0: none
static bool watched, wants_whole;
static uint64_t took_at, stamp_us;
static struct { uint8_t *from; int n; bool whole; } coded;
static struct { unsigned pictures, bytes; uint32_t us, most; } spent;

bool live_watched(void) { return __atomic_load_n(&watched, __ATOMIC_ACQUIRE); }

static uint8_t *plane(int i) { return shot->px + (i ? shot->w * shot->lines + (i - 1) * (shot->w * shot->lines / 4) : 0); }

static void smaller(const uint32_t *const *from, int rows, int y)
{
    row_smaller(from, rows, shot->factor, shot->w, plane(0) + y * shot->w, y & 1 ? NULL : plane(1) + y / 2 * (shot->w / 2), plane(2) + y / 2 * (shot->w / 2));
}

void live_before(bool all)
{
    const uint64_t at = clock_us();
    if (!live_watched() || __atomic_load_n(&hands, __ATOMIC_ACQUIRE) != NOBODY || at - took_at < EACH - 4000) return;           // 4 ms: rather a picture early than one late
    took_at = at - took_at > 2 * EACH ? at : took_at + EACH;
    stamp_us = at;
    page = all ? NULL : claw_canvas(&page_is, &orb.x, &orb.y, &orb.w, &orb.h);
    struct shot *next = &shots[page != NULL];
    if (next != shot) shot = next, shot_has = 0, __atomic_store_n(&wants_whole, true, __ATOMIC_RELEASE);        // another size: the browser can only begin with a whole one
    __atomic_store_n(&hands, TAKES, __ATOMIC_RELEASE);
}

void live_rows(const uint32_t *rows, size_t pitch, int width, int y0, int y1)
{
    if (__atomic_load_n(&hands, __ATOMIC_ACQUIRE) != TAKES || page || width != screen.w) return;
    const int factor = shot->factor;
    for (int y = (y0 + factor - 1) / factor; y * factor < y1 && y < shot->h; y++) {
        const uint32_t *from[8];
        int n = 0;
        for (int i = 0; i < factor && y * factor + i < y1; i++) from[n++] = (const uint32_t *)((const char *)rows + (size_t)(y * factor + i - y0) * pitch);
        smaller(from, n, y);
    }
}

void live_orb(const uint32_t *rows, size_t pitch, int width, int y0, int y1)
{
    if (__atomic_load_n(&hands, __ATOMIC_ACQUIRE) != TAKES || !page) return;
    for (int y = y0; y < y1 && y < orb.h; y++) memcpy(orb.px + y * orb.w, (const char *)rows + (size_t)(y - y0) * pitch, (size_t)(width < orb.w ? width : orb.w) * 4);
}

bool live_after(void)
{
    if (__atomic_load_n(&hands, __ATOMIC_ACQUIRE) != TAKES) return false;
    __atomic_store_n(&hands, WAITS, __ATOMIC_RELEASE);
    return true;
}

bool live_ready(void) { return __atomic_load_n(&hands, __ATOMIC_ACQUIRE) == WAITS; }

// The page does not change from picture to picture, so only the rows with the orb are made anew. Core 0 may draw a new page into this memory as soon as
// core 1 has another one: then this one counts as never seen, and the next picture is right again
static void below(void)
{
    static uint32_t row[8][2048];
    unsigned is;
    int no;
    const bool all = shot_has != page_is;
    const int factor = shot->factor;
    for (int y = all ? 0 : orb.y / factor & ~1; y < shot->h && (all || y * factor < orb.y + orb.h); y++) {
        const uint32_t *from[8];
        for (int i = 0; i < factor; i++) {
            const int at = y * factor + i;
            from[i] = page + at * screen.w;
            if (at < orb.y || at >= orb.y + orb.h) continue;
            memcpy(row[i], from[i], (size_t)screen.w * 4), memcpy(row[i] + orb.x, orb.px + (at - orb.y) * orb.w, (size_t)orb.w * 4);
            from[i] = row[i];
        }
        smaller(from, factor, y);
    }
    shot_has = claw_canvas(&is, &no, &no, &no, &no) == page && is == page_is ? page_is : 0;
}

bool live_encode(void)
{
    if (!live_ready()) return false;
    __atomic_store_n(&hands, ENCODES, __ATOMIC_RELEASE);
    const uint64_t start = clock_us();
    if (page) below();
    else shot_has = 0;
    H264E_run_param_t run = { };
    const bool whole = __atomic_exchange_n(&wants_whole, false, __ATOMIC_ACQ_REL);
    run.encode_speed = H264E_SPEED_FASTEST, run.frame_type = whole ? H264E_FRAME_TYPE_KEY : H264E_FRAME_TYPE_P;
    run.desired_frame_bytes = 1500000 / 8 / 15, run.qp_min = 18, run.qp_max = 40;
    H264E_io_yuv_t yuv = { { plane(0), plane(1), plane(2) }, { shot->w, shot->w / 2, shot->w / 2 } };
    coded.n = 0, coded.whole = whole;
    if (H264E_encode(shot->keep, shot->scratch, &run, &yuv, &coded.from, &coded.n)) coded.n = 0;
    const uint32_t us = (uint32_t)(clock_us() - start);
    spent.pictures++, spent.bytes += (unsigned)coded.n, spent.us += us, spent.most = us > spent.most ? us : spent.most;
    __atomic_store_n(&hands, CODED, __ATOMIC_RELEASE);
    return true;
}

static bool picture_start(void)
{
    if (!screen.w || screen.w > 2048) return false;
    for (int i = 0; i < 2; i++) {
        const int wide = i ? WHOLE : WIDE;
        struct shot &s = shots[i];
        s.factor = (screen.w + wide - 1) / wide;
        s.w = screen.w / s.factor & ~15, s.h = screen.h / s.factor & ~1, s.lines = (s.h + 15) & ~15;
        H264E_create_param_t make = { };
        make.width = s.w, make.height = s.h, make.vbv_size_bytes = 1500000 / 8, make.const_input_flag = 1;
        int keep_n, scratch_n;
        if (H264E_sizeof(&make, &keep_n, &scratch_n)) return false;
        s.px = new uint8_t[(size_t)(s.w * s.lines * 3 / 2)];
        s.keep = (H264E_persist_t *)new uint8_t[(size_t)keep_n], s.scratch = (H264E_scratch_t *)new uint8_t[(size_t)scratch_n];
        memset(s.px, 16, (size_t)(s.w * s.lines)), memset(s.px + s.w * s.lines, 128, (size_t)(s.w * s.lines / 2));
        say("live: %s in %dx%d for a browser, its encoder has %d KB", i ? "a page with letters" : "the large orb", s.w, s.h, (keep_n + scratch_n) / 1024);
        if (H264E_init(s.keep, &make)) return false;
    }
    orb.px = new uint32_t[512 * 512];
    return true;
}

// ---- the voice of the browser: G.722 with 16000 samples a second comes in, or G.711 with 8000, and frames as those of the HAT go out

static bool wide;                                              // this browser and we take G.722
static struct g722 wide_out, wide_in;                          // it remembers what came before

enum { VOICE = 1 << 16, SOONEST = 48 * 60, LATEST = 48 * 250 };                    // samples: the room for it, 1.4 s; so much has to be there before it begins, and never more
static int16_t voice[VOICE];
static uint32_t voice_in, voice_out;                           // samples since the start. in: a task writes it, out: the interrupt
static bool speaks;
static uint32_t spoke_at;                                      // the last packet of it, in ms

bool live_speaks(void) { return live_watched() && __atomic_load_n(&speaks, __ATOMIC_ACQUIRE); }

bool live_voice(int16_t (*to)[2], unsigned n)
{
    static bool runs;
    if (!live_speaks()) return runs = false;
    const uint32_t in = __atomic_load_n(&voice_in, __ATOMIC_ACQUIRE);
    uint32_t out = voice_out;
    if (in - out > LATEST) out = in - SOONEST;                 // the two clocks are not the same, and some packets come late: what is old is left out
    if (!runs) runs = in - out >= SOONEST;
    if (in - out < n) runs = false;
    for (unsigned i = 0; i < n; i++) to[i][0] = to[i][1] = runs ? voice[(out + i) % VOICE] : (int16_t)0;       // silence, and not the room: the browser has the word
    voice_out = runs ? out + n : out;
    return true;
}

static int from_mu_law(uint8_t u)
{
    u = (uint8_t)~u;
    const int v = (((u & 15) << 3) + 0x84) << (u >> 4 & 7);
    return u & 0x80 ? 0x84 - v : v - 0x84;
}

static void voice_put(int v)                                   // one sample -> three, or six, without the tones above that would come from it
{
    enum { ALL = 48 };
    static float part[2][ALL], old[ALL / 3];
    float *w = part[wide];
    const int times = wide ? 3 : 6, many = ALL / times;
    if (!*w) {
        for (int i = 0; i < ALL; i++) {
            const float t = (float)i - (ALL - 1) / 2.f, c = 2 * (wide ? 7000.f : 3500.f) / 48000;
            w[i] = (float)times * c * sinf(3.14159265f * c * t) / (3.14159265f * c * t) * (0.54f + 0.46f * cosf(6.2831853f * t / ALL));
        }
    }
    memmove(old + 1, old, (size_t)(many - 1) * sizeof *old), old[0] = (float)v;
    const uint32_t in = voice_in;
    for (int i = 0; i < times; i++) {
        float s = 0;
        for (int k = 0; k < many; k++) s += w[k * times + i] * old[k];
        voice[(in + (unsigned)i) % VOICE] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
    __atomic_store_n(&voice_in, in + (unsigned)times, __ATOMIC_RELEASE);
}

static bool voice_follows;                                     // the packet before belongs to it. Each browser begins to count somewhere else, so its first one is never too late

static void voice_heard(void *, const uint8_t *data, size_t n, uint32_t stamp)     // a packet. Both kinds have 160 bytes for 20 ms, and a clock with 8000 a second
{
    static uint32_t next;
    if (!live_speaks()) { voice_follows = false; return; }
    const uint32_t gap = voice_follows ? stamp - next : 0;
    if (gap && gap < RATE / 5) for (uint32_t i = 0; i < (wide ? 2 * gap : gap); i++) voice_put(0);          // one is lost: its time stays, or the words would move together
    else if (gap > 1u << 31) return;                           // it comes after its time
    if (wide) {
        int16_t x[2 * SOUND];
        for (size_t at = 0; at < n; at += SOUND) {
            const int k = n - at < SOUND ? (int)(n - at) : SOUND;
            g722_sound(&wide_in, data + at, k, x);
            for (int i = 0; i < 2 * k; i++) voice_put(x[i]);
        }
    } else for (size_t i = 0; i < n; i++) voice_put(from_mu_law(data[i]));
    next = stamp + (uint32_t)n, voice_follows = true, spoke_at = now();
}

// ---- the sound: from both microphones, 48000 samples a second, to one with 16000, as G.722, or with 8000, as G.711. And what the Pi says itself

static uint8_t mu_law(int v)
{
    const int sign = v < 0 ? 0x80 : 0;
    if (v < 0) v = -v;
    if (v > 32635) v = 32635;
    v += 0x84;
    int e = 7;
    for (int m = 0x4000; e > 0 && !(v & m); m >>= 1) e--;
    return (uint8_t)~(sign | e << 4 | (v >> (e + 3) & 15));
}

enum { TAPS = 48 };
static const float HALF_TURN = 3.14159265f;
static uint64_t sound_at;                                      // the next frame of the microphone
static uint32_t sound_stamp;

static bool sound_next(uint8_t to[SOUND])                      // false: there are no 20 ms yet
{
    static float low[2][TAPS];
    static int16_t in[48 * 20 + TAPS][2], said[48 * 20 + TAPS];
    static uint32_t said_at;
    const struct mic m = mic();
    const unsigned rate = wide ? 2 * RATE : RATE, many = wide ? 2 * SOUND : SOUND, step = m.rate / rate, need = many * step + TAPS;
    float *w = low[wide];
    int16_t x[2 * SOUND];
    const uint64_t there = mic_frames();
    if (!m.there || !step || step > 6 || m.rate % rate) return false;
    if (!*w) {                                                 // everything above half of our rate would come back as another tone
        float sum = 0;
        for (int i = 0; i < TAPS; i++) {
            const float t = (float)i - (TAPS - 1) / 2.f, c = 2 * (wide ? 7000.f : 3300.f) / (float)m.rate;
            sum += w[i] = c * sinf(HALF_TURN * c * t) / (HALF_TURN * c * t) * (0.54f + 0.46f * cosf(2 * HALF_TURN * t / TAPS));
        }
        for (int i = 0; i < TAPS; i++) w[i] /= sum;
    }
    if (there < need) return false;
    if (sound_at + need > there) { if (sound_at <= there) return false; sound_at = there - need; }  // another microphone has begun to count from 0
    if (there - sound_at > need + m.rate / 5) sound_at = there - need;                              // late: what is old is left out, and its time stays empty
    if (!mic_copy(sound_at, in, need)) { sound_at = there - need; return false; }
    sound_at += many * step;
    memmove(said, said + many * step, TAPS * sizeof *said);
    const bool talks = m.rate == 48000 && speaker_copy(&said_at, said + TAPS, many * step);         // what goes to the 3.5 mm socket just now
    if (!talks) memset(said + TAPS, 0, many * step * sizeof *said);
    const bool hears = claw_hears() && !live_speaks();         // muted: silence, whatever the microphones give. And nobody wants to hear themselves
    for (unsigned i = 0; i < many; i++) {
        float s = 0;
        const int16_t (*p)[2] = in + i * step, *q = said + i * step;
        for (int k = 0; k < TAPS && hears; k++) s += w[k] * ((float)p[k][0] + (float)p[k][1]);
        s *= 4;                                                // the HAT is quiet: 12 dB more, and the mean of two is half of their sum
        for (int k = 0; k < TAPS; k++) s += w[k] * (float)q[k];
        x[i] = (int16_t)(s > 32000 ? 32000 : s < -32000 ? -32000 : s);
    }
    if (wide) g722_code(&wide_out, x, SOUND, to);
    else for (int i = 0; i < SOUND; i++) to[i] = mu_law(x[i]);
    return true;
}

// ---- core 0: packets

static struct rtc *rtc;
static struct rtc_offer offer;                                 // from the door to the packets, and the answer back
static struct rtc_answer answer;
static volatile enum { NO_OFFER, OFFERED, ANSWERED, NOT_POSSIBLE } deal;
static CSocket *wire;

static int random(void *, uint8_t *to, size_t n) { ssh_random(to, n); return 0; }

static void out(void *, const struct rtc_address *to, const uint8_t *packet, size_t n)
{
    if (wire) wire->SendTo(packet, (unsigned)n, MSG_DONTWAIT, CIPAddress(to->ip), to->port);
}
static void whole(void *) { __atomic_store_n(&wants_whole, true, __ATOMIC_RELEASE); }

static void heard(void *, const uint8_t *data, size_t n, bool words)               // what the page sends
{
    const auto is = [&](const char *what) { return words && n == strlen(what) && !memcmp(data, what, n); };
    if (is("ping")) rtc_say(rtc, "pong", 4, true, now());
    if (is("speak") || is("quiet")) {
        const bool now_ = is("speak");
        if (now_ != speaks) say("live: %s", now_ ? "the browser has the word, and not the microphones here" : "the microphones here have the word again");
        if (now_ != speaks) voice_follows = false;
        spoke_at = now(), __atomic_store_n(&speaks, now_, __ATOMIC_RELEASE);
    }
}

namespace {                                                    // remote.cpp has a class with the name Door, too: without this the linker would take one for both, and say nothing

class Packets : public CTask
{
public:
    Packets(void) : CTask(0x8000) { SetName("live"); }         // the agreement on keys needs some of it
    void Run(void) override
    {
        static uint8_t packet[FRAME_BUFFER_SIZE];
        uint32_t told = 0, next_sound = 0;
        enum rtc_state was = RTC_NOTHING;
        for (;; let_others(live_watched() || deal == OFFERED ? 1 : 20)) {
            const uint32_t t = now();
            if (deal == OFFERED) {
                const struct mic m = mic();
                offer.wide = !m.there || m.rate % (2 * RATE) == 0, wide = offer.wide && offer.sound == 9;
                g722_begin(&wide_out), g722_begin(&wide_in);
                deal = rtc_start(rtc, &offer, &answer, t) ? ANSWERED : NOT_POSSIBLE;
            }
            for (int n, i = 0; i < 32; i++) {
                CIPAddress ip;
                u16 port;
                if (!wire || (n = wire->ReceiveFrom(packet, sizeof packet, MSG_DONTWAIT, &ip, &port)) <= 0) break;
                struct rtc_address from = { { }, port };
                ip.CopyTo(from.ip);
                if (rtc_mine(rtc, &from, packet, (size_t)n)) rtc_packet(rtc, &from, packet, (size_t)n, t);
            }
            rtc_tick(rtc, t);
            const enum rtc_state is = rtc_state(rtc);
            const bool on = is == RTC_SECURE || is == RTC_OPEN;
            if (is != was) {
                if (on && !live_watched()) say("live: somebody looks, the sound is %s", wide ? "G.722" : "G.711"), spent = { }, sound_at = mic_frames(), next_sound = told = t;
                if (is == RTC_GONE) say("live: nobody looks any more: %s. %u pictures, %u ms each, at most %u ms, %u KB", rtc_why(rtc), spent.pictures,
                                        spent.pictures ? spent.us / spent.pictures / 1000 : 0, spent.most / 1000, spent.bytes / 1024);
                was = is;
            }
            if (speaks && (!on || ago(spoke_at) > 5000)) speaks = false, say("live: nothing comes from the browser, the microphones here have the word again");
            __atomic_store_n(&watched, on, __ATOMIC_RELEASE);
            if (__atomic_load_n(&hands, __ATOMIC_ACQUIRE) == CODED) {
                if (on && coded.n) rtc_picture(rtc, coded.from, (size_t)coded.n, (uint32_t)(stamp_us * 9 / 100), t);
                __atomic_store_n(&hands, NOBODY, __ATOMIC_RELEASE);
            }
            uint8_t sound[SOUND];
            for (int i = 0; i < 4 && on && (int32_t)(t - next_sound) >= 0; i++) {
                if (!sound_next(sound)) break;
                rtc_sound(rtc, sound, sizeof sound, sound_stamp, t), sound_stamp += SOUND, next_sound += 20;
                if ((int32_t)(t - next_sound) > 200) sound_stamp += (t - next_sound) * 8, next_sound = t;
            }
            if (is == RTC_OPEN && t - told >= 1000) {          // how it goes, for the page
                const struct drawn d = picture();
                const struct processor p = processor();
                struct rtc_count c;
                char line[300];
                rtc_counted(rtc, &c);
                const int n = text(line, sizeof line, "{\"up\":%u,\"fps\":%.1f,\"ms\":%.1f,\"degrees\":%d,\"mhz\":%d,\"hears\":%s,\"speaks\":%s,\"encode_ms\":%.1f,\"encode_most_ms\":%.1f,\"pictures\":%u,\"kb\":%u}",
                                   t / 1000, (double)d.fps, (double)d.ms, p.degrees, p.mhz, claw_hears() ? "true" : "false", live_speaks() ? "true" : "false", spent.pictures ? spent.us / 1000. / spent.pictures : 0., spent.most / 1000.,
                                   spent.pictures, c.bytes / 1024);
                if (rtc_say(rtc, line, (size_t)n, true, t)) told = t;
            }
        }
    }
};

}

// Mbed TLS writes the names in a certificate with this one. There is no C library here
extern "C" int snprintf(char *to, size_t size, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    const int n = text_list(to, size, fmt, a);
    va_end(a);
    return n;
}

// ---- the door: the bridge knows whether somebody wants to look

namespace {

class Door : public CTask
{
public:
    Door(void) : CTask(0x4000) { SetName("live door"); }
    void Run(void) override
    {
        while (!claw || !claw_bridge()) let_others(500);
        if (!random_start()) return say("live: off, because the hardware gives no random numbers");
        struct rtc_io io = { NULL, out, random, NULL, heard, whole, voice_heard };
        const uint32_t since = now();
        struct rtc_host *host = rtc_host_new(random, NULL);
        if (!host || !(rtc = rtc_new(host, &io))) return say("live: off, there is not enough memory");
        say("live: ready after %u ms, on UDP port %d", ago(since), PORT);
        new Packets;
        for (;;) {
            static char words[1200], ask[600];
            CNetSubSystem *net = cable_net() ? cable_net() : wifi_net();
            if (net != on) take(net);
            if (!net || !on) { let_others(500); continue; }
            if (!get("/rtc?state=waits", words, sizeof words, HOLDS)) { let_others(3000); continue; }
            char *part[7];
            if (split(words, part, 7) != 7 || strcmp(part[0], "offer")) { let_others(*words ? 1000 : 50); continue; }
            struct rtc_offer o = { };
            text(o.name, sizeof o.name, "%s", plain(part[2])), text(o.password, sizeof o.password, "%s", plain(part[3]));
            o.picture = number(part[5]), o.sound = number(part[6]);
            if (strlen(part[4]) != 64 || !from_hex(part[4], o.fingerprint, 32)) continue;
            offer = o, deal = OFFERED;
            while (deal == OFFERED) let_others(1);
            char finger[65];
            int k = 0;
            for (const char *c = answer.fingerprint; *c && k < 64; c++) if (*c != ':') finger[k++] = *c;
            finger[k] = 0;
            const struct link l = net_link(net);
            if (deal == ANSWERED) text(ask, sizeof ask, "/rtc?answer=%s,%s,%s,%s,%s,%d,%u,%u", part[1], coded_as(answer.name), coded_as(answer.password), finger, l.address, PORT, answer.picture, answer.sound);
            else text(ask, sizeof ask, "/rtc?answer=%s,no", part[1]);
            deal = NO_OFFER;
            get(ask, words, sizeof words, 5000);
        }
    }

private:
    CNetSubSystem *on = NULL;

    static bool random_start(void)                             // as remote.cpp does it: only one question, so that nobody waits for the hardware later
    {
        CBcmRandomNumberGenerator hardware;
        u32 raw[16];
        for (u32 &r : raw) {
#if RASPPI <= 3
            for (const uint32_t since = now(); !(read32(ARM_HW_RNG_STATUS) >> 24); let_others(1)) if (now() - since > 30000) return false;
#endif
            r = hardware.GetNumber();
        }
        const bool good = ssh_random_start(raw);
        memset(raw, 0, sizeof raw);
        return good;
    }

    void take(CNetSubSystem *net)                              // our port, in this network
    {
        CSocket *old = wire;
        wire = NULL, on = net;
        if (rtc_state(rtc) != RTC_NOTHING) rtc_hang_up(rtc, "the Pi is in another network now");
        let_others(50);
        delete old;
        if (!net) return;
        CSocket *s = new CSocket(net, IPPROTO_UDP);
        if (s->Bind(PORT) < 0) { delete s; on = NULL; return; }
        wire = s;
    }

    // One question to the bridge: {"text": WORDS} -> its words. false: it does not answer like that
    bool get(const char *path, char *to, size_t size, unsigned ms)
    {
        static char all[1600];
        const struct recipient *b = claw_bridge();
        unsigned ip[4], n = 0;
        *to = 0;
        if (!address(b->host, ip)) return false;
        const u8 at[4] = { (u8)ip[0], (u8)ip[1], (u8)ip[2], (u8)ip[3] };
        CSocket s(on, IPPROTO_TCP);
        s.SetOptionReceiveTimeout(ms * 1000), s.SetOptionSendTimeout(3000000);
        if (s.Connect(CIPAddress(at), (u16)b->port) < 0) return false;
        char ask[700];
        const int length = text(ask, sizeof ask, "GET %s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, b->host, b->port);
        if (s.Send(ask, (unsigned)length, 0) != length) return false;
        for (int got; n < sizeof all - 1; n += (unsigned)got) {
            static u8 some[FRAME_BUFFER_SIZE];
            if ((got = s.Receive(some, sizeof some, 0)) <= 0) break;
            if (n + (unsigned)got > sizeof all - 1) got = (int)(sizeof all - 1 - n);
            memcpy(all + n, some, (size_t)got);
        }
        all[n] = 0;
        const char *body = strstr(all, "\r\n\r\n"), *t = body ? strstr(body, "\"text\"") : NULL;
        if (strncmp(all, "HTTP/1.1 200", 12) || !t || !(t = strchr(t + 6, '"'))) return false;
        size_t k = 0;
        for (t++; *t && *t != '"' && k + 1 < size; t++) to[k++] = *t;                               // only plain words come this way, nothing is written with a backslash
        to[k] = 0;
        return *t == '"';
    }

    static bool address(const char *s, unsigned ip[4])
    {
        for (int i = 0; i < 4; i++) {
            if (*s < '0' || *s > '9') return false;
            for (ip[i] = 0; *s >= '0' && *s <= '9'; s++) if ((ip[i] = ip[i] * 10 + (unsigned)(*s - '0')) > 255) return false;
            if (*s != (i < 3 ? '.' : 0)) return false;
            s++;
        }
        return true;
    }
    static int split(char *s, char **part, int most)
    {
        int n = 0;
        while (*s && n < most) {
            part[n++] = s;
            while (*s && *s != ' ') s++;
            if (*s) *s++ = 0;
        }
        return *s ? 0 : n;
    }
    static int number(const char *s) { int n = 0; const bool minus = *s == '-'; for (s += minus; *s >= '0' && *s <= '9' && n < 1000; s++) n = n * 10 + *s - '0'; return minus ? -n : n; }
    static bool from_hex(const char *s, uint8_t *to, int n)
    {
        for (int i = 0; i < 2 * n; i++) {
            const char c = s[i];
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (v < 0) return false;
            to[i / 2] = (uint8_t)(i & 1 ? to[i / 2] | v : v << 4);
        }
        return true;
    }
    static char *plain(char *s) { for (char *c = s; *c; c++) if (*c == '-') *c = '+'; else if (*c == '_') *c = '/'; return s; }
    static char *coded_as(char *s) { for (char *c = s; *c; c++) if (*c == '+') *c = '-'; else if (*c == '/') *c = '_'; return s; }
};

}

void live_start(void)
{
    if (!settings.webrtc) return;
    if (!picture_start()) return say("live: off, there is no picture for it");
    new Door;
}
