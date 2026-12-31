// This Pi on the network, names, and the one connection to the VNC server. TCP/IP and the driver of the Ethernet port are Circle's.
// Wi-Fi is in wifi.cpp.
#include "pi.h"
#ifdef WIFI
#include <circle/bcm2835.h>
#include <circle/memio.h>
#else
#include <circle/bcm54213.h>
#endif
#include <circle/net/dnsclient.h>
#include <circle/net/error.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <string.h>
#include <strings.h>

static CNetSubSystem *net;                                     // NULL: the Ethernet port does not work, or there is no Wi-Fi yet
static CSocket *line;                                          // the connection
static int writing;                                            // how many are in net_write now
static uint8_t segment[2048];                                  // the last one that came in ...
static int length, used;                                       // ... how long it is, and how much of it net_read gave away
static uint64_t received;

#ifdef WIFI
static struct settings conf;

void net_start(const struct settings *s)
{
    conf = *s;
    wifi_start(s);
}

bool net_use(int type)
{
    static const char me[] = "rpi-vnc-baremetal";
    const struct settings *s = &conf;
    auto kind = (TNetDeviceType)type;
    auto n = s->fixed ? new CNetSubSystem(s->address, s->mask, s->gateway, s->dns, me, kind) : new CNetSubSystem(0, 0, 0, 0, me, kind);
    if (!n->Initialize(FALSE)) return false;
    net = n;
    return true;
}

struct network net_state(void)
{
    struct network n = { wifi_state(), false, "" };
    n.cable = net && n.wifi == WIFI_JOINED;
    const CIPAddress *ip = net ? net->GetConfig()->GetIPAddress() : NULL;
    if (!ip || ip->IsNull()) return n;
    const u8 *a = ip->Get();
    text(n.address, sizeof n.address, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
    return n;
}

// The Wi-Fi chip has an interrupt line of its own to its SDIO controller. "wfi" does not sleep when an interrupt came in between.
void net_sleep(void)
{
    enum { INTERRUPT = 0x30, CARD = 1 << 8 };
    asm volatile("msr DAIFSet, #2");
    if (!net || !(read32(ARM_EMMC_BASE + INTERRUPT) & CARD)) asm volatile("dsb sy; wfi");
    asm volatile("msr DAIFClr, #2");
}
#else
void net_start(const struct settings *s)
{
    static const char me[] = "rpi-vnc-baremetal";
    net = s->fixed ? new CNetSubSystem(s->address, s->mask, s->gateway, s->dns, me) : new CNetSubSystem(0, 0, 0, 0, me);
    if (!net->Initialize(FALSE)) net = NULL;
}

struct network net_state(void)
{
    struct network n = { net != NULL, false, "" };
    if (!net) return n;
    const CIPAddress *ip = net->GetConfig()->GetIPAddress();
    n.cable = net->GetNetDeviceLayer()->IsRunning();
    if (ip->IsNull()) return n;
    const u8 *a = ip->Get();
    text(n.address, sizeof n.address, "%d.%d.%d.%d", a[0], a[1], a[2], a[3]);
    return n;
}

void net_sleep(void)
{
    if (net) static_cast<CBcm54213Device *>(CNetDevice::GetNetDevice(NetDeviceTypeEthernet))->SleepUntilInterrupt();
}
#endif

// ---- names

static int find(const char *host, const char *server, struct found *list, int max)     // asks everybody on this network (mDNS)
{
    static const u8 everybody[] = { 224, 0, 0, 251 };
    struct finder *f = find_new(host, server);
    uint8_t *packet = new uint8_t[1600];
    CSocket socket(net, IPPROTO_UDP);
    int count = 0;
    size_t old = 0;                                            // length of the last question
    int more = 0;                                              // how many we have asked without waiting
    for (uint32_t start = now(), asked = start - 1000; f && now() - start < 1200 && !(host && count);) {
        size_t n = find_question(f, packet, 1400);
        bool other = n != old && more < 3;                     // an answer has led to another question: at once
        if (other || now() - asked >= 300) {                   // and the same one again, as a packet may get lost
            if (n) socket.SendTo(packet, n, MSG_DONTWAIT, CIPAddress(everybody), FIND_PORT);
            socket.SetOptionReceiveTimeout(50000);
            more = other ? more + 1 : 0;
            asked = now();
            old = n;
        }
        CIPAddress from;
        u16 port;
        int got = socket.ReceiveFrom(packet, 1600, 0, &from, &port);
        if (got <= 0 || port != FIND_PORT) continue;           // nobody else may answer such questions
        find_answer(f, packet, got, from.Get());
        count = find_result(f, list, max);
    }
    delete[] packet;
    if (f) find_free(f);
    return count;
}

int net_servers(const char *name, struct found *list, int max) { return find(NULL, name, list, max); }

bool net_lookup(const char *host, uint8_t address[4])
{
    size_t n = strlen(host);
    bool local = n > 6 && !strcasecmp(host + n - 6, ".local");
    CIPAddress ip;
    if (!local && CDNSClient(net).Resolve(host, &ip)) {
        ip.CopyTo(address);
        return true;
    }
    if (!local && strchr(host, '.')) return false;
    char name[140];                                            // "mac" is no name of the internet, but there may be a mac.local
    text(name, sizeof name, local ? "%s" : "%s.local", host);
    struct found f;
    if (!find(name, NULL, &f, 1)) return false;
    memcpy(address, f.address, 4);
    return true;
}

// ---- the connection

const char *net_connect(const uint8_t address[4], int port)
{
    line = new CSocket(net, IPPROTO_TCP);
    int e = line->Connect(CIPAddress(address), port);
    if (e >= 0) {
        line->SetOptionReceiveTimeout(250000);
        length = used = 0;
        return NULL;
    }
    net_close();
    if (e == -NET_ERROR_CONNECTION_REFUSED || e == -NET_ERROR_CONNECTION_RESET)
        return "The computer is there, but no VNC server runs on it";
    net->GetNetworkLayer()->ForgetNeighbors();                 // it may have another network card now
    return "Nothing answers at this address";
}

bool net_read(void *to, size_t n, bool (*go_on)(void))
{
    for (uint8_t *p = (uint8_t *)to; n;) {
        if (used == length) {
            if (!line || !go_on()) return false;
            int got = line->Receive(segment, sizeof segment, 0);
            if (got <= 0 && got != -NET_ERROR_WOULD_BLOCK) return false;
            used = 0;
            length = got > 0 ? got : 0;
            received += length;
        }
        size_t k = length - used;
        if (k > n) k = n;
        memcpy(p, segment + used, k);
        used += k;
        p += k;
        n -= k;
    }
    return true;
}

const char *net_write(const void *from, size_t n)
{
    static const char closed[] = "the server closed the connection";
    if (!line) return closed;
    writing++;                                                 // Send lets others work, and one of them may want to close the line
    int sent = line->Send(from, n, MSG_DONTWAIT);
    writing--;
    return sent == (int)n ? NULL : sent == -NET_ERROR_WOULD_BLOCK ? "the server does not listen to us any more" : closed;
}

void net_close(void)
{
    CSocket *old = line;
    line = NULL;
    while (writing) let_others();
    delete old;
}

uint64_t net_bytes(void) { return received; }
