// What a Wi-Fi stick hears: src/pi/ralink.cpp and ralink-air.cpp on a normal computer, with an access point that is played here. Anybody can send anything
// through the air, so many frames are broken on purpose. Whether the registers are right can only a chip tell, or the one in QEMU: stick-pi.py
//     stick [FRAMES [SEED]]      of Circle there is nothing but what stands here
#define _circle_spinlock_h
#define _circle_sched_mutex_h
#define _circle_sched_task_h
#define _circle_usb_usbfunction_h
#define _circle_usb_usbrequest_h
#define _circle_usb_usbdevice_h
#define _circle_usb_usbendpoint_h
#define _circle_usb_usbhostcontroller_h
#define _circle_devicenameservice_h
#define _circle_net_netqueue_h
#define _wlan_bcm4343_h
#define _circle_string_h
#define _circle_macaddress_h
#include <circle/types.h>
#include <circle/usb/usb.h>
#include <sanitizer/asan_interface.h>
#include <deque>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

typedef std::vector<u8> bytes_;
static uint32_t ms = 1000;                                     // the time
static int failed;
static void check(bool right, const char *what) { printf("%s %s\n", right ? "ok" : "FAILED", what); failed |= !right; }

// ---- the parts of Circle

class CSpinLock { public: void Acquire(void) { } void Release(void) { } };
class CMutex { public: void Acquire(void) { } void Release(void) { } };
class CTask { public: virtual ~CTask(void) { } virtual void Run(void) = 0; void SetName(const char *) { } };
class CDevice { };
class CDeviceNameService
{
public:
    static CDeviceNameService *Get(void) { static CDeviceNameService it; return &it; }
    void AddDevice(const char *, void *, boolean) { }
    void RemoveDevice(const char *, boolean) { }
};
class CUSBDevice { };
class CUSBEndpoint
{
public:
    CUSBEndpoint(CUSBDevice *, const TUSBEndpointDescriptor *) { }
    CUSBEndpoint(bool in) : in(in) { }
    unsigned GetMaxPacketSize(void) { return 512; }
    bool in = false;
};
class CUSBRequest
{
public:
    typedef void done(CUSBRequest *, void *, void *);
    CUSBRequest(CUSBEndpoint *e, void *at, unsigned n) : e(e), at((u8 *)at), n(n) { }
    void SetCompletionRoutine(done *d, void *, void *c) { call = d, context = c; }
    int GetStatus(void) const { return good; }
    unsigned GetResultLength(void) const { return n; }
    CUSBEndpoint *e; u8 *at; unsigned n; bool good = true; done *call = NULL; void *context = NULL;
};
static CUSBRequest *listens;                                   // the driver waits for frames
static void leaves_the_stick(const u8 *p, unsigned n);
static std::string said;                                       // the last line of the log
static bool (*asked)(u8 type, u8 request, u16 reg, u8 *data, u16 n);               // somebody looks at the requests. false: this one fails
class CUSBHostController
{
public:
    int ControlMessage(CUSBEndpoint *, u8 type, u8 request, u16, u16 reg, void *data, u16 n)       // all registers are 0: nothing is busy
    {
        if (type & 0x80) memset(data, 0, n);
        if (asked && !asked(type, request, reg, (u8 *)data, n)) return -1;
        return n;
    }
    boolean SubmitAsyncRequest(CUSBRequest *r)
    {
        if (r->e->in) listens = r;
        else {
            leaves_the_stick(r->at, r->n);
            r->call(r, NULL, r->context);
        }
        return TRUE;
    }
};
class CUSBFunction
{
public:
    enum { PropertyFunction };
    CUSBFunction(CUSBFunction *) { }
    virtual ~CUSBFunction(void) { }
    virtual boolean Configure(void) { return TRUE; }
    CUSBHostController *GetHost(void) { static CUSBHostController it; return &it; }
    CUSBDevice *GetDevice(void) { return NULL; }
    CUSBEndpoint *GetEndpoint0(void) { return NULL; }
    const void *GetDescriptor(u8) { return ways ? ways--, next_way++ : NULL; }
    const TUSBEndpointDescriptor *next_way = NULL;             // the endpoints of a stick that gets plugged in
    int ways = 0;
    void SetProperty(int, const char *) { }
};

#define FRAME_BUFFER_SIZE 1600
#define MAC_ADDRESS_SIZE 6
class CMACAddress { public: void Set(const u8 *a) { memcpy(is, a, 6); } const u8 *Get(void) const { return is; } u8 is[6] = { }; };
class CNetQueue
{
public:
    boolean IsEmpty(void) const { return q.empty(); }
    void Flush(void) { q.clear(); }
    void Enqueue(const void *p, unsigned n) { q.push_back(bytes_((const u8 *)p, (const u8 *)p + n)); }
    unsigned Dequeue(void *to) { if (q.empty()) return 0; const unsigned n = q.front().size(); memcpy(to, q.front().data(), n); q.pop_front(); return n; }
    std::deque<bytes_> q;
};
class CString
{
public:
    void FormatV(const char *f, va_list v) { char s[1000]; vsnprintf(s, sizeof s, f, v); is = s; }
    size_t GetLength(void) const { return is.size(); }
    operator const char *(void) const { return is.c_str(); }
    std::string is;
};
#include <wlan/etherevent.h>
typedef void TBcm4343EventHandler(ether_event_type_t, const ether_event_params_t *, void *);
typedef boolean TBcm4343ConnectedProvider(void);
class CBcm4343Device
{
public:
    CBcm4343Device(const char *) { }
    virtual ~CBcm4343Device(void) { }
    void AddNetDevice(void) { }
    virtual const CMACAddress *GetMACAddress(void) const = 0;
    virtual boolean IsSendFrameAdvisable(void) = 0;
    virtual boolean SendFrame(const void *, unsigned) = 0;
    virtual boolean ReceiveFrame(void *, unsigned *) = 0;
    virtual boolean IsLinkUp(void) = 0;
    virtual boolean SetMulticastFilter(const u8 [][MAC_ADDRESS_SIZE]) = 0;
    virtual void RegisterEventHandler(TBcm4343EventHandler *, void *) = 0;
    virtual void RegisterConnectedProvider(TBcm4343ConnectedProvider *) = 0;
    virtual boolean Control(const char *, ...) = 0;
    virtual boolean ReceiveScanResult(void *, unsigned *) = 0;
    virtual const CMACAddress *GetBSSID(void) = 0;
    virtual boolean JoinOpenNet(const char *) = 0;
};

#include "../src/pi/pi.h"
#define private public
#include "../src/pi/ralink.h"
#include "../src/pi/ralink.cpp"
#include "../src/pi/ralink-air.cpp"
#undef private

uint32_t now(void) { return ms; }
uint32_t ago(uint32_t when) { return ms - when; }
void say(const char *f, ...)
{
    char s[300];
    va_list v;
    va_start(v, f), vsnprintf(s, sizeof s, f, v), va_end(v);
    said = s;
}
char *card_read(const char *, size_t *n) { return *n = 8192, new char[8193](); }                   // the program of the chip: its bytes do not matter here
void let_others(unsigned so_long) { ms += so_long ? so_long : 1; }

// ---- the air

static uint64_t dice = 88172645463325252ull;
static unsigned chance(unsigned n) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (unsigned)(dice >> 20) % n; }

static const u8 AP[6] = { 2, 0, 0, 0, 0, 1 }, ME[6] = { 2, 0, 0, 0, 0, 2 }, OTHER[6] = { 2, 0, 0, 0, 0, 3 }, ALL[6] = { 255, 255, 255, 255, 255, 255 };
static bytes_ operator+(bytes_ a, const bytes_ &b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static bytes_ of(const u8 *p, unsigned n) { return bytes_(p, p + n); }
static bytes_ head(u8 kind, u8 flags, const u8 *to, const u8 *by, const u8 *third) { return bytes_{ kind, flags, 0, 0 } + of(to, 6) + of(by, 6) + of(third, 6) + bytes_{ 0, 0 }; }

struct one { bytes_ frame; u32 flags; u8 rssi; };
// As the chip gives them to the USB: length, 16 bytes about the frame, the frame up to a multiple of 4, flags
static bytes_ parcel(const std::vector<one> &frames)
{
    bytes_ all;
    for (const one &f : frames) {
        const unsigned n = (f.frame.size() + 3) & ~3u, size = f.frame.size();
        bytes_ b(4 + sizeof(ralink::rxwi) + n + 4);
        const u32 length = sizeof(ralink::rxwi) + n;
        memcpy(&b[0], &length, 4);
        b[4 + 2] = (u8)size, b[4 + 3] = (u8)(size >> 8), b[4 + 8] = f.rssi;
        if (size) memcpy(&b[4 + sizeof(ralink::rxwi)], f.frame.data(), size);
        memcpy(&b[4 + length], &f.flags, 4);
        all = all + b;
    }
    return all;
}
static void arrives(const bytes_ &b)                           // nobody may look behind its end
{
    CUSBRequest *r = listens;
    if (!r || b.size() > r->n) return;
    listens = NULL;
    if (!b.empty()) memcpy(r->at, b.data(), b.size());
    __asan_poison_memory_region(r->at + b.size(), r->n - b.size());
    r->n = b.size();
    r->call(r, NULL, r->context);
}
static void listen(void)
{
    if (stick_chip->in) stick_chip->hear(::heard);
    for (int i = 0; i < Ralink::IN; i++) __asan_unpoison_memory_region(stick_chip->in + i * Ralink::IN_SIZE, Ralink::IN_SIZE);
}
static void air(const bytes_ &frame, u32 flags = 0, u8 rssi = 40) { arrives(parcel({ { frame, flags, rssi } })), listen(); }
static bytes_ beacon(const u8 *who, const char *name, int channel, bool locked, bool answer = false)
{
    bytes_ b = head(answer ? 0x50 : 0x80, 0, answer ? ME : ALL, who, who) + bytes_(8) + bytes_{ 100, 0, (u8)(locked ? 0x11 : 1), 4, 0, (u8)strlen(name) };
    return b + of((const u8 *)name, strlen(name)) + bytes_{ 1, 1, 0x82, 3, 1, (u8)channel };
}

static bool serves = true, refuses;                            // the access point answers; and says no
static std::vector<bytes_> sent;                               // what the stick has said, without the parts that are only for the chip
static bool well_formed = true;
static int chip_counts;                                        // frames whose number the chip should make
static void leaves_the_stick(const u8 *p, unsigned n)
{
    auto d = (const ralink::txd *)p;
    auto w = (const ralink::txwi *)(d + 1);
    const unsigned before = sizeof *d + sizeof *w;
    well_formed &= n >= before + 24 && d->len == sizeof *w + ((w->len + 3u) & ~3u) && n >= sizeof *d + d->len + 4 && n <= sizeof *d + d->len + 8 && n % 512 && n % 4 == 0;
    const bytes_ f = of(p + before, w->len);
    chip_counts += !!(w->xflags & ralink::TX_NSEQ);
    sent.push_back(f);
    if (!serves) return;
    const u8 no = refuses ? 17 : 0;
    if (f[0] == 0xb0) arrives(parcel({ { head(0xb0, 0, ME, AP, AP) + bytes_{ 0, 0, 2, 0, no, 0 }, 0, 40 } }));
    if (f[0] == 0x00) arrives(parcel({ { head(0x10, 0, ME, AP, AP) + bytes_{ 1, 0, no, 0, 1, 0xc0 }, 0, 40 } }));
}

static int events; static ether_event_type_t event;
static void happens(ether_event_type_t how, const ether_event_params_t *, void *) { events++, event = how; }

static bytes_ takes(void)                                      // what the network gets. Exactly as much room as Circle gives
{
    u8 *to = (u8 *)malloc(FRAME_BUFFER_SIZE);
    unsigned n = 0;
    const bool there = stick->ReceiveFrame(to, &n);
    const bytes_ b = there ? of(to, n) : bytes_();
    free(to);
    return b;
}
static struct result *found(unsigned *n)
{
    static u8 to[FRAME_BUFFER_SIZE];
    return stick->ReceiveScanResult(to, n) ? (struct result *)to : NULL;
}
static void scans(void) { stick->Control("escan %u", 1); for (auto &s : stick->seen) s.n = 0; }

static const u8 SNAP[] = { 0xaa, 0xaa, 3, 0, 0, 0 };
static bytes_ data(const bytes_ &packet, const u8 *to = ME, const u8 *by = OTHER, u8 kind = 0x08, u8 flags = 2) { return head(kind, flags, to, AP, by) + (kind & 0x80 ? bytes_{ 0, 0 } : bytes_()) + of(SNAP, 6) + packet; }

static const char KEY[] = "ccmp:000102030405060708090a0b0c0d0e0f@0";
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const int storm = argc > 1 ? atoi(argv[1]) : 300000;
    if (argc > 2) dice = strtoull(argv[2], NULL, 0) * 2 + 1;
    auto c = new Ralink(NULL);
    c->from = new CUSBEndpoint(true), c->to = new CUSBEndpoint(false);
    c->box = new u8[64], c->in = new u8[Ralink::IN * Ralink::IN_SIZE], c->out = new u8[Ralink::OUT * Ralink::OUT_SIZE];
    stick_chip = c, c->ready = true;
    stick_make();
    stick->address.Set(ME);
    stick->RegisterEventHandler(happens, NULL);
    listen();                                                    // now it listens
    unsigned n;

    // ---- networks
    scans();
    air(beacon(AP, "a net", 6, true), 0, 40);
    struct result *r = found(&n);
    check(r && r->about.name_n == 5 && !memcmp(r->about.name, "a net", 5) && r->about.channel == 6 && !memcmp(r->about.bssid, AP, 6) && r->about.can == 0x411 && n == r->all
          && r->about.list_n == 13 && !found(&n), "a network: name, channel, address and what it says about itself, and only once");
    scans();
    air(beacon(AP, "", 6, true)), r = found(&n);
    const bool hidden = r && !r->about.name_n;
    air(beacon(AP, "secret", 6, true, true)), r = found(&n);
    const bool told = r && r->about.name_n == 6;
    air(beacon(AP, "", 6, true));
    check(hidden && told && !found(&n), "one that hides its name: it is known as soon as it answers, and is not forgotten again");
    scans();
    for (int i = 0; i < 100; i++) { u8 who[6] = { 2, 1, 0, 0, 0, (u8)i }; air(beacon(who, "many", 1, false), 0, (u8)(150 - i)); }
    int many = 0, weakest = 0;
    while ((r = found(&n))) many++, weakest = r->about.bssid[5] < 68 ? 1 : weakest;
    check(many == MOST && !weakest, "of a hundred networks the 32 that are the strongest stay");
    scans();
    bytes_ cut = beacon(AP, "a net", 6, true);
    int wrong = 0;
    for (size_t k = 0; k < cut.size(); k++) { air(bytes_(cut.begin(), cut.begin() + (long)k)); while ((r = found(&n))) wrong += r->about.name_n > 32 || n > FRAME_BUFFER_SIZE; }
    air(head(0x80, 0, ALL, AP, AP) + bytes_(12) + bytes_{ 0, 33 } + bytes_(33, 'x'));
    while ((r = found(&n))) wrong += r->about.name_n > 32;
    check(!wrong, "a beacon that ends anywhere, or with a name of 33 letters");

    // ---- in
    char line[200];
    const auto join = [&](bool locked) {
        scans();
        air(beacon(AP, "a net", 6, locked));
        sent.clear();
        snprintf(line, sizeof line, "join a\\x20net 020000000001 wpa2 %s", locked ? "30140100000fac040100000fac040100000fac020000" : "off");
        return (bool)stick->Control("%s", line);
    };
    check(join(true) && sent.size() == 2 && sent[0][0] == 0xb0 && sent[1][0] == 0x00 && !memcmp(&sent[1][4], AP, 6) && !memcmp(&sent[1][10], ME, 6), "WPA2: it introduces itself and is let in");
    if (sent.size() != 2) return 1;
    const bytes_ &asks = sent[1];
    const u8 *rsn = piece(&asks[HEAD + 4], (int)asks.size() - HEAD - 4, 48), *name = piece(&asks[HEAD + 4], (int)asks.size() - HEAD - 4, 0);
    check(rsn && rsn[1] == 20 && name && name[1] == 5 && !memcmp(name + 2, "a net", 5), "with the name, blank and all, and the kind of key");
    refuses = true;
    check(!join(true) && stick->status == 17 && !stick->joined, "it says no: so it is not in");
    refuses = false, serves = false;
    check(!join(true) && sent.size() == 3, "nobody answers: three times, then it gives up");
    serves = true;
    sent.clear();
    const bool open = join(false) && !piece(&sent[1][HEAD + 4], (int)sent[1].size() - HEAD - 4, 48);
    air(data(bytes_{ 8, 0, 1, 2, 3 }));
    const bool hears = takes() == of(ME, 6) + of(OTHER, 6) + bytes_{ 8, 0, 1, 2, 3 };
    stick->SendFrame((of(AP, 6) + of(ME, 6) + bytes_{ 8, 0, 1 }).data(), 15);
    check(open && hears && sent.size() == 3 && !(sent[2][1] & 0x40), "an open one: frames come and go without a lock");
    scans(), air(beacon(AP, "a net", 6, true));
    check(!stick->Control("join %s %s wpa2 off", "a\\x20net", "020000000001"), "one with a key does not get in as an open one");

    // ---- frames
    join(true);
    const bytes_ hand = bytes_{ 0x88, 0x8e } + bytes_(50, 7), ip = bytes_{ 8, 0 } + bytes_(100, 9), mine = of(ME, 6) + of(OTHER, 6);
    air(data(ip)), air(data(ip, ME, OTHER, 0x08, 0x42), ralink::RX_DEC);
    const bool early = !takes().empty();
    air(data(hand));
    check(!early && takes() == mine + hand, "before there is a key only the handshake comes in");
    sent.clear();
    stick->SendFrame((of(AP, 6) + of(ME, 6) + ip).data(), 12 + ip.size());
    const bool quiet = sent.empty();
    stick->SendFrame((of(AP, 6) + of(ME, 6) + hand).data(), 12 + hand.size());
    check(quiet && sent.size() == 1 && !(sent[0][1] & 0x40), "and only that goes out, without a lock");
    check(stick->Control("txkey 0 %s", KEY) && stick->paired && stick->Control("rxkey1 0 %s", KEY), "the keys");
    check(!stick->Control("txkey 0 %s", "tkip:000102030405060708090a0b0c0d0e0f@0") && !stick->Control("txkey 0 %s", "ccmp:0001"), "TKIP or half a key: no");
    air(data(ip, ME, OTHER, 0x08, 0x42));
    const bool unlocked = !takes().empty();
    air(data(ip));
    const bool plain = !takes().empty();
    air(data(ip, ME, OTHER, 0x08, 0x42), ralink::RX_DEC);
    check(!unlocked && !plain && takes() == mine + ip, "with a key: what no key fits and what has no lock stays out");
    air(data(ip, ME, OTHER, 0x88, 0x42), ralink::RX_DEC);
    const bool quality = takes() == mine + ip;
    bytes_ gap = data(ip, ME, OTHER, 0x88, 0x42);
    gap.insert(gap.begin() + HEAD + 2, 2, 0);
    air(gap, ralink::RX_DEC | ralink::RX_L2PAD);
    check(quality && takes() == mine + ip, "a header that is two bytes longer, with a gap behind it and without");
    air(data(ip, ALL, OTHER, 0x08, 0x42), ralink::RX_DEC);
    const bool to_all = takes() == of(ALL, 6) + of(OTHER, 6) + ip;
    air(data(ip, ALL, ME, 0x08, 0x42), ralink::RX_DEC);
    air(data(ip, OTHER, AP, 0x08, 0x42), ralink::RX_DEC);
    bytes_ strange = data(ip, ME, OTHER, 0x08, 0x42);
    memcpy(&strange[10], OTHER, 6), air(strange, ralink::RX_DEC);
    bytes_ part = data(ip, ME, OTHER, 0x08, 0x42);
    part[22] = 1, air(part, ralink::RX_DEC);
    bytes_ several = data(ip, ME, OTHER, 0x88, 0x42);
    several[HEAD] = 0x80, air(several, ralink::RX_DEC);
    air(data(ip, ME, OTHER, 0x08, 0x42), ralink::RX_DEC | ralink::RX_CRCERR);
    check(to_all && takes().empty(), "for all: yes. Our own echo, for others, from others, a part, several in one, damaged: no");
    std::vector<one> crowd;
    for (int i = 0; i < 9; i++) crowd.push_back({ data(bytes_{ 8, 0 } + bytes_(40 + (unsigned)i * 37, (u8)i), ME, OTHER, 0x08, 0x42), ralink::RX_DEC, 40 });
    arrives(parcel(crowd));
    int right = 0;
    for (int i = 0; i < 9; i++) right += takes() == mine + bytes_{ 8, 0 } + bytes_(40 + (unsigned)i * 37, (u8)i);
    listen();
    check(right == 9 && takes().empty(), "nine frames of different lengths in one parcel");
    sent.clear();
    bool same = true;
    for (unsigned k = 0; k <= 1500; k++) {
        const bytes_ body = bytes_{ 8, 0 } + bytes_(k, (u8)k);
        stick->SendFrame((of(OTHER, 6) + of(ME, 6) + body).data(), 12 + body.size());
        const bytes_ &f = sent.back();
        same &= sent.size() == k + 1 && f.size() == HEAD + 6 + body.size() && (f[1] & 0x41) == 0x41 && !memcmp(&f[16], OTHER, 6) && bytes_(f.begin() + HEAD + 6, f.end()) == body;
    }
    check(same && well_formed, "out: every length up to 1500, and never one that ends with a full packet of the USB");
    const auto number = [](const bytes_ &f) { return f[22] | f[23] << 8; };
    bool counted = chip_counts == 0;
    for (size_t k = 1; k < sent.size(); k++) counted &= number(sent[k]) == ((number(sent[k - 1]) + 16) & 0xffff);
    check(counted, "each frame has the next number from us, and not from the chip: it would give a repetition a new one");

    // ---- out again
    events = 0;
    air(head(0xc0, 0, ME, OTHER, OTHER) + bytes_{ 7, 0 }), stick->watch();
    const bool stays = stick->joined && !events;
    air(head(0xc0, 0, ME, AP, AP) + bytes_{ 7, 0 }), stick->watch();
    check(stays && !stick->joined && events == 1 && event == ether_event_deauth, "thrown out by its access point, and by nobody else");
    join(true), events = 0;
    for (int i = 0; i < 20; i++) ms += 900, air(beacon(AP, "a net", 6, true)), stick->watch();
    const bool still = stick->joined;
    ms += SILENT + 1, stick->watch();
    check(still && !stick->joined && events == 1, "ten seconds without a call: the access point is gone");

    // ---- another key from the access point, while there is traffic
    bool ok;
    join(true), stick->Control("txkey 0 %s", KEY);
    static bool numbered, too_early;
    static const bytes_ packet = of(AP, 6) + of(ME, 6) + ip;
    asked = [](u8 type, u8, u16 reg, u8 *, u16) {              // another task sends while this request is on its way: before the chip has it, and after the one before
        if (type & 0x80) return true;
        if (reg == IVEIV + 8) numbered = true;
        const size_t before = sent.size();
        stick->SendFrame(packet.data(), packet.size());
        too_early |= sent.size() > before;
        return true;
    };
    ok = stick->Control("txkey 0 %s", "ccmp:101112131415161718191a1b1c1d1e1f@0");
    asked = NULL, sent.clear();
    stick->SendFrame(packet.data(), packet.size());
    check(ok && numbered && !too_early && sent.size() == 1 && sent[0][1] & 0x40, "a new key for the two of us: nothing goes out between the key and its first number, or a number would be used twice");

    // ---- a request fails. Once, ten times, and then all of them
    join(true), stick->Control("txkey 0 %s", KEY), events = 0;
    static int fail, requests;
    asked = [](u8 type, u8 request, u16 reg, u8 *data, u16 n) {    // a chip that starts: it calls itself RT3070, and is ready with everything at once
        requests++;
        if (fail > 0) return fail--, false;
        if (fail < 0) return false;
        if (!(type & 0x80)) return true;
        const u32 v = request == USB_EEPROM_READ ? ~0u : reg == ralink::ASIC_VER_ID ? 0x30700201 : reg == ralink::SYS_CTRL ? +ralink::MCU_READY : reg == ralink::BBP_CSR_CFG ? 40 : 0;
        return memcpy(data, &v, n < 4 ? n : 4), true;
    };
    fail = 1;
    ok = stick->Control("rxkey2 0 %s", KEY) && !fail && !c->stuck();
    stick->watch();
    check(ok && c->ready && stick->joined && !events, "one request fails: it is asked again, and nobody notices");
    fail = 10;
    ok = !stick->Control("rxkey2 0 %s", KEY);                  // the access point has a new key for all, and it does not get into the chip
    for (int i = 0; i < 100 && !(events && c->ready); i++) ms += 1000, stick->watch();
    ok &= events == 1 && event == ether_event_disassoc && join(true) && stick->Control("txkey 0 %s", KEY) && stick->Control("rxkey1 0 %s", KEY);
    air(data(ip, ME, OTHER, 0x08, 0x42), ralink::RX_DEC);
    check(ok && takes() == mine + ip, "ten times in vain: the chip starts again, wpa_supplicant hears that the network is lost, and joins it again");
    fail = -1, requests = 0;
    stick->Control("rxkey2 0 %s", KEY);
    for (int i = 0; i < 1000; i++) ms += 1000, stick->watch();
    const int tried = requests;
    for (int i = 0; i < 1000; i++) ms += 1000, stick->watch();
    check(tried > 1 && tried < 5000 && requests == tried && !join(true), "all of them fail: it tries that some times, and then leaves it alone");

    // ---- a stick that still runs: net-boot-pi has loaded us over it
    static int off, resets, wide, anew;
    static bool in_time;
    static u8 tone, wants;
    asked = [](u8 type, u8 request, u16 reg, u8 *data, u16 n) {    // busy with what nobody has fetched, until it is reset
        u32 v = 0;
        if (!(type & 0x80)) {
            if (request == USB_RESET) resets++;
            if (n >= 4) memcpy(&v, data, 4);
            if (reg == ralink::WPDMA_GLO_CFG && !(v & (ralink::RX_DMA_EN | ralink::TX_DMA_EN))) off |= 1;
            if (reg == ralink::MAC_SYS_CTRL && !(v & (ralink::MAC_RX_EN | ralink::MAC_TX_EN))) off |= 2;
            if (reg == ralink::USB_DMA_CFG && !v) off |= 4;
            if (reg == ralink::FW_BASE && !resets) in_time = off == 7;
            if (reg == ralink::BBP_CSR_CFG) { wants = (u8)(v >> 8); if (!(v & ralink::BBP_CSR_READ) && wants == 24) tone = (u8)v; }
            if (reg == ralink::RF_CSR_CFG && v & ralink::RF_WRITE && (v >> 8 & 0x1f) == 30 && v & 0x80) anew++;
            if (reg == ralink::RF_CSR_CFG && v & ralink::RF_WRITE && (v >> 8 & 0x1f) == 24) wide = (int)(v & 0x3f);
            return true;
        }
        if (request == USB_EEPROM_READ) v = ~0u;
        else if (reg == ralink::ASIC_VER_ID) v = 0x30700201;
        else if (reg == ralink::SYS_CTRL) v = ralink::MCU_READY;
        else if (reg == ralink::WPDMA_GLO_CFG && resets < 2) v = ralink::RX_DMA_BUSY | ralink::RX_DMA_EN | ralink::TX_DMA_EN;
        else if (reg == ralink::BBP_CSR_CFG) v = wants != 55 || !tone ? 40 : wide < 17 ? 41 : 10;                   // the second tone is the louder one at first
        return memcpy(data, &v, n < 4 ? n : 4), true;
    };
    ok = c->start(ME);
    check(ok && in_time, "one that still runs is switched off before it gets its program, and starts although it stays busy until the reset");
    check(c->narrow == 16, "a second tone that is louder than the first does not end the search for the filter");
    anew = 0;
    check(c->tune(6) && anew == 1, "after a change of the channel the radio measures itself once");
    asked = NULL, c->bad = false, c->ready = true;

    // ---- a storm
    join(true), stick->Control("txkey 0 %s", KEY);
    unsigned came = 0;
    bool fits = true;
    for (int i = 0; i < storm; i++) {
        std::vector<one> some;
        for (unsigned k = chance(4) + 1; k--; ) {
            bytes_ f = chance(3) ? data(bytes_{ 8, 0 } + bytes_(chance(chance(8) ? 90 : 1700)), chance(2) ? ME : ALL, OTHER, chance(2) ? 0x88 : 0x08, 0x42) : beacon(chance(2) ? AP : OTHER, "a net", (int)chance(256), chance(2), chance(2));
            for (unsigned m = chance(4); m--; ) f[chance(chance(2) ? f.size() : f.size() < 60 ? f.size() : 60)] = (u8)chance(256);
            if (!chance(3)) f.resize(chance(f.size() + 1));
            some.push_back({ f, chance(4) ? (u32)ralink::RX_DEC | (chance(3) ? 0 : (u32)ralink::RX_L2PAD) : chance(1u << 31), (u8)chance(256) });
        }
        bytes_ b = parcel(some);
        if (!chance(3)) b[chance(2) ? chance(b.size()) : chance(20)] = (u8)chance(256);              // also its lengths
        if (!chance(4)) b.resize(chance(b.size() + 1));
        if (!chance(5000)) scans();
        arrives(b), listen();
        for (bytes_ e; !(e = takes()).empty(); came++) fits &= e.size() >= 14 && e.size() <= FRAME_BUFFER_SIZE;
        while ((r = found(&n))) fits &= n <= FRAME_BUFFER_SIZE && r->about.name_n <= 32 && r->about.list_n <= 600;
        if (!stick->joined) stick->watch(), join(true), stick->Control("txkey 0 %s", KEY);
    }
    char what[120];
    // ---- plugged in after the start
    stick_chip = NULL;
    static const TUSBEndpointDescriptor ways[] = { { 7, 5, 0x81, 2, 512, 0 }, { 7, 5, 1, 2, 512, 0 } };
    auto late = new Ralink(NULL);
    late->next_way = ways, late->ways = 2, said.clear();
    const bool quiet_first = late->Configure() && said.empty();
    delete late;
    const bool none = !stick_look();
    late = new Ralink(NULL), late->next_way = ways, late->ways = 2;
    check(quiet_first && none && late->Configure() && said.find("not there at the start") != std::string::npos, "a stick that comes when the chip on the board has the network already: the log says what to do");
    delete late, stick_chip = c;

    snprintf(what, sizeof what, "%d parcels, most of them broken: %u frames came through, none too long", storm, came);
    check(fits && came > (unsigned)storm / 10 && well_formed, what);
    return failed;
}
