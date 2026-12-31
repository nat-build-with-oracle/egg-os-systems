// The other side of ../../src/pi/pi.h in a web page: what main.cpp, screen.cpp, net.cpp and usb.cpp are on the bare Pi. The hardware
// is played by board.js, which is Module.board here. ../../src/pi/view.cpp and ../../src/core are the same files as on the Pi.
#include "pi.h"
#include <circle/stand-in.h>
#include <emscripten.h>
#include <emscripten/heap.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

// Pointers have 64 bits, as on the Pi: src/core counts on it. For JavaScript that is a BigInt, so Number() comes first
EM_JS(double, board_clock, (void), { return Module.board.clock(); });                   // ms since the power went on
EM_JS(void, board_serial, (const char *line, int n), { Module.board.serial(UTF8ToString(Number(line), n)); });
EM_JS(void, board_monitor, (const void *at, int w, int h), { Module.board.monitor(HEAPU8.buffer, Number(at), w, h); });
EM_JS(void, board_show, (int x, int y, int w, int h), { Module.board.show(x, y, w, h); });
EM_JS(bool, board_cable, (void), { return Module.board.network.cable; });
EM_JS(void, board_ask, (const void *at, int n), { Module.board.network.ask(HEAPU8.slice(Number(at), Number(at) + n)); });
EM_JS(int, board_answer, (void *to, int n), { return Module.board.network.answer(HEAPU8.subarray(Number(to), Number(to) + n)); });
EM_JS(void, board_connect, (int a, int b, int c, int d, int port), { Module.board.network.connect([a, b, c, d].join("."), port); });
EM_JS(int, board_line, (void), { return Module.board.network.state(); });
EM_JS(int, board_receive, (void *to, int n), { return Module.board.network.receive(HEAPU8.subarray(Number(to), Number(to) + n)); });
EM_JS(void, board_send, (const void *at, int n), { Module.board.network.send(HEAPU8.slice(Number(at), Number(at) + n)); });
EM_JS(void, board_hang_up, (void), { Module.board.network.hangUp(); });

enum { CALLING, OPEN, REFUSED, NO_ANSWER, CLOSED };            // board_line()

// ---- taking turns: each task has a stack of its own (a "fiber"), and the page calls turn() for each of its pictures

static CTask *tasks[4], *running;
static int task_count;
static emscripten_fiber_t page;                                // where turn() goes on
static bool asleep;

u64 CTimer::GetClockTicks64(void) { return board_clock() * 1000; }
uint32_t now(void) { return CTimer::GetClockTicks64() / 1000; }

static void begin(void *task)
{
    ((CTask *)task)->Run();
    abort();                                                   // none of them ever ends
}

CTask::CTask(unsigned stack)
{
    const size_t unwound = 65536;                              // where Asyncify keeps the local variables of who waits
    emscripten_fiber_init(&fiber, begin, this, aligned_alloc(16, stack), stack, aligned_alloc(16, unwound), unwound);
    tasks[task_count++] = this;
}

static bool ready(const CTask *t) { return CTimer::GetClockTicks64() >= t->wake || (t->listens && board_line() != CALLING && board_receive(NULL, 0)); }

static void wait(unsigned ms, bool listens)
{
    CTask *t = running;
    t->wake = ms ? CTimer::GetClockTicks64() + ms * 1000 : 0;
    t->listens = listens;
    emscripten_fiber_swap(&t->fiber, &page);
}

void let_others(unsigned ms) { wait(ms, false); }

void net_sleep(void)                                           // until the page calls again
{
    asleep = true;
    wait(0, false);
}

extern "C" EMSCRIPTEN_KEEPALIVE void turn(void)
{
    static char unwound[65536];
    if (!page.stack_base) emscripten_fiber_init_from_current_context(&page, unwound, sizeof unwound);
    const uint64_t end = CTimer::GetClockTicks64() + 12000;    // the page wants to live, too
    asleep = false;
    do {
        for (int i = 0; i < task_count; i++) {
            if (!ready(tasks[i])) continue;
            running = tasks[i];
            emscripten_fiber_swap(&page, &running->fiber);
        }
    } while (!asleep && CTimer::GetClockTicks64() < end);
}

CScheduler *CScheduler::Get(void) { static CScheduler s; return &s; }

boolean CScheduler::EnumerateTasks(boolean (*look)(CTask *, const char *, TTaskState, TTaskFlags, void *), void *ctx)
{
    for (int i = 0; i < task_count; i++) {
        CTask *t = tasks[i];
        if (!look(t, t->name, ready(t) ? TaskStateReady : TaskStateSleeping, t == running ? TaskFlagRunning : TaskFlagNone, ctx)) return false;
    }
    return true;
}

// ---- memory, chance

CMemorySystem *CMemorySystem::Get(void) { static CMemorySystem m; return &m; }
size_t CMemorySystem::GetMemSize(void) const { return emscripten_get_heap_size(); }
size_t CMemorySystem::GetHeapFreeSpace(int heap) const
{
    return heap == HEAP_LOW ? emscripten_get_heap_size() - (uintptr_t)sbrk(0) + mallinfo().fordblks : 0;
}
void *CMemorySystem::HeapAllocate(size_t size, int) { return malloc(size); }

CCPUThrottle *CCPUThrottle::Get(void) { static CCPUThrottle t; return &t; }

uint32_t CBcmRandomNumberGenerator::GetNumber(void)
{
    uint32_t n = 0;
    getentropy(&n, sizeof n);                                  // the browser's crypto.getRandomValues
    return n;
}

// ---- main.cpp

static char card[65536];                                       // vnc.txt

void say(const char *fmt, ...)
{
    char line[400];
    uint32_t ms = now();
    int n = text(line, sizeof line, "[%4u.%u] ", ms / 1000, ms / 100 % 10);
    va_list a;
    va_start(a, fmt);
    n += text_list(line + n, sizeof line - n, fmt, a);
    va_end(a);
    board_serial(line, n);
}

class Main : public CTask
{
public:
    Main(size_t n) : CTask(256 * 1024), size(n) { SetName("main"); }
    void Run(void) override
    {
        static struct settings s;
        say("rpi-vnc-baremetal in a web browser");
        settings_read(&s, card, size);
        if (*s.error) say("%s", s.error);
        if (s.wifi || s.start) say("%s in vnc.txt does nothing in this version", s.wifi ? "wifi" : "start");
        if (s.idle_dns) say("dns in vnc.txt does nothing, it needs a fixed address");
        view(&s);
    }

private:
    size_t size;
};

extern "C" EMSCRIPTEN_KEEPALIVE char *card_at(void) { return card; }
extern "C" EMSCRIPTEN_KEEPALIVE void power_on(int n) { new Main(n); }

// ---- screen.cpp: the page shows this memory on a canvas, which wants red in the lowest byte

struct canvas screen;
int screen_turned;                                             // nobody turns this one
static uint32_t *shown;

bool screen_open(int w, int h, int)
{
    if (w < 1 || h < 1 || w > 1920 || h > 1080) w = 1280, h = 720;
    screen = { (uint32_t *)calloc((size_t)w * h, 4), w, h };
    shown = (uint32_t *)malloc((size_t)w * h * 4);
    if (!screen.px || !shown) return false;
    board_monitor(shown, w, h);
    screen_show({ 0, 0, w, h });
    return true;
}

void screen_show(struct rect r)
{
    if (r.w < 1 || r.h < 1) return;
    for (int y = r.y; y < r.y + r.h; y++) {
        const uint32_t *from = screen.px + (size_t)y * screen.w + r.x;
        uint32_t *to = shown + (size_t)y * screen.w + r.x;
        for (int x = 0; x < r.w; x++) to[x] = 0xff000000 | (from[x] & 0xff) << 16 | (from[x] & 0xff00) | (from[x] >> 16 & 0xff);
    }
    board_show(r.x, r.y, r.w, r.h);
}

// ---- net.cpp. The names are asked for with real mDNS packets, and the connection carries real VNC; only the network is played

static bool fixed;
static uint8_t own[4] = { 192, 0, 2, 10 };                     // from the documentation of the internet: nobody has such an address
static uint32_t started, linked;                               // when: net_start, and when the cable was seen
static bool has_cable, has_address;
static uint8_t segment[2048];                                  // as on the Pi: a part that came in ...
static int length, used;                                       // ... how long it is, and how much of it net_read gave away
static bool line;                                              // there is a connection
static uint64_t received;

void net_start(const struct settings *s)
{
    fixed = s->fixed;
    if (fixed) memcpy(own, s->address, 4);
    started = now();
}

struct network net_state(void)                                 // a port and a DHCP server need their time, and here they take it, too
{
    struct network n = { true, now() - started > 1000 && board_cable(), "" };
    if (n.cable && !has_cable) linked = now();
    has_cable = n.cable;
    if (n.cable && now() - linked > (fixed ? 1000 : 2000)) has_address = true;
    if (has_address) text(n.address, sizeof n.address, "%d.%d.%d.%d", own[0], own[1], own[2], own[3]);
    return n;
}

static int find(const char *host, const char *server, struct found *list, int max)
{
    uint8_t packet[1400];
    struct finder *f = find_new(host, server);
    int count = 0;
    size_t old = 0;
    for (uint32_t start = now(), asked = start; f && now() - start < 1200 && !(host && count);) {
        size_t n = find_question(f, packet, sizeof packet);
        if (n && (n != old || now() - asked >= 300)) {
            board_ask(packet, n);
            asked = now();
            old = n;
        }
        let_others(50);
        while ((n = board_answer(packet, sizeof packet)) > 4) find_answer(f, packet + 4, n - 4, packet);       // first who sent it
        count = find_result(f, list, max);
    }
    if (f) find_free(f);
    return count;
}

int net_servers(const char *name, struct found *list, int max) { return find(NULL, name, list, max); }

bool net_lookup(const char *host, uint8_t address[4])          // there is no DNS server in this network
{
    int part = 0, value = -1;
    for (const char *p = host;; p++) {
        if (*p >= '0' && *p <= '9' && value < 256) value = (value < 0 ? 0 : value * 10) + *p - '0';
        else if ((*p == '.' || !*p) && value >= 0 && value < 256 && part < 4) address[part++] = value, value = -1;
        else break;
        if (!*p && part == 4) return true;
        if (!*p) break;
    }
    const size_t n = strlen(host);
    char name[140];
    text(name, sizeof name, n > 6 && !strcasecmp(host + n - 6, ".local") ? "%s" : "%s.local", host);
    struct found f;
    if (!find(name, NULL, &f, 1)) return false;
    memcpy(address, f.address, 4);
    return true;
}

const char *net_connect(const uint8_t address[4], int port)
{
    board_connect(address[0], address[1], address[2], address[3], port);
    while (board_line() == CALLING) let_others(20);
    length = used = 0;
    line = board_line() == OPEN;
    if (line) return NULL;
    return board_line() == REFUSED ? "The computer is there, but no VNC server runs on it" : "Nothing answers at this address";
}

bool net_read(void *to, size_t n, bool (*go_on)(void))
{
    for (uint8_t *p = (uint8_t *)to; n;) {
        if (used == length) {
            if (!line || !go_on()) return false;
            used = 0;
            length = board_receive(segment, sizeof segment);
            if (length < 0) return length = 0, false;
            if (!length) wait(250, true);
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
    if (!line || board_line() != OPEN) return "the server closed the connection";
    board_send(from, n);
    return NULL;
}

void net_close(void)
{
    if (line) board_hang_up();
    line = false;
}

uint64_t net_bytes(void) { return received; }

// ---- usb.cpp: a keyboard that speaks the simple language of the BIOS, and a tablet that points at a place. page.js writes their
// reports; keys.c, hid.c and mouse.c read them as those of a real device

#define QUEUE 256
static struct event { bool keyboard; uint8_t size, data[8]; } queue[QUEUE];
static unsigned written, taken;                                // how many, since the start
static struct hid_pointer tablet;

static const uint8_t about_tablet[] = {                        // its HID report descriptor
    0x05, 1, 0x09, 2, 0xa1, 1, 0x09, 1, 0xa1, 0,               // a mouse
    0x05, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 3, 0x81, 2, 0x75, 5, 0x95, 1, 0x81, 1,         // three buttons; 5 bits of nothing
    0x05, 1, 0x09, 0x30, 0x09, 0x31, 0x26, 0xff, 0x7f, 0x75, 16, 0x95, 2, 0x81, 2,     // x and y: a place, 0 to 32767
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 1, 0x81, 6, 0xc0, 0xc0,         // the wheel
};

extern "C" EMSCRIPTEN_KEEPALIVE void usb_report(bool keyboard, int size, uint32_t low, uint32_t high)          // its bytes, the first one lowest
{
    if (written - taken >= (size && !keyboard ? QUEUE / 2 : QUEUE)) return;            // there is always room for a key that goes up
    struct event *e = &queue[written++ % QUEUE];
    e->keyboard = keyboard;
    e->size = size;
    memcpy(e->data, &low, 4);
    memcpy(e->data + 4, &high, 4);
}

extern "C" EMSCRIPTEN_KEEPALIVE int on_screen(void) { return view_shows(); }
extern "C" EMSCRIPTEN_KEEPALIVE void show_remote(void) { view_remote(); }

void usb_start(const struct keys *)
{
    say("input: the keyboard of this browser (keyboard)");
    if (hid_parse(&tablet, 1, about_tablet, sizeof about_tablet)) say("input: the mouse of this browser (points at a place)");
}

bool usb_events(struct keys *k, struct mouse *m)
{
    if (taken == written) return false;
    for (; taken != written; taken++) {
        const struct event *e = &queue[taken % QUEUE];
        m->device = 0;
        if (e->keyboard) keys_report(k, 0, e->data[0], e->data + 2, now());
        else if (e->size) hid_read(&tablet, e->data, e->size, m);
        else mouse_unplugged(m, 0);
    }
    return true;
}
