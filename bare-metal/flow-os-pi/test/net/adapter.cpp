// A network adapter at the USB socket, on a normal computer: Circle's driver for it (lib/usb/usbcdcethernet.cpp), what it finds out when something is plugged in,
// the network behind it, and src/pi/net.cpp. The controller and the adapter are played here, packet by packet; router and visitors are those of net.cpp.
//     adapter [STORMS [SEED [talk]]]     so often somebody pulls it or its cable out at any moment, and plugs in another one
#define main other_main
#include "net.cpp"
#undef main
#include <circle/devicenameservice.h>
#include <circle/usb/usb.h>
#include <circle/usb/usbcdcethernet.h>
#include <circle/usb/usbdevice.h>
#include <circle/usb/usbdevicefactory.h>
#include <circle/usb/usbhcirootport.h>
#include <circle/usb/usbhostcontroller.h>
#include <circle/usb/usbstandardhub.h>

void pi_start(void);                                           // adapter-pi.cpp
const char *pi_line(void);
bool pi_link(const char **mac, const char **address);
bool pi_net(void);
bool pi_remote(void);

// ---------------------------------------------------------------- the adapter
enum { NEVER, ONCE, ALWAYS };                                  // does it say at its interrupt endpoint that the network cable went in or out?
struct adapter { unsigned vendor, product, way, packet; const char *mac; int tells; } it;            // way: which of its configurations is Ethernet; packet: 64 or 512 bytes
static bool cable_out, cable_told;                             // the network cable of the adapter; what it has said about it
static enum { SOUND, NOISE, ERRORS } bell;                     // what else comes from that endpoint: things that are not about the cable, or only errors
static unsigned bells;                                         // so often somebody asked there
static unsigned plug;                                          // that somebody touched the plug. Odd: it is in the socket
static unsigned configured, setting, filter;                   // what it was told
static struct { u8 b[4000]; unsigned n; } comes;               // of a frame from the Pi, so far
static struct { struct frame f; unsigned at; bool busy; } goes;
enum { WELL, SLOW, BREAKS, BREAKS_AND_GOES_ON };               // the frame to the Pi with this number: a pause in its middle; an error there, and then its rest or not
static unsigned how_it_goes, damaged_at, holds;
static u8 own[6];

static u8 hex(char c) { return (u8)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }
static void insert(const struct adapter &a)
{
    it = a, plug += 1 + (plug & 1);
    configured = setting = filter = comes.n = holds = bells = 0, goes.busy = false, cable_told = false;
    if (strlen(a.mac) == 12) for (int i = 0; i < 6; i++) own[i] = (u8)(hex(a.mac[2 * i]) << 4 | hex(a.mac[2 * i + 1]));
}

static unsigned descriptor(u8 *to, unsigned type, unsigned index)                      // what it says about itself
{
    if (type == DESCRIPTOR_DEVICE) {
        const u8 d[] = { 18, 1, 0, 2, 0, 0, 0, 64, (u8)it.vendor, (u8)(it.vendor >> 8), (u8)it.product, (u8)(it.product >> 8), 0, 1, 1, 2, 0, 3 };
        memcpy(to, d, sizeof d);
        return sizeof d;
    }
    if (type == DESCRIPTOR_CONFIGURATION && index != it.way) { // a mode of its maker, which nobody else knows
        const u8 d[] = { 9, 2, 32, 0, 1, (u8)(index + 1), 0, 0x80, 50, 9, 4, 0, 0, 2, 255, 255, 0, 0, 7, 5, 0x81, 2, (u8)it.packet, (u8)(it.packet >> 8), 0, 7, 5, 2, 2, (u8)it.packet, (u8)(it.packet >> 8), 0 };
        memcpy(to, d, sizeof d);
        return sizeof d;
    }
    if (type == DESCRIPTOR_CONFIGURATION) {
        const u8 d[] = { 9, 2, 80, 0, 2, (u8)(index + 1), 0, 0x80, 50, 9, 4, 0, 0, 1, 2, 6, 0, 0, 5, 36, 0, 16, 1, 5, 36, 6, 0, 1, 13, 36, 15, 3, 0, 0, 0, 0, 0xea, 5, 0, 0, 0, 7, 5, 0x83, 3, 16, 0, 8,
            9, 4, 1, 0, 0, 10, 0, 0, 0, 9, 4, 1, 1, 2, 10, 0, 0, 0, 7, 5, 0x81, 2, (u8)it.packet, (u8)(it.packet >> 8), 0, 7, 5, 2, 2, (u8)it.packet, (u8)(it.packet >> 8), 0 };
        static_assert(sizeof d == 80);
        memcpy(to, d, sizeof d);
        return sizeof d;
    }
    if (type != DESCRIPTOR_STRING || index > 3) return 0;
    if (!index) return memcpy(to, "\4\3\x09\x04", 4), 4;
    const char *s = index == 1 ? "Somebody" : index == 2 ? "Adapter" : it.mac;
    unsigned n = 0;
    for (; s[n]; n++) to[2 + 2 * n] = (u8)s[n], to[3 + 2 * n] = 0;
    to[0] = (u8)(2 + 2 * n), to[1] = 3;
    return 2 + 2 * n;
}

// Connections from before a new address still count with the old one, until they give up. Whoever gets such a frame throws it away
static u32 before[64];
static unsigned moves;                                         // so often the Pi got a new address
static bool too_old(const u8 *b)
{
    const unsigned h = (b[14] & 15) * 4, n = g16(b + 16) - h;
    if (g16(b + 12) != 0x800 || b[23] != IPPROTO_TCP || !folded(sum(b + 14 + h, n, sum(b + 26, 8, b[23] + n)))) return false;
    for (u32 old : before) if (old && !folded(sum(b + 14 + h, n, sum(b + 30, 4, b[23] + n + (old >> 16) + (old & 0xFFFF))))) return true;
    return false;
}

static unsigned glued;                                         // frames without an end
static void packet_from_pi(const u8 *from, unsigned n)
{
    if (configured != it.way + 1 || !setting) stop("a frame comes before the adapter was told to work");
    if (comes.n + n > sizeof comes.b) stop("frames to the adapter never end");
    memcpy(comes.b + comes.n, from, n), comes.n += n;
    if (n == it.packet) return;                                // there is more to come
    if (comes.n > 1514) glued++;
    else if (comes.n && !cable_out && !too_old(comes.b)) add(from_pi, comes.b, comes.n);
    comes.n = 0;
}

// ---------------------------------------------------------------- the controller
class Host : public CUSBHostController
{
public:
    Host(void) : CUSBHostController(TRUE) { }
    boolean Initialize(boolean) override { return TRUE; }

    boolean SubmitBlockingRequest(CUSBRequest *r, unsigned) override
    {
        CUSBDevice *d = r->GetEndpoint()->GetDevice();
        const unsigned mine = of;                              // plugged in like this when the device was made
        r->SetStatus(0);
        for (unsigned n = rnd(4); n && alive(d, mine); n--) CScheduler::Get()->Yield();                 // others have their turn
        if (!alive(d, mine)) return r->SetUSBError(USBErrorAborted), FALSE;
        if (r->GetEndpoint()->GetType() == EndpointTypeControl) {
            const int n = message(r);
            if (n < 0) return r->SetUSBError(USBErrorStall), FALSE;
            r->SetResultLen((u32)n);
        } else {
            const u8 *from = (const u8 *)r->GetBuffer();
            unsigned left = r->GetBufLen();
            if (r->GetEndpoint()->IsDirectionIn()) stop("only frames to the adapter wait like this");
            do {
                const unsigned n = left < it.packet ? left : it.packet;
                packet_from_pi(from, n);
                from += n, left -= n;
                if (one_in(8)) CScheduler::Get()->Yield();     // in the middle of a frame, too
                if (!alive(d, mine)) return r->SetUSBError(USBErrorAborted), FALSE;
            } while (left);
            r->SetResultLen(r->GetBufLen());
        }
        r->SetStatus(1);
        return TRUE;
    }

    boolean SubmitAsyncRequest(CUSBRequest *r, unsigned) override
    {
        CUSBRequest *&there = r->GetEndpoint()->GetType() == EndpointTypeInterrupt ? listens : waits;
        if (there) stop("two requests at the same time for one end of the adapter");
        if (!alive(r->GetEndpoint()->GetDevice(), of)) return r->SetStatus(0), r->SetUSBError(USBErrorAborted), FALSE;
        there = r;
        if (there == waits) got = 0; else bells++;
        return TRUE;
    }

    void CancelDeviceTransactions(CUSBDevice *d) override { d->SetRemoved(), abort(); }
    void abort(void) { if (waits) end(0); if (listens) ring(0, 0, USBErrorAborted); }

    void ring(const u8 *what, unsigned n, TUSBError error = USBErrorUnknown)            // something comes from the interrupt endpoint. No bytes: an error
    {
        CUSBRequest *r = listens;
        listens = 0;
        r->SetStatus(n > 0);
        if (n > r->GetBufLen()) stop("there is no room for what the adapter says");
        if (n) memcpy(r->GetBuffer(), what, n), r->SetResultLen(n); else r->SetUSBError(error);
        r->CallCompletionRoutine();
    }
    void say_cable(void)
    {
        if (!listens || configured != it.way + 1 || !one_in(20)) return;
        const u8 cable[] = { 0xA1, 0, !cable_out, 0, 0, 0, 0, 0 };
        const u8 speed[] = { 0xA1, 0x2A, 0, 0, 0, 0, 8, 0, 0, 0xCA, 0x9A, 0x3B, 0, 0xCA, 0x9A, 0x3B }, rest[] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        const u8 wrong[] = { 0xA1, 0, cable_out, 0, 0, 0, 0 };
        if (bell == ERRORS) ring(0, 0);
        else if (bell == NOISE && one_in(2)) {
            if (one_in(4)) ring(0, 0);
            else if (one_in(3)) ring(speed, 16);
            else if (one_in(2)) ring(rest, 8);                 // the second half of the one above, from an endpoint with small packets
            else ring(wrong, 1 + rnd(7));                      // cut off, and it would be wrong
        } else if (it.tells == ALWAYS || (it.tells == ONCE && cable_told != cable_out)) cable_told = cable_out, ring(cable, 8);
    }

    void step(void)                                            // an interrupt: some packets have come from the adapter
    {
        if ((waits || listens) && of != plug) abort();
        say_cable();
        if (cable_out) to_pi.count = 0;                        // nobody gets these
        for (unsigned k = 1 + rnd(40); k && waits && of == plug && configured == it.way + 1 && setting; k--) {
            if (!goes.busy && take(to_pi, &goes.f)) {
                goes.busy = true, goes.at = 0;
                if (!(goes.f.b[0] & 1)) memcpy(goes.f.b, own, 6);
                if (how_it_goes == SLOW) holds = 1 + rnd(20);
            }
            const unsigned n = goes.f.n - goes.at < it.packet ? goes.f.n - goes.at : it.packet;
            if (!goes.busy || (goes.at && holds && holds--)) {
                if (waits->IsCompleteOnNAK()) end(1);
                return;
            }
            if (how_it_goes >= BREAKS && goes.at >= damaged_at) {
                goes.busy = how_it_goes == BREAKS_AND_GOES_ON, how_it_goes = WELL;
                end(0);
                return;
            }
            if (got + n > waits->GetBufLen()) { end(0); return; }                      // more than it wanted: "babble"
            memcpy((u8 *)waits->GetBuffer() + got, goes.f.b + goes.at, n);
            got += n, goes.at += n;
            if (n < it.packet) goes.busy = false;              // an empty one, if the frame ends with a full one
            if (n < it.packet || got == waits->GetBufLen()) end(1);
        }
    }
    unsigned of = 0;                                           // see above
    CUSBRequest *waits = 0, *listens = 0;                      // for a frame, and for news about the cable

private:
    unsigned got = 0;
    bool alive(CUSBDevice *d, unsigned mine) { return !d->IsRemoved() && mine == plug && plug & 1; }
    void end(int status)
    {
        CUSBRequest *r = waits;
        waits = 0;
        r->SetStatus(status);
        if (status) r->SetResultLen(got); else r->SetUSBError(USBErrorAborted);
        r->CallCompletionRoutine();
    }
    int message(CUSBRequest *r)                                // to its first end. -1: it does not know that
    {
        const TSetupData s = *r->GetSetupData();
        if (s.bmRequestType == REQUEST_IN && s.bRequest == GET_DESCRIPTOR) {
            u8 all[256];
            const unsigned has = descriptor(all, s.wValue >> 8, s.wValue & 255), n = has < s.wLength ? has : s.wLength;
            memcpy(r->GetBuffer(), all, n);
            return has ? (int)n : -1;
        }
        if (s.bmRequestType == REQUEST_OUT && s.bRequest == SET_ADDRESS) return 0;
        if (s.bmRequestType == REQUEST_OUT && s.bRequest == SET_CONFIGURATION) return configured = s.wValue, 0;
        if (s.bmRequestType == (REQUEST_OUT | REQUEST_TO_INTERFACE) && s.bRequest == SET_INTERFACE && s.wIndex == 1) return setting = s.wValue, 0;
        if (s.bmRequestType == (REQUEST_OUT | REQUEST_CLASS | REQUEST_TO_INTERFACE) && s.bRequest == 0x43 && !s.wIndex) return filter = s.wValue, 0;
        return -1;
    }
};
static Host *host;

// Interrupts between any two lines of the driver: the compiler calls this at each branch of it (adapter.sh)
extern "C" void __sanitizer_cov_trace_pc(void)
{
    if (!host || critical || interrupt || !one_in(3)) return;
    interrupt = true, host->step(), interrupt = false;
}

class Wires : public CTask                                     // and at all other times
{
    void Run(void) override
    {
        for (;; CScheduler::Get()->Yield()) interrupt = true, host->step(), interrupt = false;
    }
};

// ---------------------------------------------------------------- the socket
class Port : public CUSBHCIRootPort                            // as lib/usb/dwhcirootport.cpp
{
public:
    boolean ReScanDevices(void) override { return FALSE; }
    boolean RemoveDevice(void) override { return FALSE; }
    void HandlePortStatusChange(void) override
    {
        if (host->of == plug) return;
        if (m_device) host->CancelDeviceTransactions(m_device);
        delete m_device;
        m_device = 0;
        host->of = plug;
        if (!(plug & 1)) return;
        m_device = new CUSBDevice(host, it.packet == 512 ? USBSpeedHigh : USBSpeedFull, this);
        if (m_device->Initialize() && m_device->Configure()) return;
        delete m_device;
        m_device = 0;
    }
    CUSBDevice *m_device = 0;
};
static Port *port_;

class Ports : public CTask                                     // as in src/pi/usb.cpp
{
    void Run(void) override { for (;; CScheduler::Get()->MsSleep(50)) port_->HandlePortStatusChange(); }
};

CUSBFunction *CUSBDeviceFactory::GetDevice(CUSBFunction *f, CString *name)
{
    CUSBFunction *is = name->Compare("int2-6-0") ? 0 : new CUSBCDCEthernetDevice(f);
    delete name;
    return is;
}
void CLogger::WriteV(const char *from, TLogSeverity how, const char *fmt, va_list a)
{
    char s[300];
    vsnprintf(s, sizeof s, fmt, a);
    Write(from, how, "%s", s);
}
// Requests come from the normal memory, so the sanitizer sees whoever takes one that is gone
CClassAllocator::CClassAllocator(size_t n, unsigned, const char *) : m_nObjectSize(n) { }
CClassAllocator::CClassAllocator(size_t n, unsigned, unsigned, const char *) : m_nObjectSize(n) { }
void *CClassAllocator::Allocate(void) { return get(m_nObjectSize); }
void CClassAllocator::Free(void *p) { put(p); }
void CClassAllocator::Extend(unsigned, unsigned) { }

void CUSBStandardHub::HandlePortStatusChange(void) { }
boolean CUSBStandardHub::RemoveDeviceAt(unsigned) { return FALSE; }

// ---------------------------------------------------------------- the driver alone
static CNetDevice *driver(void)                                // the one that is there, when the Pi has got to know it
{
    for (int i = 0; i < 600; i++) {
        round();
        if (CNetDevice *d = CNetDevice::GetNetDevice(NetDeviceTypeEthernet)) if (host->of == plug) return d;
    }
    return 0;
}
static CNetDevice *insert_and_see(const struct adapter &a) { insert(a); return driver(); }
static void pull(void) { plug += plug & 1; rounds(200); }

static u8 pattern(unsigned n, unsigned i) { return (u8)(i < 12 ? 2 : n * 31 + i * 7 + (i >> 8)); }
static struct frame frame_of(unsigned n) { struct frame f = { n, { } }; for (unsigned i = 0; i < n; i++) f.b[i] = pattern(n, i); return f; }
static bool same(const u8 *b, unsigned n) { for (unsigned i = 12; i < n; i++) if (b[i] != pattern(n, i)) return false; return true; }

static bool hear(CNetDevice *d, u8 *to, unsigned *n, unsigned ms = 300)
{
    for (; ms; ms--) {
        if (d->ReceiveFrame(to, n)) return true;
        round();
    }
    return false;
}

static void well(const char *what) { printf("ok %s\n", what); fflush(0); }

static const struct adapter realtek = { 0x0BDA, 0x8156, 2, 64, "00e04c680a0b", ALWAYS };       // as the lsusb of a real one says it, in small letters
static const struct adapter qemu = { 0x0525, 0xA4A2, 1, 64, "525400123457", ONCE };
static const struct adapter plain = { 0x1234, 0x5678, 0, 512, "02AbCdEf0123", NEVER };

static void known_adapters(void)
{
    doing = "the ways of an adapter";
    for (const struct adapter &a : { realtek, qemu, plain }) {
        CNetDevice *d = insert_and_see(a);
        if (!d) stop("the Pi does not know this adapter", a.mac);
        if (configured != a.way + 1 || setting != 1) stop("it was not told to be Ethernet", a.mac);
        if (filter != 14) stop("it was not told to take the frames for all", a.mac);
        u8 mac[6];
        d->GetMACAddress()->CopyTo(mac);
        if (memcmp(mac, own, 6)) stop("the address of the Pi is not the one of the adapter", a.mac);
        if (!CDeviceNameService::Get()->GetDevice("ueth1", FALSE)) stop("nobody can find it by its name");
        pull();
        if (driver() || CDeviceNameService::Get()->GetDevice("ueth1", FALSE)) stop("it was pulled out, and is still there");
    }
    well("three kinds of adapters: the right one of their ways, and the own address, in small and in large letters");
    for (const char *mac : { "", "00e04c680a0", "00e04c680a0g", "00e04c 80a0b", "hello, world" }) {
        struct adapter a = realtek;
        a.mac = mac;
        if (insert_and_see(a)) stop("an adapter with this address was taken:", mac);
        pull();
    }
    well("an address that is none: the adapter is not taken");
}

static bool says(CNetDevice *d, bool up)                       // within a second
{
    for (int i = 0; i < 1000; i++, round()) if (!!d->IsLinkUp() == up) return true;
    return false;
}

static void its_cable(void)
{
    doing = "the cable of an adapter";
    for (const struct adapter &a : { realtek, qemu }) {
        CNetDevice *d = insert_and_see(a);
        if (!d || !says(d, true)) stop("there is a cable, and the driver says no", a.mac);
        for (int i = 0; i < 20; i++) {
            cable_out = !cable_out;
            if (!says(d, !cable_out)) stop(cable_out ? "the cable was pulled out, and the driver does not know" : "the cable is in again, and the driver does not know", a.mac);
            bell = i % 2 ? NOISE : SOUND;
            for (int k = 0; k < 500; k++, round()) if (!!d->IsLinkUp() == cable_out) stop("the driver takes something else for news about the cable", a.mac);
        }
        bell = SOUND, pull();
        cable_out = true;                                      // it is plugged in without a cable
        d = insert_and_see(a);
        if (!d || !says(d, false)) stop("an adapter without a cable, and the driver says that there is one", a.mac);
        bell = ERRORS, rounds(4000);
        if (!d->IsLinkUp()) stop("nobody can say any more whether there is a cable. Then it has to try", a.mac);
        const unsigned asked = bells;
        rounds(1000);
        if (bells != asked) stop("that endpoint only has errors, and the driver goes on asking there", a.mac);
        cable_out = false, bell = SOUND, pull();

        d = insert_and_see(a);
        for (int i = 0; i < 100; i++) {                        // one now and then: a cheap cable, or a motor that starts nearby
            rounds(3000);
            if (host->listens) interrupt = true, host->ring(0, 0), interrupt = false;
        }
        cable_out = true;
        if (!d || !says(d, false)) stop("single errors, far apart, and the driver does not listen any more", a.mac);
        plug++;                                                // and then all of it is pulled out: it does not get a cable by that
        for (int i = 0; i < 200; i++, round()) if (CNetDevice::IsNetDevice(d) && d->IsLinkUp()) stop("an adapter without a cable is pulled out, and the driver says that there is one", a.mac);
        cable_out = false;
    }
    CNetDevice *d = insert_and_see(plain);
    cable_out = true;
    if (!d || says(d, false)) stop("this adapter never tells about its cable, and the driver believes that there is none");
    cable_out = false, pull();
    well("the network cable of the adapter goes out and in: the driver knows it, whatever else comes from there, and does without if nothing does");
}

static void each_length(unsigned packet)
{
    char s[200];
    doing = packet == 64 ? "packets of 64 bytes" : "packets of 512 bytes";
    struct adapter a = realtek;
    a.packet = packet;
    CNetDevice *d = insert_and_see(a);
    if (!d) stop("the Pi does not know this adapter");
    static ALIGN(64) u8 b[FRAME_BUFFER_SIZE];
    static struct frame f;
    unsigned n;
    char length[20];
    for (unsigned l = 60; l <= 1514; l++) {
        snprintf(length, sizeof length, "%u bytes", l);
        f = frame_of(l), memcpy(b, f.b, l);
        if (!d->SendFrame(b, l)) stop("the driver does not send", length);
        if (glued || comes.n) stop("the adapter waits for the end of a frame of", length);
        if (!take(from_pi, &f) || f.n != l || !same(f.b, l) || from_pi.count) stop("another frame leaves the adapter:", length);
        how_it_goes = l % 3 ? WELL : SLOW;                     // the adapter takes its time in the middle
        add(to_pi, frame_of(l).b, l);
        if (!hear(d, b, &n) || n != l || !same(b, l)) stop("another frame comes to the Pi:", length);
        if (l % 7 == 0) {                                      // several, one right after the other
            for (unsigned k = 0; k < 5; k++) add(to_pi, frame_of(l + k * 64 > 1514 ? 64 : l + k * 64).b, l + k * 64 > 1514 ? 64 : l + k * 64);
            for (unsigned k = 0; k < 5; k++) {
                const unsigned want = l + k * 64 > 1514 ? 64 : l + k * 64;
                if (!hear(d, b, &n) || n != want || !same(b, want)) stop("five frames do not come one after the other", length);
            }
        }
    }
    how_it_goes = WELL;
    if (hear(d, b, &n, 50)) stop("a frame comes that nobody has sent");
    snprintf(s, sizeof s, "each length from 60 to 1514 in packets of %u bytes, to the adapter and from it, also with a pause in the middle", packet);
    well(s);

    unsigned lost = 0, rests = 0;
    for (unsigned i = 0; i < 1500; i++) {                      // an error in the middle of one, then one that is well
        const unsigned l = packet + rnd(1515 - packet);
        how_it_goes = BREAKS + rnd(2), damaged_at = 1 + rnd(l / packet * packet);
        add(to_pi, frame_of(l).b, l);
        if (hear(d, b, &n, 150)) {
            if (n >= FRAME_BUFFER_SIZE || (n == l && same(b, l))) stop("a damaged frame comes as a whole one");
            rests++;
        } else lost++;
        how_it_goes = WELL;
        const unsigned next = 60 + rnd(1455);
        add(to_pi, frame_of(next).b, next);
        if (!hear(d, b, &n) || n != next || !same(b, next)) stop("after a damaged frame the next one does not come as it is");
    }
    if (!lost || !rests) stop("this test does not break frames");
    static struct frame large;
    for (unsigned l : { 1515u, 1535u, 1536u, 1599u, 1600u }) {      // longer than Ethernet has them
        large = frame_of(l);
        add(to_pi, large.b, l);
        if (hear(d, b, &n, 50) && n >= FRAME_BUFFER_SIZE) stop("a frame has more bytes than there is room");
    }
    add(to_pi, b, 0);
    if (hear(d, b, &n, 50)) stop("an empty packet is no frame");
    add(to_pi, frame_of(100).b, 100);
    if (!hear(d, b, &n) || n != 100 || !same(b, 100)) stop("after frames that are too long a good one does not come");
    snprintf(s, sizeof s, "1500 frames with an error in the middle, frames that are too long, and an empty one: the next one comes as it is (packets of %u bytes)", packet);
    well(s);
    pull();
}

// One that never ends its frames: the rest of the room is for nobody
static void endless_ones(void)
{
    doing = "an adapter without ends";
    CNetDevice *d = insert_and_see(plain);
    if (!d) stop("the Pi does not know this adapter");
    static ALIGN(64) u8 b[FRAME_BUFFER_SIZE];
    unsigned n;
    static struct frame f;
    for (int i = 0; i < 300; i++) {
        f = frame_of(1536), f.b[0] = 2;
        add(to_pi, f.b, 1536);
        round();
        goes.busy = goes.busy && goes.at < 1536;               // the empty packet at the end is missing: the next frame hangs on to it
        while (d->ReceiveFrame(b, &n)) if (n >= FRAME_BUFFER_SIZE) stop("more bytes than there is room");
    }
    to_pi.count = 0, goes.busy = false;
    pull();
    well("frames that hang together: nothing gets written beyond the room for one");
}

// ---------------------------------------------------------------- with everything behind it
static char last_told[200];
static unsigned addresses_told;
void told(const char *line) { addresses_told += !!strstr(line, "this Pi is"); snprintf(last_told, sizeof last_told, "%s", line); if (talk) printf("  [%8.3f] %s\n", now / 1e6, line); }
void web_of(CNetSubSystem *n) { net = n; new Web(n); }

static struct adapter another(void)                            // each time a new one
{
    static char macs[4][13];
    static unsigned k;
    static const char *digits[] = { "0123456789abcdef", "0123456789ABCDEF" };
    char *mac = macs[++k % 4];
    snprintf(mac, 13, "0200%02x%02x0000", k & 255, k >> 8 & 255);
    for (int i = 8; i < 12; i++) mac[i] = digits[k % 2][i == 11 ? 4 + rnd(12) : rnd(16)];       // ...3 is somebody else, for the router
    struct adapter a = one_in(2) ? realtek : one_in(2) ? qemu : plain;
    a.mac = mac, a.packet = one_in(2) ? 64 : 512;
    before[moves++ % 64] = offered;                            // not "address": a visitor who still knows an older one has set that back
    offered = address = 0x0A000078 + k % 60;
    return a;
}

static void must_work(const char *what)                        // the last adapter is in the socket: the Pi has its address, says so, and gives a page
{
    const char *mac = "", *is = "";
    char want[2][40];
    snprintf(want[0], sizeof want[0], "%02x:%02x:%02x:%02x:%02x:%02x", own[0], own[1], own[2], own[3], own[4], own[5]);
    snprintf(want[1], sizeof want[1], "%u.%u.%u.%u", address >> 24, address >> 16 & 255, address >> 8 & 255, address & 255);
    unsigned i = 0;
    for (; i < 40000 && !(pi_link(&mac, &is) && !strcmp(mac, want[0]) && !strcmp(is, want[1])); i++) round();
    if (i == 40000) stop(what, *is ? "it keeps the address of the one before" : "no address after 40 s");
    if (!pi_net()) stop(what, "there is an address, and nobody gets the network");
    if (const char *wrong = visit(1 + rnd(8000), 20)) stop(what, wrong);
    rounds(300);
    if (!strstr(pi_line(), "ETHERNET: ") || !strstr(pi_line(), want[1])) stop("the line on the screen says", pi_line());
}

static void soon(const char *what)                             // an address
{
    const char *mac, *is = "";
    char s[80];
    unsigned ms = 0;
    for (; ms < 40000 && !(pi_link(&mac, &is) && *is); ms++) round();
    snprintf(s, sizeof s, "an address only %u ms after the cable was in", ms);
    if (ms > 2500) stop(what, s);
}

static void whole_system(unsigned storms)
{
    doing = "the whole network";
    pi_start();
    if (pi_remote()) stop("the start of the Pi waits for ssh, and Wi-Fi and speech come after it");
    rounds(2000);
    if (!pi_remote()) stop("ssh does not start");
    const char *mac, *is;
    if (pi_link(&mac, &is) || *mac || *is || strstr(pi_line(), "ETHERNET") || pi_net()) stop("there is no adapter, and the Pi speaks of one");
    struct adapter tells = another();
    if (tells.tells == NEVER) tells.tells = ALWAYS;
    cable_out = true, insert(tells);
    rounds(5600 + rnd(700));
    if (pi_link(&mac, &is) || *is || pi_net()) stop("the adapter has no cable yet, and the Pi speaks of a network");
    if (!strstr(pi_line(), "NO CABLE")) stop("the line on the screen says", pi_line());
    cable_out = false;
    soon("the first adapter:");
    must_work("the first adapter:");
    rounds(2000);
    if (!strstr(last_told, "ethernet: this Pi is http://10.0.0.") || addresses_told != 1) stop("the log says", last_told);
    well("an adapter comes later, and its cable later still: soon an address from the router, the line on the screen, the log, and a page");
    plug++, rounds(1000);
    if (pi_link(&mac, &is) || strcmp(last_told, "ethernet: not connected")) stop("it was pulled out, and the log says", last_told);
    if (!strstr(pi_line(), "NO ADAPTER") && !strstr(pi_line(), "ETHERNET: 10.")) stop("the line on the screen says", pi_line());
    const unsigned asked = asked_first;
    plug++, configured = setting = 0;                          // the same one again, after a second
    must_work("the same adapter again:");
    if (asked_first != asked) stop("the same adapter, after a second, and it asks for an address again");
    well("pulled out for a second: the log says so, and with the same one the address stays");
    insert(another());
    must_work("another one at once:");
    if (asked_first == asked) stop("another adapter, and it did not ask for an address");
    well("another one, faster than anybody looks: a new address");
    tells = another();
    if (tells.tells == NEVER) tells.tells = ALWAYS;
    insert(tells);
    must_work("one that tells about its cable:");
    const unsigned had = asked_first;
    cable_out = true, rounds(1200);
    if (pi_link(&mac, &is) || strcmp(last_told, "ethernet: not connected")) stop("its cable is out, and the log says", last_told);
    if (!strstr(pi_line(), "NO CABLE") && !strstr(pi_line(), "ETHERNET: 10.")) stop("the line on the screen says", pi_line());
    cable_out = false;
    must_work("the cable is in again:");
    if (asked_first != had) stop("the cable was out for a second, and it asks for an address again");
    cable_out = true, rounds(6000);
    if (!strstr(pi_line(), "NO CABLE")) stop("the line on the screen says", pi_line());
    before[moves++ % 64] = offered;
    offered = address = address + 1;                           // the cable leads to another network
    cable_out = false;
    must_work("the cable leads to somewhere else:");
    if (asked_first == had) stop("the cable was out for six seconds, and it did not ask for an address");
    well("the network cable pulled out of the adapter: the log and the screen say so, and after some seconds without it there is a new address");
    for (unsigned wait : { 1000u, 7000u, 25000u, 70000u }) {
        pull();
        tells.mac = another().mac, cable_out = true, insert(tells);
        rounds(wait);
        if (pi_link(&mac, &is) || *is) stop("there is no cable, and the Pi speaks of a network");
        cable_out = false;
        soon("a cable that comes later:");
        must_work("a cable that comes later:");
    }
    well("other adapters without a cable, which comes after 1 to 70 seconds: soon there is an address");
    pull();
    loss = 100;                                                // the router does not answer, and it is pulled out while the Pi asks for an address
    insert(another()), rounds(3000);
    pull(), rounds(20000);
    loss = 0;
    const unsigned lines = dhcp_says;
    rounds(120000);
    if (dhcp_says != lines) stop("there is no adapter, and the Pi goes on asking for an address, with a line in the log each time");
    insert(another());
    must_work("an adapter comes again:");
    well("nobody asks for an address without an adapter");

    for (unsigned wait : { 6000u, 15500u }) {                  // the router does not answer when the Pi wants more time, and just then the cable moves to another network
        renew = 20, rebind = 3000, strange_net = true;
        tells = another(), tells.tells = ALWAYS;
        insert(tells);
        must_work("before it wants more time:");
        const unsigned more = asked_more, first = asked_first;
        for (int i = 0; i < 40000 && asked_more == more; i++) round();
        if (asked_more == more) stop("it does not ask for more time");
        cable_out = true, rounds(wait);
        before[moves++ % 64] = offered;
        offered = address = address + 1;
        renew = rebind = 0, strange_net = false, cable_out = false;
        must_work("the cable moved while it asked for more time:");
        if (asked_first == first) stop("the cable moved while it asked for more time, and it keeps the address");
    }
    well("the cable leads to somewhere else just when the Pi asks for more time: a new address");

    for (unsigned i = 0; i < 40; i++) must(visit());
    peace(200);
    normal = peak = live;
    unsigned on_its_way = 0;
    for (unsigned i = 0; i < storms; i++) {
        static Visitor v[4];
        for (int k = 0; k < 4; k++) v[k] = Visitor(), v[k].start(rnd(8000)), visitors[k] = &v[k];
        for (unsigned n = 1 + rnd(4); n; n--) {
            chaos = one_in(2);
            rounds(rnd(30));
            chaos = false;
            if (one_in(3)) for (int k = 0; k < 300 && !comes.n && !goes.busy; k++) round();        // the worst moment
            on_its_way += comes.n || goes.busy;
            cable_out = one_in(3);                             // and somebody plays with its cable, too
            if (one_in(3) || !(plug & 1)) insert(another());
            else {
                plug++;
                rounds(one_in(2) ? rnd(100) : rnd(5000));
                if (one_in(3)) continue;
                insert(another());
            }
        }
        for (Visitor *&w : visitors) w = 0;
        cable_out = false;
        if (!(plug & 1)) insert(another());
        char s[60];
        snprintf(s, sizeof s, "storm %u:", i);
        must_work(s);
        if (glued) stop(s, "two frames hang together");
        if (!CDeviceNameService::Get()->GetDevice("ueth1", FALSE) || CDeviceNameService::Get()->GetDevice("ueth2", FALSE)) stop(s, "its name was not given back");
    }
    memory_is_back();
    char s[200];
    snprintf(s, sizeof s, "%u storms, pulled out %u times while a frame was on its way: each time the last adapter works, and all memory is back", storms, on_its_way);
    if (on_its_way < storms / 4) stop("this test does not find the moment");
    well(s);
}

int main(int n, char **a)
{
    talk = n > 3;
    dice = (u64)(n > 2 ? atoi(a[2]) : 1) * 0x9E3779B97F4A7C15ull + 1;
    new CDeviceNameService;
    new CScheduler;
    CScheduler::Get()->RegisterTaskTerminationHandler(task_ends);
    CUSBRequest::InitAllocator(1);
    host = new Host, port_ = new Port;
    new Wires;
    new Ports;
    known_adapters();
    its_cable();
    each_length(64);
    each_length(512);
    endless_ones();
    whole_system(n > 1 ? (unsigned)atoi(a[1]) : 100);
    return 0;
}
