// Circle's network code on a normal computer: ARP, IP, TCP, UDP, DHCP, sockets, tasks and the web server, as they run in the Pi, but under
// the sanitizers and in a time of their own. At the other end of the cable: a router, visitors, and somebody who means harm.
//   net known              one by one: what stopped the system once, or broke a page, or cost memory for good
//   net SECONDS [SEED]     anything, by chance; after each attack a visitor must get his page and all memory must be back
#include <circle/logger.h>
#include <circle/net/dnsclient.h>
#include <circle/net/httpdaemon.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/timer.h>
#include <circle/util.h>
#include "fiber.h"

extern "C" {
int printf(const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int snprintf(char *, size_t, const char *, ...);
int fflush(void *);
void *malloc(size_t);
void *aligned_alloc(size_t, size_t);
size_t malloc_usable_size(void *);
void free(void *);
void _exit(int) NORETURN;
int fork(void);
char *getenv(const char *);
int waitpid(int, int *, int);
unsigned alarm(unsigned);
long time(long *);
int __lsan_do_recoverable_leak_check(void);
}

extern "C" const char *__asan_default_options(void) { return "exitcode=99"; }       // so that known() can tell this end from one by stop()
extern "C" const char *__ubsan_default_options(void) { return "exitcode=99"; }

// ---------------------------------------------------------------- chance, time and interrupts
static u64 dice = 88172645463325252ull, now = 1000000;         // now: microseconds
static bool talk, chaos;                                       // chaos: interrupts come at any moment
static unsigned dhcp_says;                                     // lines in the log
static const char *doing = "";

static u32 rnd(u32 n) { dice ^= dice << 13; dice ^= dice >> 7; dice ^= dice << 17; return (u32)(dice >> 20) % n; }
static bool one_in(u32 n) { return rnd(n) == 0; }

static void NORETURN stop(const char *what, const char *more = "", unsigned line = 0)
{
    printf("FAILED %s: %s %s", doing, what, more);
    if (line) printf(" line %u", line);
    printf("\n");
    fflush(0);
    _exit(1);
}

struct alarm { u64 at; TKernelTimerHandler *run; void *param, *context; unsigned id; };
static struct alarm alarms[20000];
static unsigned alarm_count, alarm_id, critical;
static bool interrupt;

static void ring(void)
{
    interrupt = true;
    for (unsigned i = 0; i < alarm_count; ) {
        if (alarms[i].at > now) { i++; continue; }
        struct alarm a = alarms[i];
        alarms[i] = alarms[--alarm_count];
        a.run(a.id, a.param, a.context);
        i = 0;
    }
    interrupt = false;
}

static void pass(unsigned us) { now += us; ring(); }

static void maybe_interrupt(void)
{
    if (chaos && !critical && !interrupt && one_in(300)) pass(rnd(20000));
}

// With -finstrument-functions (build.sh: MORE=...) an interrupt can come at the begin and at the end of every function, too. Takes twice the time
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_enter(void *, void *)
{
    static bool busy;
    if (!chaos || busy || critical || interrupt) return;
    busy = true;
    if (one_in(20000)) pass(rnd(20000));
    busy = false;
}
extern "C" __attribute__((no_instrument_function)) void __cyg_profile_func_exit(void *a, void *b) { __cyg_profile_func_enter(a, b); }

void EnterCritical(unsigned) { maybe_interrupt(); critical++; }
void LeaveCritical(void) { if (!critical--) stop("LeaveCritical without EnterCritical"); maybe_interrupt(); }

static u64 dummy[64];                                          // no member of these two objects gets used
CTimer *CTimer::Get(void) { return (CTimer *)dummy; }
unsigned CTimer::GetClockTicks(void) { return (unsigned)now; }
unsigned CTimer::GetTicks(void) const { maybe_interrupt(); return (unsigned)(now / 10000); }
unsigned CTimer::GetUptime(void) const { return (unsigned)(now / 1000000); }
unsigned CTimer::GetTime(void) const { return (unsigned)(now / 1000000); }
TKernelTimerHandle CTimer::StartKernelTimer(unsigned ticks, TKernelTimerHandler *run, void *param, void *context)
{
    if (alarm_count == sizeof alarms / sizeof *alarms) stop("too many timers");
    alarms[alarm_count++] = { now + ticks * 10000ull, run, param, context, ++alarm_id };
    return alarm_id;
}
void CTimer::CancelKernelTimer(TKernelTimerHandle id)
{
    for (unsigned i = 0; i < alarm_count; i++) if (alarms[i].id == id) { alarms[i] = alarms[--alarm_count]; return; }
    stop("a timer is cancelled that has rung already: on the Pi another one may have its address now");
}

// ---------------------------------------------------------------- memory, messages, tasks
static size_t live, peak;
enum { MEMORY = 400 << 20 };                                   // more than this is never needed here

static void *get(size_t n, size_t align = 0)
{
    maybe_interrupt();
    void *p = align ? aligned_alloc(align, (n + align - 1) / align * align) : malloc(n);
    live += malloc_usable_size(p);
    if (live > peak) peak = live;
    if (live > MEMORY) stop("400 MB of memory are used");
    return p;
}
static void put(void *p)
{
    if (p) live -= malloc_usable_size(p);
    free(p);
}
namespace std { enum class align_val_t : size_t { }; }
void *operator new(size_t n) { return get(n); }
void *operator new[](size_t n) { return get(n); }
void *operator new(size_t n, std::align_val_t a) { return get(n, (size_t)a); }
void *operator new[](size_t n, std::align_val_t a) { return get(n, (size_t)a); }
void operator delete(void *p) noexcept { put(p); }
void operator delete[](void *p) noexcept { put(p); }
void operator delete(void *p, size_t) noexcept { put(p); }
void operator delete[](void *p, size_t) noexcept { put(p); }
void operator delete(void *p, std::align_val_t) noexcept { put(p); }
void operator delete[](void *p, std::align_val_t) noexcept { put(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept { put(p); }

extern "C" void assertion_failed(const char *what, const char *file, unsigned line)
{
    char s[200];
    snprintf(s, sizeof s, "%s in %s", what, file);
    stop("the system stopped:", s, line);
}

CLogger *CLogger::Get(void) { return (CLogger *)dummy; }
void CLogger::Write(const char *from, TLogSeverity how, const char *fmt, ...)
{
    char s[300];
    va_list a;
    va_start(a, fmt);
    vsnprintf(s, sizeof s, fmt, a);
    va_end(a);
    if (how == LogPanic) stop("the system stopped:", s);
    dhcp_says += !strcmp(from, "dhcp");
    if (talk) printf("  [%8.3f] %s: %s\n", now / 1e6, from, s);
}
void DebugHexDump(const void *, unsigned, const char *, unsigned) { }

static void run_task(void *task)                               // what CTask::InitializeRegs has written down
{
    ((void (*)(void *))((TTaskRegisters *)task)->x30)((void *)((TTaskRegisters *)task)->x0);
}
static TTaskRegisters *main_task;
extern "C" void TaskSwitch(TTaskRegisters *from, TTaskRegisters *to)
{
    if (!main_task) main_task = from;
    fiber_switch(to == main_task ? 0 : to, run_task);
}
TStackInfo __GetCurrentStackNoWeak(void) { return { 0, 0 }; }
static void task_ends(CTask *task) { fiber_end((u8 *)task + ((u8 *)main_task - (u8 *)CScheduler::Get()->GetTask("main"))); }

// ---------------------------------------------------------------- the cable
struct frame { unsigned n; u8 b[1600]; };
template <unsigned N> struct ring_of { struct frame f[N]; unsigned first, count; };
static ring_of<256> to_pi, from_pi, to_air;                    // as many as the network port of the Pi 4 has buffers; to_air: for its Wi-Fi

template <unsigned N> static bool add(ring_of<N> &r, const void *p, unsigned n)
{
    if (r.count == N) return false;
    struct frame &f = r.f[(r.first + r.count++) % N];
    f.n = n;
    memcpy(f.b, p, n);
    return true;
}
template <unsigned N> static bool take(ring_of<N> &r, struct frame *f)
{
    if (!r.count) return false;
    f->n = r.f[r.first].n;
    memcpy(f->b, r.f[r.first].b, f->n);
    r.first = (r.first + 1) % N;
    r.count--;
    return true;
}

static bool link = true, stuck;                                // stuck: the port takes no frames
static struct frame endless;                                   // comes again and again, faster than anybody can look at it
static unsigned loss, mess, damage;                            // percent; mess: comes late, or twice; damage: TCP to the Pi, one bit
static unsigned far;                                           // each frame is so many milliseconds on its way, to and from the Pi
static struct late { u64 at; bool to_pi; struct frame f; } late[256];
static bool comes_late(const struct frame &f, bool to_pi)
{
    bool messy = rnd(100) < mess;
    if (messy || far) for (struct late &l : late) if (!l.at) {
        l = { now + (messy ? 1000 + rnd(300000) : 0) + far * 1000 - 1, to_pi, f };
        return far || one_in(2);                               // or: now, and once more later
    }
    return false;
}
static struct hole { u32 at; unsigned times; } holes[3];       // the piece of an upload with this byte gets lost so many times
static bool falls_into_a_hole(const u8 *b, unsigned n);
static void trace(const struct frame &f, const char *way, bool lost);
static bool second, air = true;                                // there is Wi-Fi as well, in the same network; and it has a link
static void deliver(const struct frame &f)                     // a switch
{
    if (link && (f.b[0] & 1 || f.b[5] != 3)) add(to_pi, f.b, f.n);
    if (second && air && (f.b[0] & 1 || f.b[5] == 3)) add(to_air, f.b, f.n);
}

class Wire : public CNetDevice
{
public:
    Wire(bool wifi = false) : m_wifi(wifi) { const u8 mac[] = { 2, 0, 0, 0, 0, (u8)(2 + wifi) }; m_mac.Set(mac); AddNetDevice(); }
    TNetDeviceType GetType(void) override { return m_wifi ? NetDeviceTypeWLAN : NetDeviceTypeEthernet; }
    const CMACAddress *GetMACAddress(void) const override { return &m_mac; }
    boolean IsSendFrameAdvisable(void) override { return !stuck; }
    boolean SendFrame(const void *p, unsigned n) override
    {
        if (n < 42 || n > 1514) stop("the Pi sends a frame of a wrong length");
        bool lost = !(m_wifi ? air : link) || rnd(100) < loss || falls_into_a_hole((const u8 *)p, n);
        if (talk) { struct frame f = { n, { } }; memcpy(f.b, p, n); trace(f, "<-", lost); }
        if (!lost) add(from_pi, p, n);
        const u8 *to = (const u8 *)p;
        if (!lost && second && (to[0] & 1 || to[5] == 3 - m_wifi) && (m_wifi ? link : air)) add(m_wifi ? to_pi : to_air, p, n);
        return TRUE;
    }
    boolean ReceiveFrame(void *to, unsigned *n) override
    {
        struct frame f;
        if (endless.n) f = endless;
        else if (!take(m_wifi ? to_air : to_pi, &f)) return FALSE;
        memcpy(to, f.b, f.n);
        *n = f.n;
        return TRUE;
    }
    boolean IsLinkUp(void) override { return m_wifi ? air : link; }
    boolean UpdatePHY(void) override { return TRUE; }
    boolean SetMulticastFilter(const u8 [][MAC_ADDRESS_SIZE]) override { return TRUE; }
private:
    CMACAddress m_mac;
    bool m_wifi;
};

// ---------------------------------------------------------------- packets
enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
enum : u32 { ROUTER = 0x0A000001, PI = 0x0A000002, PI_AIR = 0x0A0000C8, ALL = 0xFFFFFFFF };

static void p16(u8 *p, unsigned v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void p32(u8 *p, u32 v) { p16(p, v >> 16); p16(p + 2, v & 0xFFFF); }
static unsigned g16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 g32(const u8 *p) { return (u32)g16(p) << 16 | g16(p + 2); }
static bool falls_into_a_hole(const u8 *b, unsigned n)
{
    static u32 first;                                          // number of the first byte of the last connection that the Pi has opened
    if (n < 54 || g16(b + 12) != 0x800 || b[23] != 6) return false;
    if (b[47] == 2) first = g32(b + 38) + 1;
    for (struct hole &h : holes) if (h.times && h.at - (g32(b + 38) - first) < g16(b + 16) - 20u - (b[46] >> 4 << 2)) return h.times--;
    return false;
}

static u32 sum(const u8 *p, unsigned n, u32 s = 0)
{
    for (; n > 1; n -= 2, p += 2) s += g16(p);
    if (n) s += *p << 8;
    return s;
}
static unsigned folded(u32 s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return ~s & 0xFFFF; }

static u32 address = PI;                                       // of the Pi
static void trace(const struct frame &f, const char *way, bool lost)
{
    const u8 *b = f.b, *p = b + 34;
    if (!talk || g16(b + 12) != 0x800 || b[23] != IPPROTO_TCP) return;
    printf("  [%8.3f] %s %u.%u port %5u %c%c%c%c%c seq %10u ack %10u window %5u, %u bytes%s\n", now / 1e6, way, b[29], b[33], g16(p) == 80 ? g16(p + 2) : g16(p),
        p[13] & SYN ? 'S' : '-', p[13] & ACK ? 'A' : '-', p[13] & PSH ? 'P' : '-', p[13] & FIN ? 'F' : '-', p[13] & RST ? 'R' : '-',
        g32(p + 4), g32(p + 8), g16(p + 14), g16(b + 16) - 20 - (p[12] >> 4 << 2), lost ? " LOST" : "");
}
static void send(const struct frame &f)
{
    bool lost = !(link || (second && air)) || rnd(100) < loss;
    trace(f, "->", lost);
    if (rnd(100) < damage && f.b[12] == 8 && f.b[13] == 0 && f.b[23] == IPPROTO_TCP) {
        struct frame bad = f;
        bad.b[14 + rnd(f.n - 14)] ^= (u8)(1 << rnd(8));
        deliver(bad);
        return;
    }
    if (!lost && !comes_late(f, true)) deliver(f);
}

static void head(struct frame *f, u32 from, unsigned type)
{
    const u8 pi[] = { 2, 0, 0, 0, 0, (u8)(address == PI_AIR ? 3 : 2) };
    memcpy(f->b, pi, 6);
    f->b[6] = 2; f->b[7] = 0;
    p32(f->b + 8, from);
    p16(f->b + 12, type);
}
static void fix_ip(struct frame *f)
{
    p16(f->b + 24, 0);
    p16(f->b + 24, folded(sum(f->b + 14, (f->b[14] & 15) * 4)));
}
static void fix_inner(struct frame *f)                         // the checksum of TCP or UDP
{
    unsigned h = (f->b[14] & 15) * 4, n = f->n - 14 - h, at = f->b[23] == IPPROTO_TCP ? 16 : 6;
    u8 *p = f->b + 14 + h;
    if (f->b[23] != IPPROTO_TCP && f->b[23] != IPPROTO_UDP) { if (n >= 4) { p16(p + 2, 0); p16(p + 2, folded(sum(p, n))); } return; }
    if (n < at + 2) return;
    p16(p + at, 0);
    p16(p + at, folded(sum(p, n, sum(f->b + 26, 8, f->b[23] + n))));
}
static struct frame ip(u32 from, u32 to, int protocol, const void *data, unsigned n)
{
    struct frame f = { 34 + n, { } };
    head(&f, from, 0x800);
    f.b[14] = 0x45;
    p16(f.b + 16, 20 + n);
    f.b[22] = 64;
    f.b[23] = (u8)protocol;
    p32(f.b + 26, from);
    p32(f.b + 30, to);
    memcpy(f.b + 34, data, n);
    fix_ip(&f);
    fix_inner(&f);
    return f;
}
static struct frame tcp(u32 from, unsigned port, u32 seq, u32 ack, int flags, const void *data = "", unsigned n = 0, unsigned window = 65535,
                        const void *options = "", unsigned bytes = 0, unsigned to_port = 80)
{
    u8 p[1500] = { };
    p16(p, port); p16(p + 2, to_port); p32(p + 4, seq); p32(p + 8, ack);
    p[12] = (u8)((20 + bytes) / 4 << 4); p[13] = (u8)flags; p16(p + 14, window);
    memcpy(p + 20, options, bytes);
    memcpy(p + 20 + bytes, data, n);
    return ip(from, address, IPPROTO_TCP, p, 20 + bytes + n);
}
static struct frame udp(u32 from, u32 to, unsigned port, unsigned to_port, const void *data, unsigned n)
{
    u8 p[1500] = { };
    p16(p, port); p16(p + 2, to_port); p16(p + 4, 8 + n);
    memcpy(p + 8, data, n);
    return ip(from, to, IPPROTO_UDP, p, 8 + n);
}
static struct frame echo(u32 from, int code = 0)
{
    u8 p[40] = { 8, (u8)code, 0, 0, 1, 1, 0, 1 };
    return ip(from, address, IPPROTO_ICMP, p, sizeof p);
}
static struct frame arp(int op, u32 from, u32 to, u32 mac)
{
    struct frame f = { 60, { } };
    head(&f, mac, 0x806);
    static const u8 fixed[] = { 0, 1, 8, 0, 6, 4, 0 };
    memcpy(f.b + 14, fixed, sizeof fixed);
    f.b[21] = (u8)op;
    memcpy(f.b + 22, f.b + 6, 6);
    p32(f.b + 28, from);
    p32(f.b + 38, to);
    return f;
}

// ---------------------------------------------------------------- a visitor, who reads a page as a browser does
class Visitor
{
public:
    enum { CALLS, READS, DONE } at = CALLS;
    const char *wrong = 0;
    u32 from; unsigned port;
    bool waits = false;                                        // for the answer to its first call

    void start(unsigned bytes, bool half = false, unsigned same = 0)       // same: always this port
    {
        static unsigned next = 2000;
        from = ROUTER + 9 + next % 50;
        port = next = next < 60000 ? next + 1 : 2000;
        m_seq = rnd(0xFFFFFFFF);
        static u32 later;                                      // for the same port again the numbers go on (RFC 6528)
        if (same) from = ROUTER + 9, port = same, m_seq = later += 100000;
        m_bytes = bytes;
        m_half = half;
        m_to = address;
        call();
    }
    void leave(void) { ::send(tcp(from, port, m_seq + 1 + m_asked + m_half + 1, m_ack, RST | ACK)); }       // so that the Pi forgets this connection
    void step(void)
    {
        if (at == DONE || now - m_last < 1000000) return;
        address = m_to;
        if (at == CALLS) call();
        else if (!m_heard) ask();
    }
    void frame(const u8 *t, unsigned n)
    {
        u32 seq = g32(t + 4), ack = g32(t + 8);
        unsigned h = t[12] >> 4 << 2, flags = t[13];
        address = m_to;
        if (flags & RST) { if (at != DONE) wrong = "the connection was refused or broken off"; return; }
        if (at == CALLS) {
            if (flags & ACK && ack != m_seq + 1) ::send(tcp(from, port, ack, 0, RST));       // it means an old connection
            if ((flags & (SYN | ACK)) != (SYN | ACK) || ack != m_seq + 1) return;
            m_ack = seq + 1;
            at = READS;
            ask();
            return;
        }
        if (flags & ACK && ack - m_seq > 1 && ack - m_seq < 1000) m_heard = true;
        if (flags & SYN) { ask(); return; }
        n -= h;
        if (seq == m_ack && at == READS) {
            if (m_got + n > sizeof m_page) { wrong = "too much came"; return; }
            memcpy(m_page + m_got, t + h, n);
            m_got += n;
            m_ack += n;
            if (flags & FIN) { m_ack++; at = DONE; check(); }
        }
        if (n || flags & FIN) ::send(tcp(from, port, m_seq + 1 + m_asked + m_half, m_ack, ACK | (at == DONE ? FIN : 0)));
    }
private:
    u32 m_seq, m_ack = 0, m_to = 0;
    unsigned m_bytes, m_got = 0, m_asked = 0;
    bool m_half, m_heard = false;
    u64 m_last = 0;
    u8 m_page[10000];

    void call(void)
    {
        static const u8 mss[] = { 2, 4, 5, 180, 1, 1, 4, 2 };
        m_last = now;
        ::send(tcp(from, port, m_seq, 0, SYN, "", 0, 64240, mss, sizeof mss));
    }
    void ask(void)
    {
        char s[100];
        m_asked = snprintf(s, sizeof s, "GET /%u HTTP/1.1\r\nHost: pi\r\n\r\n", m_bytes);
        m_last = now;
        ::send(tcp(from, port, m_seq + 1, m_ack, ACK | PSH | (m_half ? FIN : 0), s, m_asked));
    }
    void check(void)
    {
        unsigned i = 0;
        while (i + 4 <= m_got && memcmp(m_page + i, "\r\n\r\n", 4)) i++;
        i += 4;
        if (m_got < 15 || memcmp(m_page, "HTTP/1.1 200 OK", 15)) wrong = "the answer is not a page";
        else if (i + m_bytes != m_got) wrong = "the page has a wrong length";
        else for (unsigned k = 0; k < m_bytes; k++) if (m_page[i + k] != (u8)(k * 7 + m_bytes)) wrong = "the page has wrong contents";
    }
};

// ---------------------------------------------------------------- a visitor with a TCP of his own, as real ones have it
// His request goes out in pieces, and again in other pieces; he reads when he likes, tells how much room he has left, keeps what comes too
// early or throws it away, says yes at once or a little later, and hangs up before or after the page. Only what the RFCs allow.
class Reader
{
public:
    const char *wrong = 0;
    bool done = false;                                         // the page is here, and right
    bool gone = false;                                         // and both have hung up
    bool empty = false;                                        // the Pi has hung up without a word
    u32 from; unsigned port;
    unsigned room, pause_after, pause_for, bytes;              // room: his buffer; he stops reading after so many bytes, for so many ms
    bool keeps, early, lazy, half;                             // keeps: what comes too early; early: page not awaited; lazy: late yes; half: FIN behind the request
    bool says_open = true;                                     // tells when there is room again, but nobody hears that if it is false
    unsigned mss = 1460;

    void start(unsigned n)
    {
        static unsigned next = 2000;
        from = ROUTER + 9 + next % 50;
        port = next = next < 60000 ? next + 1 : 2000;
        bytes = n;
        m_iss = m_una = m_nxt = rnd(0xFFFFFFFF);
        m_asked = snprintf(m_request, sizeof m_request, "GET /%u HTTP/1.1\r\nHost: pi\r\nUser-Agent: reader\r\n\r\n", bytes);
        m_open = m_fin = false;
        call();
    }
    void step(void)
    {
        if (gone || wrong) return;
        if (!m_open) { if (now - m_last > 1000000) call(); return; }
        if (m_late && now > m_late) say_yes();
        if (early && one_in(300)) m_fin = true;                // hangs up when he has asked, or in the middle of the page
        read();
        if (left() && now - m_last > m_patience) { m_patience *= 2; if (m_patience > 8000000) m_patience = 8000000; m_nxt = m_una; speak(true); }
        else if (m_nxt == m_una && left()) speak(false);
    }
    void frame(const u8 *t, unsigned n)
    {
        if (gone || wrong) return;
        u32 seq = g32(t + 4), ack = g32(t + 8);
        unsigned h = t[12] >> 4 << 2, flags = t[13];
        t += h; n -= h;
        if (flags & RST) {
            if (done) gone = true; else wrong = "the connection was refused or broken off";
            return;
        }
        if (!m_open) {
            if ((flags & (SYN | ACK)) != (SYN | ACK) || ack != m_iss + 1) return;
            m_una = m_nxt = ack;
            m_irs = seq;
            m_got = m_read = 0;
            m_open = true;
            m_patience = 1000000;
            say_yes();
            return;
        }
        if (flags & SYN) { say_yes(); return; }
        if (!(flags & ACK)) { wrong = "a segment without ACK"; return; }
        if (ack - m_una <= m_iss + 1 + m_asked + 1 - m_una && ack != m_una) {
            m_una = ack;
            if ((s32)(m_nxt - m_una) < 0) m_nxt = m_una;
            m_last = now;
            m_patience = 1000000;
        } else if ((s32)(ack - (m_iss + 1 + m_asked + 1)) > 0) { wrong = "it says yes to something that was never sent"; return; }
        u32 at = seq - (m_irs + 1);                            // place in the page
        if (n > mss) { wrong = "a segment longer than the visitor wants"; return; }
        bool fresh = false;
        for (unsigned i = 0; i < n; i++, at++) {
            if ((s32)(at - m_got) < 0) { if (at < sizeof m_page && m_page[at] != t[i]) { wrong = "the same place comes again with other contents"; return; } continue; }
            if (at - m_read >= room) break;                    // no room
            if (at >= sizeof m_page) { wrong = "too much came"; return; }
            if (at != m_got && !keeps) break;
            m_page[at] = t[i];
            m_here[at] = true;
            fresh = true;
            while (m_got < sizeof m_page && m_here[m_got]) m_got++;
        }
        if (flags & FIN) { u32 end = seq - (m_irs + 1) + n; if (m_end && m_end != end + 1) { wrong = "the end has moved"; return; } m_end = end + 1; }
        if (m_end && m_got == m_end - 1 && !m_heard_all) { m_heard_all = true; fresh = false; check(); if (wrong) return; }
        bool old = !n && (s32)(seq - (m_irs + 1 + m_got + m_heard_all)) < 0;          // a question: is there room again? (RFC 793 page 69)
        if (n || flags & FIN || old) { if (lazy && fresh && !m_late) m_late = now + 1000 * rnd(200) + 1; else say_yes(); }
        if (m_heard_all && m_una == m_iss + 1 + m_asked + 1) gone = true;
    }
    void hang_up(void) { m_fin = true; }
private:
    char m_request[200];
    u32 m_iss = 0, m_una = 0, m_nxt = 0, m_irs = 0, m_got = 0, m_read = 0, m_end = 0;
    unsigned m_asked = 0;
    bool m_open = false, m_fin = false, m_heard_all = false;
    u64 m_last = 0, m_late = 0, m_patience = 1000000, m_wakes = 0;
    u8 m_page[10000];
    bool m_here[10000] = { };

    unsigned window(void) { unsigned w = m_read + room - m_got; return w > 65535 ? 65535 : w; }
    u32 end(void) { return m_iss + 1 + m_asked + (m_fin || half); }                     // what there is to say, with the FIN
    bool left(void) { return (s32)(end() - m_una) > 0; }
    void call(void)
    {
        u8 o[] = { 2, 4, (u8)(mss >> 8), (u8)mss };
        m_last = now;
        ::send(tcp(from, port, m_iss, 0, SYN, "", 0, window(), o, sizeof o));
    }
    void say_yes(void)
    {
        m_late = 0;
        ::send(tcp(from, port, m_nxt, m_irs + 1 + m_got + m_heard_all, ACK, "", 0, window()));
    }
    void speak(bool again)
    {
        if (!again) m_last = now;
        while ((s32)(end() - m_nxt) > 0) {
            unsigned at = m_nxt - m_iss - 1, n = m_asked - at;
            if (at > m_asked) return;
            if (n > 1 && one_in(3)) n = 1 + rnd(n);            // the pieces are never the same
            bool fin = (m_fin || half) && at + n == m_asked && (n == 0 || one_in(2));
            ::send(tcp(from, port, m_nxt, m_irs + 1 + m_got + m_heard_all, ACK | PSH | (fin ? FIN : 0), m_request + at, n, window()));
            m_nxt += n + fin;
            if (!n && !fin) return;
        }
        m_last = now;
    }
    void read(void)
    {
        if (m_read == m_got) return;
        if (pause_for && m_read >= pause_after) {
            if (!m_wakes) m_wakes = now + pause_for * 1000ull;
            if (now < m_wakes) return;
            pause_for = 0;
        }
        unsigned before = window();
        m_read = m_got;
        if (before < room / 2 && window() >= room / 2 && says_open) say_yes();
    }
    void check(void)
    {
        unsigned i = 0;
        while (i + 4 <= m_got && memcmp(m_page + i, "\r\n\r\n", 4)) i++;
        i += 4;
        empty = !m_got;
        if (m_got < 15 || memcmp(m_page, "HTTP/1.1 200 OK", 15)) wrong = "the answer is not a page";
        else if (i + bytes != m_got) wrong = "the page has a wrong length";
        else for (unsigned k = 0; k < bytes; k++) if (m_page[i + k] != (u8)(k * 7 + bytes)) wrong = "the page has wrong contents";
        if (!wrong) done = true;
        m_fin = true;
    }
};

// ---------------------------------------------------------------- the other way round: the Pi calls, and sends something long
struct Caller_ { static unsigned heard; };
class Server                                                   // takes what comes, answers when it has everything, and hangs up
{
public:
    const char *wrong = 0;
    bool open = false, all = false, gone = false;              // all: it has everything; gone: both have hung up
    u32 me = 0; unsigned port = 0;
    unsigned takes = 0, answers = 0, slow = 0;                 // so many bytes come, and go back; the Pi waits so many ms before it reads on
    unsigned room = 65535, pause_after = 0, pause_for = 0, mss = 1460, got = 0;
    unsigned first = 0, most = 1460;                           // the Pi waits so many ms before it reads at all; the longest piece of the answer
    bool keeps = true, with_syn = false, lazy = false, says_open = true, refuses = false, silent = false;
    bool strict = false, calls_too = false;                    // strict: as Linux 6.17, nothing of a segment that goes beyond its window counts
    u64 progress = 0, longest = 0;                             // the longest time without anything new
    u64 after = 0;                                             // it reads on after its pause: so long nothing new came then

    void frame(const u8 *t, unsigned n)
    {
        if (silent || wrong) return;
        u32 seq = g32(t + 4), ack = g32(t + 8);
        unsigned h = t[12] >> 4 << 2, flags = t[13];
        m_port = g16(t);
        m_there = ack + g16(t + 14);
        if (open && !(flags & (SYN | RST)) && (s32)(m_there - (m_iss + 1 + Caller_::heard + 64240 + FRAME_BUFFER_SIZE)) > 0) wrong = "the Pi offers more room than it has";
        m_heard = now;
        m_ask = 10000000;
        t += h; n -= h;
        if (flags & RST) { if (!gone) wrong = "the Pi breaks the connection off"; return; }
        if (flags & SYN) {
            if (refuses) { ::send(tcp(me, port, 0, seq + 1, RST | ACK, "", 0, 0, "", 0, m_port)); return; }
            if (calls_too) {                                   // at the same moment, from the same port
                if (!open) m_iss = rnd(0xFFFFFFFF), m_irs = seq, ::send(tcp(me, port, m_iss, 0, SYN, "", 0, 65535, "", 0, m_port));
                else ::send(tcp(me, port, m_iss + 1, m_irs + 1, ACK, "", 0, 65535, "", 0, m_port));
                open = true;
                return;
            }
            if (!open) { open = true; m_irs = seq; m_iss = m_una = m_nxt = rnd(0xFFFFFFFF); progress = m_last = now; memset(m_here, 0, sizeof m_here); }
            const u8 o[] = { 2, 4, (u8)(mss >> 8), (u8)mss };
            u8 first[20];
            unsigned with = with_syn ? answers < 20 ? answers : 20 : 0;
            for (unsigned i = 0; i < with; i++) first[i] = content(i);
            ::send(tcp(me, port, m_iss, m_irs + 1, SYN | ACK, first, with, window(), o, sizeof o, m_port));
            if (m_nxt == m_iss) m_nxt = m_iss + 1 + with;
            return;
        }
        if (!open) return;
        if (ack - m_una <= m_nxt - m_una && ack != m_una) { m_una = ack; m_last = now; m_patience = 1000000; }
        u32 at = seq - (m_irs + 1);
        if (n > mss) { wrong = "a segment longer than the server wants"; return; }
        if (n && strict && got != m_read && (s32)(at + n - m_read - room) > 0 && (s32)(at - got) >= 0) { say_yes(); return; }
        bool fresh = false;
        for (unsigned i = 0; i < n; i++, at++) {
            if (at < takes && t[i] != content(at)) { wrong = "wrong contents"; return; }
            if ((s32)(at - got) < 0) continue;
            if (at - m_read >= room) break;
            if (at >= takes) { wrong = "too much came"; return; }
            if (at != got && !keeps) break;
            m_here[at] = true;
            fresh = true;
            while (got < takes && m_here[got]) got++;
        }
        if (fresh) { if (now - progress > longest) longest = now - progress; if (m_wakes && !pause_for && !after) after = now - m_wakes; progress = now; }
        if (flags & FIN) m_end = seq - (m_irs + 1) + n + 1;
        if (got == takes) all = true;
        bool old = !n && (s32)(seq - (m_irs + 1 + got + heard_all())) < 0;
        if (n || flags & FIN || old) { if (lazy && fresh && !m_late) m_late = now + 1000 * rnd(200) + 1; else say_yes(); }
        if (m_end && got == m_end - 1 && m_una == m_iss + 1 + answers + 1) gone = true;
    }
    void step(void)
    {
        if (!open || gone || wrong) return;
        if (m_late && now > m_late) say_yes();
        if (m_read != got) {
            if (pause_for && m_read >= pause_after) {
                if (!m_wakes) m_wakes = now + pause_for * 1000ull;
                if (now < m_wakes) return;
                pause_for = 0;
                progress = now;
            }
            unsigned before = window();
            m_read = got;
            if (before < room / 2 && window() >= room / 2 && says_open) say_yes();
        }
        if (!all) return;
        u32 end = m_iss + 1 + answers + 1;
        if (m_una != end && now - m_last > m_patience) { m_patience *= 2; m_nxt = m_una == m_iss ? m_iss + 1 : m_una; m_last = now; }
        while ((s32)(end - m_nxt) > 0) {
            u8 d[1460];
            unsigned from = m_nxt - m_iss - 1, k = answers - from;
            if (k > most) k = most;
            if (k && (s32)(m_there - m_nxt) < (s32)k) {        // the Pi has no room for it
                if (now - m_heard > (loss ? 100000000 : 9000000)) wrong = "the Pi does not say when it has room again";
                if (m_una == m_nxt && now - m_heard > m_ask) { m_ask *= 2; ::send(tcp(me, port, m_nxt - 1, m_irs + 1 + got + heard_all(), ACK, "", 0, window(), "", 0, m_port)); }
                break;
            }
            if (k > 1 && one_in(4)) k = 1 + rnd(k);
            for (unsigned i = 0; i < k; i++) d[i] = content(from + i);
            bool fin = from + k == answers && (k == 0 || one_in(2));
            ::send(tcp(me, port, m_nxt, m_irs + 1 + got + heard_all(), ACK | PSH | (fin ? FIN : 0), d, k, window(), "", 0, m_port));
            m_nxt += k + fin;
            if (!k && !fin) break;
        }
    }
    static u8 content(unsigned i) { return (u8)(i * 7 + (i >> 8) * 13 + (i >> 16)); }
private:
    unsigned m_port = 0;
    u32 m_irs = 0, m_iss = 0, m_una = 0, m_nxt = 0, m_end = 0, m_read = 0, m_there = 0;
    u64 m_last = 0, m_late = 0, m_patience = 1000000, m_wakes = 0, m_heard = 0, m_ask = 10000000;
    bool m_here[600000];

    bool heard_all(void) { return m_end && got == m_end - 1; }
    unsigned window(void) { unsigned w = m_read + room - got; return w > 65535 ? 65535 : w; }
    void say_yes(void) { m_late = 0; ::send(tcp(me, port, m_nxt, m_irs + 1 + got + heard_all(), ACK, "", 0, window(), "", 0, m_port)); }
};

unsigned Caller_::heard;
class Caller : public CTask, public Caller_                    // in the Pi: as somebody who sends a recording and waits for a text
{
public:
    Caller(CNetSubSystem *net, const Server &to) : m_net(net), m_to(to) { SetName("caller"); }
    static bool done;
    static int result;                                         // of Connect, or of the first thing that went wrong. 0: all is well
    void Run(void) override
    {
        CSocket s(m_net, IPPROTO_TCP);
        u8 a[4];
        p32(a, m_to.me);
        result = s.Connect(CIPAddress(a), (u16)m_to.port);
        if (result >= 0) {
            s.SetOptionSendTimeout(100000000);
            s.SetOptionReceiveTimeout(100000000);
            static u8 b[4000];
            for (unsigned at = 0; at < m_to.takes && result >= 0; ) {
                unsigned n = m_to.takes - at < sizeof b ? m_to.takes - at : sizeof b;
                for (unsigned i = 0; i < n; i++) b[i] = Server::content(at + i);
                result = s.Send(b, n, 0);
                at += n;
            }
            CScheduler::Get()->MsSleep(m_to.first);
            while (result >= 0 && heard < m_to.answers) {
                static u8 r[FRAME_BUFFER_SIZE];
                if (m_to.slow) CScheduler::Get()->MsSleep(m_to.slow);
                result = s.Receive(r, sizeof r, 0);
                for (int i = 0; i < result; i++, heard++) if (r[i] != Server::content(heard)) stop("the Pi gets a wrong answer");
            }
            if (result > 0) result = 0;
        }
        done = true;
    }
private:
    CNetSubSystem *m_net;
    const Server &m_to;
};
class Teller : public CTask                                    // in the Pi: sends one datagram, from a port that nobody has chosen
{
public:
    Teller(CNetSubSystem *net) : m_net(net) { SetName("teller"); }
    void Run(void) override
    {
        CSocket s(m_net, IPPROTO_UDP);
        u8 a[4];
        p32(a, ROUTER + 50);
        s.SendTo("hello", 5, 0, CIPAddress(a), 9000);
        CScheduler::Get()->MsSleep(100);
    }
private:
    CNetSubSystem *m_net;
};
bool Caller::done;
int Caller::result;
class Asker : public CTask                                     // in the Pi: looks for the address of a name
{
public:
    Asker(CNetSubSystem *net) : m_net(net) { SetName("asker"); }
    static bool done, found;
    void Run(void) override
    {
        CIPAddress a;
        CDNSClient names(m_net);
        found = names.Resolve("api.example.org", &a) && g32(a.Get()) == 0xC0000205;
        done = true;
    }
private:
    CNetSubSystem *m_net;
};
bool Asker::done, Asker::found;
class Door : public CTask                                      // in the Pi: a port that is open for a second, and nobody goes to the door
{
public:
    Door(CNetSubSystem *net) : m_net(net) { SetName("door"); }
    void Run(void) override
    {
        CSocket s(m_net, IPPROTO_TCP);
        if (s.Bind(81) < 0 || s.Listen(4) < 0) stop("the door does not open");
        CScheduler::Get()->MsSleep(1000);
    }
private:
    CNetSubSystem *m_net;
};

class Web : public CHTTPDaemon                                 // as src/pi/web.cpp
{
public:
    Web(CNetSubSystem *net, CSocket *socket = 0) : CHTTPDaemon(net, socket, 8000, HTTP_PORT, 0, 20) { }
    CHTTPDaemon *CreateWorker(CNetSubSystem *net, CSocket *socket) override { return new Web(net, socket); }
    void WriteAccessLog(const CIPAddress &, THTTPRequestMethod, const char *, THTTPStatus, unsigned) override { }
    THTTPStatus GetContent(const char *path, const char *more, const char *, u8 *to, unsigned *n, const char **) override
    {
        if (strlen(path) > HTTP_MAX_PATH || strlen(more) > HTTP_MAX_PARAMS) stop("an address that is longer than the place for it");
        unsigned bytes = 0;
        for (path++; *path >= '0' && *path <= '9'; path++) bytes = bytes * 10 + *path - '0';
        if (*path || bytes > *n) return HTTPNotFound;
        for (unsigned k = 0; k < bytes; k++) to[k] = (u8)(k * 7 + bytes);
        *n = bytes;
        return HTTPOK;
    }
};

// ---------------------------------------------------------------- the other end of the cable
static CNetSubSystem *net;
static Visitor *visitors[32];
static Reader *readers[32];
static Server *server_there;
static struct flow { u32 from; unsigned port; u32 seq, ack; } flows[64];       // connections of the one who means harm
static bool deaf, bad_router;                                  // deaf: nobody answers ARP
static u32 offered = PI, server = ROUTER;                      // server: what the DHCP server calls itself
static bool no_way;                                            // it names no router
static u32 lease = 3600, renew, rebind;                        // seconds that it names. 0: it does not say when to ask for more time
static bool strange_net;                                       // it does not know our address, so it says nothing when we want more time for it
static unsigned asked_first, asked_more;                       // so often the Pi has asked for an address, and for more time
static u32 way_out = ROUTER, went_to;                          // the router that it names; and who got the last echo reply
static u32 new_router;                                         // the router was replaced: this is its hardware address, the old one hears nothing any more
static unsigned way_takes, cut;                                // behind the router: only so many bytes in a packet (0: any). It had to cut so many
static unsigned names_lost, names_asked;                       // the router knows names, but does not hear the first questions
static enum { ANYHOW, TO_ALL, TO_ONE } answers_go;             // the router's: to the address that it offers, although the Pi wants them sent to all
static unsigned answers, knocks, datagrams;                    // echo replies; SYN+ACK for the one who means harm; UDP to port 9000

static void router(const u8 *q, unsigned n)                    // DHCP
{
    if (n < 244) return;
    u8 a[400] = { 2, 1, 6 };
    memcpy(a + 4, q + 4, 4);
    p32(a + 16, q[33] == 3 ? PI_AIR : offered);
    memcpy(a + 28, q + 28, 16);
    p32(a + 236, 0x63825363);
    int type = 0;
    for (unsigned i = 240; i + 2 < n && q[i] != 255; i += q[i] ? q[i + 1] + 2 : 1) if (q[i] == 53) type = q[i + 2];
    if (type == 1) asked_first++;
    if (type == 3 && g32(q + 12)) { asked_more++; if (strange_net) return; }
    u8 o[] = { 53, 1, (u8)(type == 1 ? 2 : 5), 54, 4, 0, 0, 0, 0, 51, 4, 0, 0, 0, 0, 1, 4, 255, 255, 255, 0, 3, 4, 0, 0, 0, 0, 58, 4, 0, 0, 0, 0, 59, 4, 0, 0, 0, 0, 255 };
    p32(o + 5, server);
    p32(o + 11, lease);
    p32(o + 23, way_out);
    p32(o + 29, renew);
    p32(o + 35, rebind);
    if (no_way) memset(o + 21, 0, 6);
    if (!renew) memset(o + 27, 0, 6);
    if (!rebind) memset(o + 33, 0, 6);
    if (bad_router) {
        for (unsigned k = rnd(6); k; k--) o[rnd(sizeof o)] = one_in(2) ? (u8)rnd(256) : one_in(2) ? 0 : 255;
        if (one_in(3)) p32(a + 16, one_in(4) ? (u32[]){ 0, ALL, 0xE0000001, 0x0A0000FF }[rnd(4)] : rnd(0xFFFFFFFF));
        if (one_in(9)) for (unsigned k = 240; k < sizeof a; k++) a[k] = (u8)rnd(256);
        if (one_in(9)) return;
    }
    memcpy(a + 240, o, sizeof o);
    bool all = answers_go == ANYHOW ? one_in(2) : answers_go == TO_ALL;
    struct frame f = udp(ROUTER, all ? ALL : g32(a + 16), 67, 68, a, bad_router && one_in(5) ? rnd(sizeof a) : sizeof a);
    if (all) memset(f.b, 255, 6); else f.b[5] = q[33];
    send(f);
}

static void world(const struct frame &f)
{
    const u8 *b = f.b;
    if (g16(b + 12) == 0x806) {
        u32 who = g32(b + 38);
        if (b[21] == 1 && !deaf && who >= ROUTER && who < ROUTER + 99 && who != address && who != PI) {
            struct frame yes = arp(2, who, g32(b + 28), new_router && who == ROUTER ? new_router : who);
            memcpy(yes.b, b + 6, 6);
            send(yes);
        }
        return;
    }
    if (g16(b + 12) != 0x800) stop("the Pi sends something that is neither ARP nor IP");
    unsigned h = (b[14] & 15) * 4, total = g16(b + 16);
    if (b[14] >> 4 != 4 || h < 20 || total < h || total > f.n - 14 || folded(sum(b + 14, h))) stop("the Pi sends a wrong IP header");
    const u8 *p = b + 14 + h;
    unsigned n = total - h;
    u32 to = g32(b + 30);
    bool far_away = to >> 8 != 0x0A0000 && !(b[0] & 1);
    if (new_router && far_away && g32(b + 2) != new_router) return;
    if (way_takes && far_away && total > way_takes) {          // RFC 1191. The receiver puts the pieces together, by their number
        static unsigned last = 0x10000;
        if (b[20] & 0x40) {
            u8 m[36] = { 3, 4, 0, 0, 0, 0, (u8)(way_takes >> 8), (u8)way_takes };
            memcpy(m + 8, b + 14, 28);
            send(ip(ROUTER, address, IPPROTO_ICMP, m, sizeof m));
            return;
        }
        if (g16(b + 18) == last) stop("two packets that get cut have the same number");
        last = g16(b + 18);
        cut++;
    }
    if (b[23] == IPPROTO_ICMP && n >= 8 && p[0] == 0) answers++, went_to = g32(b + 2);
    if (b[23] == IPPROTO_UDP && n >= 8 && g16(p + 2) == 67) router(p + 8, n - 8);
    if (b[23] == IPPROTO_UDP && n == 13 && g16(p + 2) == 9000) datagrams++;
    if (b[23] == IPPROTO_UDP && n > 20 && n < 300 && g16(p + 2) == 53 && names_asked++ >= names_lost) {
        static const u8 it[] = { 0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 0, 2, 5 };
        u8 a[320];
        memcpy(a, p + 8, n - 8);
        a[2] |= 0x80, a[7] = 1;                                // an answer, with one address
        memcpy(a + n - 8, it, sizeof it);
        send(udp(to, address, 53, g16(p), a, n - 8 + sizeof it));
    }
    if (b[23] != IPPROTO_TCP) return;
    if (n < 20 || (p[12] >> 4) < 5 || (unsigned)(p[12] >> 4 << 2) > n) stop("the Pi sends a wrong TCP header");
    if (g32(b + 26) == address && folded(sum(p, n, sum(b + 26, 8, IPPROTO_TCP + n)))) stop("the Pi sends TCP with a wrong checksum");
    for (Visitor *v : visitors) if (v && v->from == to && v->port == g16(p + 2)) { v->frame(p, n); return; }
    for (Reader *r : readers) if (r && r->from == to && r->port == g16(p + 2)) { r->frame(p, n); return; }
    if (server_there && server_there->me == to && server_there->port == g16(p + 2)) { server_there->frame(p, n); return; }
    for (struct flow &w : flows) if (w.from == to && w.port == g16(p + 2) && !(p[13] & RST)) {
        u32 end = g32(p + 4) + n - (p[12] >> 4 << 2) + !!(p[13] & SYN) + !!(p[13] & FIN);
        if (!w.ack || p[13] & SYN || (s32)(end - w.ack) > 0) w.ack = end;              // not back, when the Pi asks with an old number
        if (p[13] & ACK) w.seq = g32(p + 8);
        if ((p[13] & (SYN | ACK)) == (SYN | ACK)) knocks++;
    }
}

static void round(unsigned us = 1000)
{
    static struct frame f;
    pass(us);
    CScheduler::Get()->Yield();
    for (unsigned n = from_pi.count; n && take(from_pi, &f); n--) if (!comes_late(f, false)) world(f);
    for (struct late &l : late) if (l.at && l.at < now) { l.at = 0; f = l.f; if (l.to_pi) deliver(f); else world(f); }
    for (Visitor *v : visitors) if (v) v->step();
    for (Reader *r : readers) if (r) r->step();
    if (server_there) server_there->step();
}
static void rounds(unsigned n, unsigned us = 1000) { while (n--) round(us); }
static void peace(unsigned seconds) { rounds(seconds * 50, 20000); }

static const char *visit(unsigned bytes = 5000, unsigned seconds = 10, bool half = false)
{
    static Visitor v;
    v = Visitor();
    v.start(bytes, half);
    visitors[0] = &v;
    for (u64 end = now + seconds * 1000000ull; now < end && v.at != Visitor::DONE && !v.wrong; ) round();
    visitors[0] = 0;
    return v.wrong ? v.wrong : v.at == Visitor::DONE ? 0 : v.at == Visitor::CALLS ? "nobody opens" : "the page does not come";
}
static void must(const char *wrong) { if (wrong) stop(wrong); }

static size_t normal;                                          // memory in use, when nothing happens
static void begin(void)
{
    new CScheduler;
    CScheduler::Get()->RegisterTaskTerminationHandler(task_ends);
    new Wire;
    net = new CNetSubSystem(0, 0, 0, 0, "flow");
    net->Initialize(FALSE);
    new Web(net);
    for (unsigned i = 0; i < 10000 && !net->IsRunning(); i++) round();
    if (!net->IsRunning()) stop("no address");
    for (unsigned i = 0; i < 40; i++) must(visit());
    peace(200);
    normal = peak = live;
}
static void memory_is_back(void)
{
    peace(200);
    char s[80];
    snprintf(s, sizeof s, "%zu KB", (live - normal) / 1024);
    if (talk) printf("  at most %zu KB more than normal, %s at the end\n", (peak - normal) / 1024, s);
    if (live > normal + 60000) stop("after 200 quiet seconds the memory is not back:", s);
}

#include <initializer_list>
#include "strangers.h"

int main(int n, char **a)
{
    talk = n > 3;
    if (getenv("DICE")) dice = (u64)atoi(getenv("DICE")) * 0x9E3779B97F4A7C15ull + 1;
    if (n > 1 && !strcmp(a[1], "known")) return known(n > 2 ? a[2] : 0);
    return by_chance(n > 1 ? atoi(a[1]) : 10, n > 2 ? atoi(a[2]) : (unsigned)time(0));
}
