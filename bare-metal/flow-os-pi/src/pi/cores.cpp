// The picture. Core 1 leads: it listens, decides how everything looks, hands out the work and shows the page. Cores 2 and 3 help, but as
// long as there is a phrase to write down, core 3 does that.
#include "pi.h"
#include "../core/pace.h"
#include <circle/memory.h>
#include <circle/multicore.h>
#include <circle/synchronize.h>
#include <math.h>
#include <string.h>

volatile struct look look;
struct pointer pointer;
volatile uint32_t pointer_seen;
struct console console;
struct editor typed;
CSpinLock console_lock(IRQ_LEVEL);

static struct flow *flow;
static volatile bool stop;                                     // for good: something is broken

static void (*volatile way_out)(void);                         // see cores_leave()

[[noreturn]] static void never_again(void)
{
    for (;;) {
        if (way_out) way_out();
        asm volatile("wfi");
    }
}

// ---- work for several cores

// The next piece (bits 0-15), how many there are (16-31), of which step (32-39), and a number that comes again after a day at the earliest (40-63).
// It changes only as a whole: a core that comes late finds that the work is done, and never does a piece of the wrong step.
static uint64_t ticket;
static int done;
static volatile unsigned hands = CORES;                        // cores from this number on do not help. Only "bench" changes it, between two steps

static bool idle(uint64_t t) { return (t & 0xffff) >= (t >> 16 & 0xffff) || CMultiCoreSupport::ThisCore() >= hands; }

static bool help(void)                                         // does one piece; false: there is none
{
    uint64_t t = __atomic_load_n(&ticket, __ATOMIC_ACQUIRE);
    if (idle(t)) return false;
    if (__atomic_compare_exchange_n(&ticket, &t, t + 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
        const uint64_t start = clock_us();
        pmu_from();
        flow_piece(flow, (int)(t >> 32 & 0xff), (int)(t & 0xffff));
        pmu_to((int)(t >> 32 & 0xff));
        times_draw((int)(t >> 32 & 0xff), (uint32_t)(clock_us() - start));
        __atomic_add_fetch(&done, 1, __ATOMIC_RELEASE);
    }
    return true;
}

static void together(int step)
{
    static uint64_t number;
    int pieces = flow_pieces(flow, step);
    const uint64_t start = clock_us();
    __atomic_store_n(&done, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&ticket, ++number << 40 | (uint64_t)step << 32 | (uint64_t)pieces << 16, __ATOMIC_RELEASE);
    asm volatile("dsb ish");
    for (unsigned core = 2; core < hands && pieces > 1; core++) CMultiCoreSupport::SendIPI(core, IPI_USER);
    while (!stop && help()) { }
    while (__atomic_load_n(&done, __ATOMIC_ACQUIRE) < pieces) {
        if (stop) never_again();
        asm volatile("yield");
    }
    times_step(step, (uint32_t)(clock_us() - start));
}

// ---- speech to text

// Core 3 writes down a phrase and does nothing else until the text is there. Cores 1 and 2 draw, and help while they wait for the next
// picture. So neither the picture nor the text has to wait for the other one, however long they take
enum { WRITER = 3 };
static uint64_t rest;                                          // until then no picture needs cores 1 and 2 (clock_us)
static bool needed;                                            // a picture is in work that counts on core 3: it goes to the text only between two of them

static bool may_write(void) { return speech_thinks() && !__atomic_load_n(&needed, __ATOMIC_ACQUIRE); }                 // core 3

void cores_call(void)                                          // a phrase has come. The next picture, which calls them as well, may be late
{
    asm volatile("dsb ish");
    for (unsigned core = 1; core < CORES && screen.w; core++) CMultiCoreSupport::SendIPI(core, IPI_USER);
}

// How long a piece of speech takes on this board: soon longer after a long one, and slowly shorter again. One that somebody interrupted does not say much
static uint32_t piece = SPEECH_PIECE;

static bool spare(void)                                        // time for one before the next picture needs this core
{
    return speech_thinks() && clock_us() + __atomic_load_n(&piece, __ATOMIC_RELAXED) <= __atomic_load_n(&rest, __ATOMIC_ACQUIRE);
}

static bool think(bool writer)                                 // false: there is nothing to do, or no time
{
    if (stop || !(writer ? may_write() : spare())) return false;
    const uint64_t start = clock_us();
    if (!speech_piece()) {
        asm volatile("yield");                                 // the others have the last pieces of a step, and another one comes soon
        return true;
    }
    const uint32_t took = least((uint32_t)(clock_us() - start), 4 * SPEECH_PIECE), usual = __atomic_load_n(&piece, __ATOMIC_RELAXED);
    __atomic_store_n(&piece, took > usual ? usual + (took - usual + 3) / 4 : usual - (usual - took) / 64, __ATOMIC_RELAXED);
    return true;
}

static void wait_for_work(bool writer)                         // until somebody calls. If that is just now it is not lost: "wfi" sees it
{
    asm volatile("msr DAIFSet, #2");
    uint64_t t = __atomic_load_n(&ticket, __ATOMIC_ACQUIRE);
    if (idle(t) && !(writer ? may_write() : spare())) asm volatile("dsb sy; wfi");
    asm volatile("msr DAIFClr, #2; isb");
}

static void free_until(uint64_t until)                         // no picture needs cores 1 and 2. Whoever writes down a phrase gets their help
{
    __atomic_store_n(&rest, until, __ATOMIC_RELEASE);
    if (speech_thinks()) {
        asm volatile("dsb ish");
        for (unsigned core = 2; core <= WRITER; core++) CMultiCoreSupport::SendIPI(core, IPI_USER);
    }
}

static void pause(uint64_t until)                              // of core 1, and of core 2 as well
{
    free_until(until);
    while (clock_us() < until && !stop)
        if (!think(false)) sleep_until(until);
}

// ---- for "bench": core 1 does something else between two pictures

static cores_errand *errand;

bool cores_asked(void) { return __atomic_load_n(&errand, __ATOMIC_ACQUIRE); }

bool cores_ask(cores_errand *what)
{
    if (!screen.w || cores_asked()) return false;
    __atomic_store_n(&errand, what, __ATOMIC_RELEASE);
    return true;
}

void cores_step(int step, int cores)
{
    hands = 1 + (unsigned)cores;
    together(step);
    hands = CORES;
}

bool cores_write(void)
{
    if (stop) never_again();                                   // whoever has asked for this errand may never get a turn again to end it
    __atomic_store_n(&rest, UINT64_MAX, __ATOMIC_RELEASE);     // no picture needs core 2
    return think(true);
}

static bool run_errand(int page)
{
    if (!cores_asked()) return false;
    errand(flow, screen_page(page));
    __atomic_store_n(&errand, (cores_errand *)NULL, __ATOMIC_RELEASE);
    return true;
}

// ---- text over the picture

static struct front {                                          // stays as it is while a picture gets drawn
    bool words, console, pointer;
    char top[CONSOLE_COLUMNS], middle[CONSOLE_COLUMNS], bottom[CONSOLE_COLUMNS], prompt[220], error[sizeof settings.error];
    int lines;                                                 // of the one in the middle
    int x, y;
    struct page page;
    const struct said *said;                                   // what was said
    int strength;
    int bar;                                                   // the left side of a white bar, for tests. -1: there is none
} front;

enum { ICE = 0x9ee6ff, MINT = 0x6bffcc, GOLD = 0xffd257, WARM = 0xf4ecd8, FADED = 0x8fa9c8 };              // the first two: flowengine

static CSpinLock status_lock(IRQ_LEVEL);
static char status[CONSOLE_COLUMNS];                           // of networks and microphone, from core 0
static struct drawn drawn;

void picture_status(const char *line)
{
    alone me(status_lock);
    text(status, sizeof status, "%s", line);
}

struct drawn picture(void)
{
    alone me(status_lock);
    return drawn;
}

static void dot(uint32_t *rows, size_t pitch, int width, int y0, int y1, int x, int y)                  // the pointer, soft at its edge
{
    for (int dy = -8; dy <= 8; dy++) {
        if (y + dy < y0 || y + dy >= y1) continue;
        uint32_t *row = (uint32_t *)((char *)rows + (size_t)(y + dy - y0) * pitch);
        for (int dx = -8; dx <= 8; dx++) {
            int far = dx * dx + dy * dy, part = far < 20 ? 256 : 256 - (far - 20) * 256 / 45;
            if (part <= 0 || x + dx < 0 || x + dx >= width) continue;
            uint32_t p = row[x + dx], rest = 256 - part;
            row[x + dx] = (((p & 0xff00ff) * rest + (GOLD & 0xff00ffu) * part) >> 8 & 0xff00ff)
                        | (((p & 0x00ff00) * rest + (GOLD & 0x00ff00u) * part) >> 8 & 0x00ff00);
        }
    }
}

static void over(void *, uint32_t *rows, size_t pitch, int width, int y0, int y1)                       // on any core
{
    const struct letters *small = &letters_small;
    if (front.console) {
        letters_shade(rows, pitch, width, y0, y1, 0, 0, width, screen.h, 64);
        int y = screen.h - 24 - small->h;
        letters_draw(rows, pitch, width, y0, y1, small, 22, y, front.prompt, GOLD, 255);
        for (int i = front.page.rows - 1; i >= 0; i--) {
            y -= small->h;
            letters_draw(rows, pitch, width, y0, y1, small, 22, y, front.page.line[i], front.page.kind[i] ? WARM : FADED, 255);
        }
    } else {
        if (front.said) said_draw(front.said, rows, pitch, width, y0, y1, front.strength);
        if (front.words) {
            letters_draw(rows, pitch, width, y0, y1, small, 22, 20, front.top, ICE, 255);
            letters_draw(rows, pitch, width, y0, y1, small, 22, 20 + small->h, front.middle, ICE, 150);
            letters_draw(rows, pitch, width, y0, y1, small, 22, 20 + (1 + front.lines) * small->h, front.error, GOLD, 255);              // not everybody has a serial cable
            letters_draw(rows, pitch, width, y0, y1, small, 22, screen.h - 20 - small->h, front.bottom, MINT, 255);
        }
    }
    for (int y = y0; y < y1 && front.bar >= 0; y++) {
        uint32_t *row = (uint32_t *)((char *)rows + (size_t)(y - y0) * pitch);
        for (int x = front.bar; x < front.bar + width / 64; x++) row[x] = 0xffffff;
    }
    if (front.pointer) dot(rows, pitch, width, y0, y1, front.x, front.y);
}

static void prepare(const struct sound_frame *s, const struct mic *m)      // before the drawing begins, on core 1
{
    front.words = look.words;
    front.console = look.console;
    front.said = speech_page(&front.strength);
    front.pointer = pointer_seen && ago(pointer_seen) < 3000;
    front.x = pointer.x;
    front.y = pointer.y;
    if (front.console) {
        alone me(console_lock);
        console_page(&console, &front.page, (screen.h - 44) / letters_small.h - 1);
        text(front.prompt, sizeof front.prompt, "flow> %s%s", typed.n ? typed.line : "", now() / 500 % 2 ? "_" : " ");
    } else if (front.words) {
        const bool wide = screen.w >= 800;                     // there is room for all of it
        const char *signal = !m->there ? "NO MICROPHONE, PLUG ONE IN" : m->silent ? "NOTHING COMES FROM IT" : s->speaking ? "SPEAKING" : "LISTENING";
        text(front.top, sizeof front.top, "FLOWENGINE // BARE-METAL   %dX%d   FPS %3.0f", screen.w, screen.h, drawn.fps);
        if (wide) text(front.top + strlen(front.top), sizeof front.top - strlen(front.top), "   CPU: 3 X %s, NO GPU", BOARD_CPU);
        if (!wide) text(front.bottom, sizeof front.bottom, "LVL %.2f   VOICE %3.0f%%   SIGNAL: %s", s->level, s->voice * 100, signal);
        else text(front.bottom, sizeof front.bottom, "LVL %.2f   PEAK %.2f   PEAK-HZ %5.0f   VOICE %3.0f%%   BASS %.2f   SIGNAL: %s", s->level, s->peak, s->peak_hz, s->voice * 100, s->bass, signal);
        const int most = (screen.w - 2 * 22) / letters_small.w;
        text(front.error, sizeof front.error, "%s", settings.error);
        text_fold(front.error, most, " ");
        alone me(status_lock);
        memcpy(front.middle, status, sizeof front.middle);
        front.lines = text_fold(front.middle, most, "   ");
    }
}

// ---- how many pictures a second, and how fine they are

// Each picture stays on the monitor for the same number of its turns: a steady 30 a second looks better than 45 that change between one turn and
// two. So a picture has to be ready in time. If three of them are not, soon one after the other, the soft parts get coarser, and then each picture
// gets one turn more. Back again if there is time, and the first try is half a minute later, the next a whole one, and so on.
// Nobody sees when the soft parts change: more than that moves in 1/60 s. Finer than 4 looks no better, and coarser than 8 would be no faster.
// While core 3 writes down what was said, the two others need half as much time again. So then each picture stays longer, and that is known before it
// is begun: no picture gets late, the text gets what is left of cores 1 and 2, and after the last word it goes on as fast as before

// ---- the leader

static float toward(float from, float to, float up, float down)                    // at most so far
{
    return to > from + up ? from + up : to < from - down ? from - down : to;
}

[[noreturn]] static void lead(void)
{
    static struct sound sound;
    static struct sound_frame heard, shown;
    static float window[SOUND_WINDOW];
    unsigned rate = 48000;
    sound_start(&sound, (float)rate);

    const float turn = (float)(turn_time(1000) - turn_time(0)) / 1000000;              // of the monitor, in ms
    struct pace pace;
    pace_start(&pace, settings.fps, turn);
    float power = 0, sum = 0, most = 0, usual[2] = { };        // most, usual: ms for a picture, lately. usual[1]: by two cores
    bool writes = false;                                       // core 3 writes down text during this picture, from its start on
    int slow = 1;                                              // then a picture stays for so many turns, the same for a whole phrase
    int page = 0, pictures = 0, timed = 0;
    int seen = 0;                                              // the page on the monitor, as far as anybody knows
    bool refused = false;                                      // the firmware has not shown the newest one
    uint64_t last = clock_us(), second = last;
    uint64_t shown_at = turn_number(last), planned = shown_at; // turns: when the newest page was asked for, and when it should have been
    double seconds = 0;
    int quick = 0;                                             // so many quick answers one after the other
    bool waits = false;                                        // the firmware answers a flip only when the page has changed
    uint64_t changed = 0;                                      // and that was then
    flow_over(flow, over, NULL);

    for (;;) {
        if (run_errand(page)) {                                // as if the system had just started: what it took says nothing about pictures
            turn_look();                                       // the clock has not seen the monitor meanwhile
            flow_over(flow, over, NULL);
            last = second = clock_us(), shown_at = planned = turn_number(last), pictures = timed = 0, sum = 0;
            quick = 1;                                         // the firmware is still the same, but the last change of the page is too long ago to count from
        }
        // The page changes when a turn begins. After that there are three of them, and nobody looks any more at the one that gets drawn now
        // Asked for a hundredth of a turn after that: nobody knows whether the firmware still takes one that comes just before it
        const auto flip_time = [turn](uint64_t n) { return turn_time(n) + (uint64_t)(turn * 10 * (float)(1 + look.late)); };
        // If the firmware waits, core 1 comes back from the last flip only when this turn begins. So then the picture may get ready until shortly before its
        // end: 0.8 of a turn, as pace_late() does something about pictures that take longer
        const uint64_t grace = waits ? (uint64_t)(turn * 800) : 0;
        const auto plan = [&]() -> uint64_t {
            const bool before = writes;
            writes = speech_thinks();
            if (writes && !before) slow = pace_writing(&pace, usual[1], usual[0], waits ? turn / 4 : 0, turn);
            const uint64_t at = shown_at + (uint64_t)(writes ? slow : pace.turns);
            return flip_time(at) + grace < clock_us() ? turn_number(clock_us()) + 1 : at;
        };
        uint64_t at = plan();
        // Late enough that it shows the newest sound, and early enough to be ready. While somebody writes the time belongs together: then at once
        const uint64_t needs = (uint64_t)((most * 1.25f + 2) * 1000);
        pause(writes || flip_time(at) < needs ? 0 : flip_time(at) - needs);
        if (!writes && speech_thinks()) at = plan();           // a phrase has come meanwhile
        flow_quality(flow, writes ? 8 : pace.cell);            // the coarse ones take less time, and that goes to the text
        __atomic_store_n(&needed, !writes, __ATOMIC_RELEASE);
        times_begin_picture(writes);
        uint64_t start = clock_us();
        float dt = (float)(start - last) / 1000000;            // for the sound. The picture moves on by the time at which it will be seen
        if (dt > 0.1f) dt = 0.1f;
        last = start;
        float step = (float)(at - planned) * turn / 1000;
        if (step > 0.1f) step = 0.1f;
        planned = at;

        struct mic m = mic();
        if (m.there && m.rate != rate) sound_start(&sound, (float)(rate = m.rate));
        mic_newest(window, SOUND_WINDOW);
        sound_hear(&sound, window, dt, &heard);

        sound_ease(&sound, &heard, dt, &shown);
        const struct sound_frame *s = look.voice ? &shown : &heard;                    // the app eases what its picture gets, flowengine does not
        power = toward(power, look.power, step / 0.35f, step / 0.25f);
        struct flow_look l = { };
        sound_rest(&sound, power > 0, step, &l.rest, &l.breath);
        seconds += look.voice ? step * (1 - l.rest) : step;                            // the voice box stands still while nobody speaks
        l.time = (float)fmod(seconds, FLOW_AGAIN);
        l.level = s->level;
        l.peak = s->peak;
        l.bass = s->bass;
        l.voice = s->voice;
        l.flip = look.outward;
        l.box = look.voice;
        l.power = power;
        l.spectrum = s->spectrum;

        prepare(&heard, &m);
        front.bar = look.bar ? (int)(at % 64) * (screen.w / 64) : -1;
        flow_frame(flow, &l, screen_page(page), screen.pitch);
        for (int part = 0; part < FLOW_STEPS; part++) {
            if (stop) never_again();
            together(part);
            turn_look();
        }
        uint64_t end = clock_us();
        __atomic_store_n(&needed, false, __ATOMIC_RELEASE);    // pause() calls core 3, if there is a phrase
        const float took = (float)(end - start) / 1000;
        float &lately = usual[writes];
        // If the text has become ready during this picture, core 3 has helped with the rest of it: that is not the time of two cores
        if (!writes || speech_thinks()) lately += (lately && took > 2 * lately ? lately : took - lately) / (lately ? 8 : 1);
        if (!writes) most = took > most ? took : most - (most - took) / 256;
        const bool late = end > flip_time(at) + grace + (uint64_t)(turn * 1000 / 64);
        if (late) at = turn_number(end) + 1;                   // not now: the monitor is in the middle of a picture
        pause(flip_time(at));
        // Core 1 would stand in the call until the page changes, and nobody would help with the speech. If it asks later, but before the same change, then
        // nothing is different on the monitor, and it helps until then. Core 2 does so until the page has changed. The clock may be off, so it is so many turns
        // after the last change as planned, and later only if that is over already
        if (waits && !quick && speech_thinks()) {
            const auto length = (uint64_t)(turn * 1000);
            uint64_t change = changed + (at - shown_at) * length;
            while (change < clock_us()) change += length;
            pause(change - length / 4);
            free_until(change);
        }
        if (stop) never_again();
        times_picture((uint32_t)(end - start));
        const uint64_t asked = clock_us();
        const bool flipped = screen_flip(page);
        const uint32_t answer = (uint32_t)(clock_us() - asked);
        times_flip(answer);
        // After many quick answers one that takes clearly longer than a turn, as none does that only waits for the monitor: somebody else's question was in the
        // way, and the firmware has taken this page only now. Another one in the same turn would take its place, and the picture after that would be drawn into the
        // page on the monitor
        const uint64_t taken = quick > 30 && (float)answer > turn * 1030 ? asked + answer : asked;
        const bool once = quick > 0;                           // the answer before was a quick one: if this one is not, somebody else's question has held it up
        if ((float)answer > turn * 500) waits = true;
        quick = (float)answer < turn * 60 ? quick + 1 : 0;     // between them: it was asked shortly before the page changed
        if (quick > 30) waits = false;                         // one quick answer says nothing, and to wait for a flip that is not slow does no harm
        if (waits) changed = clock_us();
        const uint64_t before = shown_at;
        shown_at = turn_number(taken + (uint64_t)(turn * 100));    // the clock follows the monitor and may have gone back a little
        const bool odd = shown_at != planned;
        times_held((unsigned)(shown_at - before), odd);        // for the page before this one
        if (flipped) seen = page, page = (page + 1) % screen.pages;
        else if (refused) page = seen;                         // twice: the one that gets drawn next has to be one that somebody sees, torn or not
        refused = !flipped;                                    // once: the same page again. The monitor does not show it, and it may still show the other two

        if (!writes) sum += took, timed++;
        pictures++;
        if (late && !writes) pace_late(&pace, lately + (waits || once ? 0 : (float)answer / 1000), turn);        // a firmware may also need some ms for each answer
        // Pictures that take longer than those of the last phrase, because of another look, may be in time and leave nothing for the text. If they are
        // not late it has to be clearer than at the start of a phrase, or those that are near the limit would change in the middle of it
        else if (const int more = writes ? pace_writing(&pace, late ? lately : lately * 0.92f, 0, waits ? turn / 4 : 0, turn) : 0; more > slow) slow = more;
        const bool full = end - second >= 1000000;
        if (full) pace_second(&pace, timed ? sum / (float)timed : 0, turn);
        alone me(status_lock);
        drawn.sound = heard;
        if (!drawn.frames) drawn.since = now();
        drawn.frames++;
        drawn.cell = pace.cell;
        drawn.turns = writes ? slow : pace.turns;
        drawn.odd += odd;
        if (!full) continue;
        drawn.fps = (float)pictures * 1000000 / (float)(end - second);
        if (timed) drawn.ms = sum / (float)timed;
        pictures = timed = 0, sum = 0, second = end;
    }
}

// ---- the cores

class Cores : public CMultiCoreSupport
{
public:
    Cores(void) : CMultiCoreSupport(CMemorySystem::Get()) { }
    void Run(unsigned core) override
    {
        asm volatile("msr fpcr, %0" : : "r"(3ul << 24));      // numbers too small to matter are 0: calculating with them takes long
        if (core == 1) {
            sleep_start();
            size_t size = flow_size(screen.w, screen.h);
            char *memory = new char[size + 64];
            flow = flow_start(memory + (64 - (uintptr_t)memory % 64), screen.w, screen.h);
            lead();
        }
        while (!stop)
            if (!(core == WRITER && think(true)) && !help() && !think(false)) wait_for_work(core == WRITER);
        never_again();
    }
    void IPIHandler(unsigned core, unsigned ipi) override
    {
        if (ipi != IPI_USER) CMultiCoreSupport::IPIHandler(core, ipi);
    }
};

void cores_start(void)
{
    look.voice = settings.voice;
    look.outward = settings.outward;
    look.words = settings.words;
    pointer.w = screen.w, pointer.h = screen.h;
    pointer.x = screen.w / 2, pointer.y = screen.h / 2;
    static Cores cores;
    if (!cores.Initialize()) say("screen: the other processor cores do not start");
}

void cores_leave(void (*way)(void))
{
    way_out = way;
    stop = true;
    asm volatile("dsb ish; sev");
    for (unsigned core = 1; core < CORES; core++) CMultiCoreSupport::SendIPI(core, IPI_USER);
}

// The last lines of the log, in all pages. Whatever is broken, this must not need it: no other core, no task, no question to the firmware
void cores_panic(void)
{
    if (!screen.w) return;
    stop = true;
    asm volatile("dsb ish; sev");
    for (uint64_t start = clock_us(); clock_us() - start < 300000;) { }                // a piece takes at most a few milliseconds
    static uint32_t rows[16 * 1920];
    enum { AT_ONCE = 16 };
    int lines = (screen.h - 80) / letters_small.h;
    if (lines > 40) lines = 40;
    unsigned end = log_count(), first = end > (unsigned)lines ? end - lines : 0;
    for (int y0 = 0; y0 < screen.h && screen.w <= 1920; y0 += AT_ONCE) {
        int y1 = y0 + AT_ONCE > screen.h ? screen.h : y0 + AT_ONCE;
        for (int i = 0; i < AT_ONCE * screen.w; i++) rows[i] = 0x1a1030;
        letters_draw(rows, screen.w * 4, screen.w, y0, y1, &letters_small, 22, 20, SYSTEM " has stopped. The last lines of its log:", GOLD, 255);
        char line[LOG_LENGTH];
        for (unsigned n = first; n < end; n++)
            if (log_line(n, line)) letters_draw(rows, screen.w * 4, screen.w, y0, y1, &letters_small, 22, 60 + (int)(n - first) * letters_small.h, line, WARM, 255);
        for (int page = 0; page < screen.pages; page++)
            for (int y = y0; y < y1; y++)
                memcpy((char *)screen_page(page) + screen.pitch * y, rows + (y - y0) * screen.w, screen.w * 4);
    }
    asm volatile("dsb sy");
}
