// wasi-pi: runs WebAssembly programs on a Raspberry Pi 3 A+ without Linux. It comes over the network by net-boot-pi, and fetches its program from the same server. Circle, the
// network and the monitor are on core 0. The program has core 1, behind a wall: core.h
#include "kernel.h"
#include "core.h"
#include "plan.h"
#include "sha256.h"
#include <arrived.h>                                           // of ../../net-boot-pi
#include <circle/bcmwatchdog.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/gpiopin.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/memory.h>
#include <circle/netdevice.h>
#include <circle/sched/task.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/timer.h>
#include <monocypher-ed25519.h>
#include <string.h>

enum { LOST = 120000, BUTTON = 17, SURE = 20 };                // ms; the pin of the ReSpeaker HAT; so many ms it has to stay the same, because a contact bounces

uint64_t clock_us(void) { return CTimer::GetClockTicks64(); }
uint32_t now(void) { return (uint32_t)(clock_us() / 1000); }

// ---- the serial port: the text of the program, and lines of the kernel that begin with [the time]. It is slow. Nobody waits for it: if it is far behind, text is left out

enum { RING = 1 << 16 };
static CSerialDevice *port;
static CSpinLock serial_lock(IRQ_LEVEL);
static char ring[RING], last_sent = '\n';
static uint32_t ring_put, ring_got;
static uint64_t left_out;

static void serial_flush(void)
{
    alone me(serial_lock);
    while (ring_got != ring_put) {
        uint32_t n = ring_put - ring_got;
        if (n > RING - ring_got % RING) n = RING - ring_got % RING;
        const int went = port->Write(ring + ring_got % RING, n);
        if (went <= 0) return;
        ring_got += (uint32_t)went;
    }
}

static void serial_put(const char *s, size_t n, bool always)
{
    {
        alone me(serial_lock);
        const uint32_t keep = always ? 16 : 2048;              // for the lines of the kernel there is always some room
        if (left_out && RING - (ring_put - ring_got) > RING / 2) {
            char line[80];
            const int some = text(line, sizeof line, "\r\n[%u bytes were left out here]\r\n", (unsigned)left_out);
            for (int i = 0; i < some; i++) ring[ring_put++ % RING] = line[i];
            left_out = 0;
        }
        for (; n; s++, n--) {
            if (RING - (ring_put - ring_got) < keep) { left_out += n; break; }
            if (*s == '\n' && last_sent != '\r') ring[ring_put++ % RING] = '\r';
            ring[ring_put++ % RING] = last_sent = *s;
        }
    }
    serial_flush();
}

void say(const char *format, ...)
{
    char line[400];
    va_list a;
    va_start(a, format);
    int n = text(line, sizeof line, "%s[%4u.%03u] ", last_sent == '\n' ? "" : "\n", now() / 1000, now() % 1000);
    n += text_list(line + n, sizeof line - (size_t)n - 1, format, a);
    va_end(a);
    line[n++] = '\n';
    serial_put(line, (size_t)n, true);
}

static void tell(int ink, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void tell(int ink, const char *format, ...)             // to the monitor and to the serial port
{
    static bool begun;
    char line[360];
    va_list a;
    va_start(a, format);
    int n = text_list(line, sizeof line - 1, format, a);
    va_end(a);
    say("%s", line);
    line[n++] = '\n';
    if (begun && last_sent != '\n') monitor_put(ink, "\n", 1);
    begun = true;
    monitor_put(ink, line, (size_t)n);
}

static char column = '\n';                                     // the last letter of the program on the monitor
void program_says(bool errors, const char *from, size_t n)
{
    serial_put(from, n, false);
    monitor_put(errors ? INK_ERRORS : INK_USUAL, from, n);
    column = from[n - 1];
}

class Drivers : public CDevice                                 // Circle's own messages, without the colours for a terminal
{
public:
    int Write(const void *from, size_t n) override
    {
        const char *s = (const char *)from;
        char line[200];
        size_t used = 0;
        for (size_t i = 0; i < n; i++) {
            if (s[i] == 27) while (i + 1 < n && s[i] != 'm') i++;
            else if (s[i] >= ' ' && used < sizeof line - 1) line[used++] = s[i];
        }
        line[used] = 0;
        if (used) say("%s", line);
        return (int)n;
    }
};

static void panic(void)                                        // a fault in the kernel itself. Circle stops everything after this, and so the watchdog bites
{
    for (const uint64_t until = clock_us() + 2000000; ring_got != ring_put && clock_us() < until; ) serial_flush();
}

// ---- time for the others. The main task says that it lives by coming here; if it hangs anywhere for two minutes, the watchdog starts the board again

static volatile uint32_t alive;
void rest(unsigned ms) { alive = now(), let_others(ms); }

class Guard : public CTask
{
public:
    Guard(void) { SetName("guard"); }
    void Run(void) override
    {
        static CBcmWatchdog watchdog;
        for (;; CScheduler::Get()->MsSleep(1000)) if (now() - alive < LOST) watchdog.Start();
    }
};

// ---- the program that runs: its text, pictures, input, the button, and its end

static struct wish wish;                                       // of the program that runs, or ran last
static char last_state[200];                                   // how the last one ended, for the line at the bottom
static int last_ink = INK_USUAL;

class Runner : public CTask
{
public:
    Runner(void) { SetName("runner"); }
    void Run(void) override
    {
        CGPIOPin pin(BUTTON, GPIOModeInputPullUp);             // nothing there, or not pressed: high
        for (;; CScheduler::Get()->usSleep(300)) {
            struct result r;
            if (program_serve(&r)) ended(&r);
            if (program_runs()) picture();
            button(pin.Read() == LOW);
            keys();
            time();
            serial_flush();
            monitor_draw();
        }
    }

private:
    void ended(const struct result *r)
    {
        const bool good = r->good && !r->code;
        if (good) picture();                                   // it may have come just before the end
        char how[260];
        if (r->good) text(how, sizeof how, "ended with code %u", r->code);
        else text(how, sizeof how, "%s", r->why);
        if (column != '\n') monitor_put(INK_KERNEL, "\n", 1);
        column = '\n';
        tell(good ? INK_GOOD : INK_BAD, "%s: %s, after %u.%03u s", wish.name, how, r->ms / 1000, r->ms % 1000);
        say("%s: %u KB of memory, %u KB with the engine and the files", wish.name, (unsigned)(r->memory >> 10), (unsigned)(r->most >> 10));
        text(last_state, sizeof last_state, "%s: %s", wish.name, how);
        monitor_state(last_ink = good ? INK_GOOD : INK_BAD, "%s", last_state);
        monitor_again(!good);
    }

    void picture(void)
    {
        struct shared *const p = program_page;
        const uint32_t wants = __atomic_load_n(&p->show, __ATOMIC_ACQUIRE);
        if (wants == p->shown || (int)(wants & 255) >= screen.pages) return;
        monitor_picture((int)(wants & 255));
        p->shown_at = turn_time(turn_number(clock_us()) + 1) * 1000;
        __atomic_store_n(&p->shown, wants, __ATOMIC_RELEASE);
        core_nudge();
    }

    void button(bool is_down)
    {
        static uint32_t since, presses;
        static bool down, was;
        if (is_down != was) was = is_down, since = now();
        if (is_down != down && now() - since >= SURE) {
            down = is_down, presses += down;
            say("button: %s, %u", down ? "down" : "up", presses);
        }
        if (program_page->button == (presses << 1 | down)) return;
        program_page->button = presses << 1 | down;
        core_nudge();
    }

    void keys(void)                                            // from the serial port, for the input of the program
    {
        char in[64];
        const int n = port->Read(in, sizeof in);
        for (int i = 0; i < n; i++) {
            if (in[i] == 4) { program_input_ends(); continue; }                // Ctrl-D
            if (in[i] == '\r') in[i] = '\n';
            program_input(in + i, 1);
            if (program_runs()) serial_put(in + i, 1, false);  // so that whoever types sees it
        }
    }

    void time(void)
    {
        static uint32_t told;
        struct shared *const p = program_page;
        turn_look();
        p->turn_length = screen.turn ? (turn_time(1000) - turn_time(0)) : 16666667;
        p->turn_from = turn_time(turn_number(clock_us())) * 1000;
        p->date = network_date;
        if (!program_runs() || now() - told < 250) return;
        told = now();
        const unsigned s = program_since() / 1000;
        monitor_state(INK_USUAL, "%s   %u:%02u   %u.%u MB", wish.name, s / 60, s % 60, (unsigned)(p->memory >> 20), (unsigned)((p->memory >> 10) % 1024 * 10 / 1024));
    }
};

class Asker : public CTask                                     // what the program wants from the network. A task of its own: an answer may take a while
{
public:
    Asker(void) { SetName("asker"); }
    void Run(void) override
    {
        struct shared *const p = program_page;
        for (;; CScheduler::Get()->MsSleep(1)) {
            const uint32_t wants = __atomic_load_n(&p->get, __ATOMIC_ACQUIRE);
            if (!program_runs() || wants == p->get_done) continue;
            const unsigned who = program_number();
            char address[PATH_ROOM];
            memcpy(address, p->get_path, sizeof address);      // now nobody can change it any more
            address[sizeof address - 1] = 0;
            const uint32_t error = ask(address);
            if (!program_runs() || program_number() != who) continue;          // it has not waited
            p->get_error = error, p->get_status = (uint32_t)r.status, p->get_size = (uint32_t)r.n;
            if (!error) memcpy(p->get_bytes, r.to, r.n);
            __atomic_store_n(&p->get_done, wants, __ATOMIC_RELEASE);
            core_nudge();
        }
    }

private:
    struct request r = { };
    uint32_t ask(const char *address)
    {
        enum { ACCESS = 2, HOSTUNREACH = 23, INVAL = 28 };     // errors, by the numbers of WASI
        static char host[WISH_HOST + 1], *const answer = new char[GET_ROOM + FRAME_BUFFER_SIZE];
        unsigned at;
        const char *path;
        r = { };
        const enum ask what = wish_ask(&wish, address, host, &at, &path);
        if (what == ASK_NONSENSE) return INVAL;
        if (what == ASK_NOT_ALLOWED) return say("%s may not ask for %s: its plan does not name this server", wish.name, address), ACCESS;
        r.host = what == ASK_HOME ? settings.host : host, r.port = what == ASK_HOME ? settings.port : at, r.path = path;
        r.to = answer, r.most = GET_ROOM;
        if (network_get(&r)) return 0;
        return say("%s asked for %s. %s", wish.name, address, r.why), HOSTUNREACH;
    }
};

// ---- the program that comes: asks the server again and again. Another plan than the last one is another program

static char trouble[200];
#define WRONG(...) (text(trouble, sizeof trouble, __VA_ARGS__), (const char *)trouble)

static const char *load(const char *what, const char *called, char *to, const struct sum_of *want)
{
    char path[80];
    uint8_t is[32];
    struct sha256 sum;
    sha256_begin(&sum);
    text(path, sizeof path, "/%s-program/%s", settings.system, what);
    struct request r = { };
    r.host = settings.host, r.port = settings.port, r.path = path, r.to = to, r.most = r.exact = want->size, r.sum = &sum;
    if (!network_get(&r)) return WRONG("%s: %s", called, r.why);
    sha256_end(&sum, is);
    return memcmp(is, want->sum, sizeof is) ? WRONG("REFUSED: %s is not what the server said (SHA-256). It was damaged or changed on the way", called) : NULL;
}

static const char *look(void)                                  // NULL: all is well
{
    static char paper[WISH_LONGEST + FRAME_BUFFER_SIZE], last[WISH_LONGEST], path[80];
    static size_t last_n;
    static const char *last_wrong;
    static char wrong_text[200];
    static struct wish next;
    static int place;                                          // where the next one goes. The other one runs meanwhile
    text(path, sizeof path, "/%s-program/plan", settings.system);
    struct request r = { };
    r.host = settings.host, r.port = settings.port, r.path = path, r.to = paper, r.most = WISH_LONGEST;
    if (!network_get(&r)) return WRONG("%s", r.why);
    if (r.status == 404) return WRONG("Waits for a program: %s:%u has none for \"%s\" yet", settings.host, settings.port, settings.system);
    if (r.status != 200) return WRONG("The server says %d", r.status);
    if (r.n == last_n && !memcmp(paper, last, r.n)) return last_wrong;

    const uint32_t since = now();
    const char *wrong = wish_read(&next, paper, r.n);
    if (!wrong && strcmp(next.system, settings.system)) wrong = "REFUSED: this program is for another system";
    if (!wrong && settings.has_key && !next.is_signed) wrong = "REFUSED: the program is not signed, and boot.txt has a key";
    if (!wrong && settings.has_key && crypto_ed25519_check(next.signature, settings.key, (const uint8_t *)paper, next.is_signed))
        wrong = "REFUSED: the key in boot.txt has not signed this program. Somebody else may have sent it";
    size_t room;
    char *const at = program_room(place, &room);
    const size_t behind = (next.program.size + FRAME_BUFFER_SIZE + 4095) & ~(size_t)4095;
    if (!wrong && behind + next.files.size + FRAME_BUFFER_SIZE > room) wrong = "REFUSED: the program and its files are too large";
    if (!wrong) {
        if ((wrong = load("kernel", next.name, at, &next.program))) return wrong;
        if (next.files.size && (wrong = load("root", "its files", at + behind, &next.files))) return wrong;
    }
    memcpy(last, paper, last_n = r.n);                         // this one is done with, whatever comes of it
    if (wrong) return tell(INK_BAD, "%s", wrong), text(wrong_text, sizeof wrong_text, "%s", wrong), last_wrong = wrong_text;
    last_wrong = NULL;

    program_stop("another program has come");
    while (program_runs()) rest(1);
    wish = next;
    static struct program p;
    text(p.name, sizeof p.name, "%s", wish.name);
    p.wasm = (const uint8_t *)at, p.wasm_size = wish.program.size;
    p.files = wish.has_files ? (const uint8_t *)at + behind : NULL, p.files_size = wish.files.size;
    p.arguments = wish.arguments, p.environment = wish.environment;
    p.memory = wish.memory, p.seconds = wish.seconds, p.silence = wish.silence;
    monitor_again(true);
    tell(INK_KERNEL, "%s: %u bytes, %s, in %u ms", wish.name, (unsigned)wish.program.size, settings.has_key ? "SHA-256 and signature are right" : "SHA-256 is right, no signature", now() - since);
    program_page->shown = (uint32_t)monitor_page();
    program_start(&p);
    place = !place;
    return NULL;
}

[[noreturn]] static void stuck(const char *why)                // and nobody says that it has arrived: so the loader comes back
{
    tell(INK_BAD, "%s", why);
    monitor_state(INK_BAD, "%s", why);
    for (;; let_others(20)) serial_flush(), monitor_draw();
}

int main(void)
{
    CKernelOptions options;
    CDeviceNameService names;
    CInterruptSystem interrupts;
    static CSerialDevice serial(&interrupts);
    CExceptionHandler exceptions;
    CTimer timer(&interrupts);
    CLogger logger(LogNotice);
    CScheduler scheduler;
    static Drivers drivers;
    port = &serial;
    if (!serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;
    serial.SetOptions(0);
    logger.Initialize(&drivers);
    logger.RegisterPanicHandler(panic);
    alive = now();
    if (!monitor_start()) say("there is no monitor: the firmware gives no memory for a picture");
    tell(INK_KERNEL, "wasi-pi %s on a %s, %u MB", VERSION, CMachineInfo::Get()->GetMachineName(), (unsigned)(CMemorySystem::Get()->GetMemSize() >> 20));
    if (!program_make()) stuck("Core 1 does not answer");
    struct shared *const p = program_page;
    p->width = (uint32_t)screen.w, p->height = (uint32_t)screen.h, p->pitch = (uint32_t)screen.pitch, p->pages = (uint32_t)screen.pages;
    if (screen.pages) core_map(PIXELS_AT, (uintptr_t)screen_page(0), screen.pitch * screen.h * screen.pages, PIXELS);
    new Runner;
    if (const char *wrong = network_start()) stuck(wrong);
    new Guard, new Asker;
    net_boot_arrived();
    tell(INK_KERNEL, "%u MB for a program", (unsigned)(program_heap() >> 20));

    bool connected = false;
    static char told[200];
    for (uint32_t asked = 0;; rest(20)) {
        const char *wrong = network_missing();
        if (!wrong && !connected) tell(INK_KERNEL, "%s, asks %s:%u", network_address(), settings.host, settings.port);
        connected = !wrong;
        if (connected) {
            if (asked && now() - asked < (program_runs() ? 2000 : 500)) continue;
            asked = now();
            wrong = look();
        }
        if (wrong && strcmp(told, wrong)) say("%s", wrong);    // once
        text(told, sizeof told, "%s", wrong ? wrong : "");
        if (!program_runs()) monitor_state(wrong ? INK_KERNEL : last_ink, "%s", wrong ? wrong : last_state);
    }
}
