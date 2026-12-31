// This Pi on the network, names, and the one connection to the VNC server. OpenWrt (netifd) switches the port on and asks for an address;
// this only looks at what it has got.
#include "linux.h"
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static int port = -1;                                          // a socket for questions about the network port
static int line = -1;                                          // the connection to the server
static uint8_t segment[65536];                                 // a part that came in ...
static size_t length, used;                                    // ... how long it is, and how much of it net_read gave away
static uint64_t received;

void net_start(const struct settings *s)
{
    port = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
#ifdef WIFI
    wifi_start(s);
#endif
}

static bool ask(unsigned long question, struct ifreq *answer)
{
    *answer = { };
    strcpy(answer->ifr_name, PORT);
    return !ioctl(port, question, answer);
}

static bool own_address(struct in_addr *to)
{
    struct ifreq r;
    if (!ask(SIOCGIFADDR, &r)) return false;
    *to = ((struct sockaddr_in *)&r.ifr_addr)->sin_addr;
    return to->s_addr;
}

struct network net_state(void)
{
    struct network n = { };
    struct ifreq r;
#ifdef WIFI
    n.wifi = wifi_state();
    n.cable = n.wifi == WIFI_JOINED;
#else
    n.port = ask(SIOCGIFFLAGS, &r);
    n.cable = n.port && (!(r.ifr_flags & IFF_UP) || r.ifr_flags & IFF_RUNNING);        // not switched on yet: nobody knows
#endif
    struct in_addr a;
    if (ask(SIOCGIFFLAGS, &r) && r.ifr_flags & IFF_UP && own_address(&a)) inet_ntop(AF_INET, &a, n.address, sizeof n.address);
    return n;
}

// ---- names

static int find(const char *host, const char *server, struct found *list, int max)     // asks everybody on this network (mDNS)
{
    enum { ROOM = 9000 };                                      // the longest answer that the rules allow
    struct sockaddr_in everybody = { }, from;
    everybody.sin_family = AF_INET, everybody.sin_port = htons(FIND_PORT), everybody.sin_addr.s_addr = htonl(0xe00000fb);      // 224.0.0.251
    struct in_addr own;
    struct finder *f = find_new(host, server);
    auto packet = (uint8_t *)malloc(ROOM);
    const int s = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0), far = 255;
    if (own_address(&own)) setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, &own, sizeof own);       // without a router there is no other hint
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &far, sizeof far);
    int count = 0, more = 0;                                   // more: how many we have asked without waiting
    size_t old = 0;                                            // length of the last question
    for (uint32_t start = now(), asked = start - 1000; f && packet && s >= 0 && now() - start < 1200 && !(host && count);) {
        const size_t n = find_question(f, packet, 1400);
        const bool other = n != old && more < 3;               // an answer has led to another question: at once
        if (other || now() - asked >= 300) {                   // and the same one again, as a packet may get lost
            if (n) sendto(s, packet, n, 0, (struct sockaddr *)&everybody, sizeof everybody);
            more = other ? more + 1 : 0;
            asked = now();
            old = n;
        }
        let_others(20);
        for (;;) {
            socklen_t size = sizeof from;
            const ssize_t got = recvfrom(s, packet, ROOM, 0, (struct sockaddr *)&from, &size);
            if (got < 0) break;
            if (from.sin_port != htons(FIND_PORT)) continue;   // nobody else may answer such questions
            find_answer(f, packet, got, (const uint8_t *)&from.sin_addr);
        }
        count = find_result(f, list, max);
    }
    if (s >= 0) close(s);
    free(packet);
    if (f) find_free(f);
    return count;
}

int net_servers(const char *name, struct found *list, int max) { return find(NULL, name, list, max); }

// The library's question to the DNS server stops everything until the answer is there. So another thread asks. Who is the last to
// leave throws the question away.
struct question { char host[128]; uint8_t address[4]; int done, users; };

static void leave(struct question *q) { if (!__atomic_sub_fetch(&q->users, 1, __ATOMIC_ACQ_REL)) free(q); }

static void *ask_dns(void *arg)
{
    auto q = (struct question *)arg;
    struct addrinfo hints = { }, *list = NULL;
    hints.ai_family = AF_INET, hints.ai_socktype = SOCK_STREAM;
    const bool known = !getaddrinfo(q->host, NULL, &hints, &list) && list;
    if (known) memcpy(q->address, &((struct sockaddr_in *)list->ai_addr)->sin_addr, 4);
    if (list) freeaddrinfo(list);
    __atomic_store_n(&q->done, known ? 1 : -1, __ATOMIC_RELEASE);
    leave(q);
    return NULL;
}

static bool dns(const char *host, uint8_t address[4])
{
    auto q = (struct question *)calloc(1, sizeof(struct question));
    pthread_t thread;
    if (!q) return false;
    text(q->host, sizeof q->host, "%s", host);
    q->users = 2;
    if (pthread_create(&thread, NULL, ask_dns, q)) return free(q), false;
    pthread_detach(thread);
    int done = 0;
    for (const uint32_t start = now(); !(done = __atomic_load_n(&q->done, __ATOMIC_ACQUIRE)) && now() - start < 12000;) let_others(20);
    if (done > 0) memcpy(address, q->address, 4);
    leave(q);
    return done > 0;
}

bool net_lookup(const char *host, uint8_t address[4])
{
    const size_t n = strlen(host);
    const bool local = n > 6 && !strcasecmp(host + n - 6, ".local");
    if (inet_pton(AF_INET, host, address) == 1) return true;
    if (!local && dns(host, address)) return true;
    if (!local && strchr(host, '.')) return false;
    char name[140];                                            // "mac" is no name of the internet, but there may be a mac.local
    text(name, sizeof name, local ? "%s" : "%s.local", host);
    struct found f;
    if (!find(name, NULL, &f, 1)) return false;
    memcpy(address, f.address, 4);
    return true;
}

// ---- the connection

const char *net_connect(const uint8_t address[4], int to)
{
    struct sockaddr_in server = { };
    const int at_once = 1;
    server.sin_family = AF_INET, server.sin_port = htons(to);
    memcpy(&server.sin_addr, address, 4);
    net_close();
    line = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    setsockopt(line, IPPROTO_TCP, TCP_NODELAY, &at_once, sizeof at_once);              // a key is a small packet, and should not wait
    int error = connect(line, (struct sockaddr *)&server, sizeof server) ? errno : 0;
    for (const uint32_t start = now(); error == EINPROGRESS && now() - start < 8000;) {
        let_others(10);
        struct pollfd p = { line, POLLOUT, 0 };
        socklen_t size = sizeof error;
        if (poll(&p, 1, 0) > 0) getsockopt(line, SOL_SOCKET, SO_ERROR, &error, &size);
    }
    length = used = 0;
    if (!error) return picture_ends(), nullptr;                // the one of the last server
    net_close();
    return error == ECONNREFUSED || error == ECONNRESET ? "The computer is there, but no VNC server runs on it" : "Nothing answers at this address";
}

int net_line(void) { return line; }

bool net_waits(void)
{
    struct pollfd p = { line, POLLIN, 0 };
    return line >= 0 && poll(&p, 1, 0) > 0;
}

bool net_read(void *to, size_t n, bool (*go_on)(void))
{
    for (uint8_t *p = (uint8_t *)to; n;) {
        if (used == length) {
            if (line < 0 || !go_on()) return false;
            const ssize_t got = recv(line, segment, sizeof segment, 0);
            if (!got || (got < 0 && errno != EAGAIN && errno != EINTR)) return false;
            used = 0;
            length = got > 0 ? got : 0;
            received += length;
            if (!length) wait(250, true);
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
    if (line >= 0) {
        const ssize_t sent = send(line, from, n, MSG_NOSIGNAL);
        if (sent == (ssize_t)n) return NULL;
        if (sent >= 0 || errno == EAGAIN) return "the server does not listen to us any more";
    }
    return "the server closed the connection";
}

void net_close(void)
{
    if (line >= 0) close(line);
    line = -1;
}

uint64_t net_bytes(void) { return received; }
