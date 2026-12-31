// See still.h. A part of cores.cpp, which includes it at its end.
//
// A task gives a sign of life four times a second. If none comes for three seconds, some other task does not let it have its turn, and all that core 0 does
// stands still: network, microphone, shell, and whoever feeds the watchdog. The timer still interrupts core 0 then, and sees at which instruction, and on
// the stack who has called it. If no interrupt comes through either, core 1 says that. It also draws the picture, so it shows all of this at once.
//
// The same goes into a place in the memory that neither the boot loader nor this system uses (src/pi/update.cpp says what lies where). Memory can outlive a
// restart by the watchdog: in the emulator it does, for a real board nobody knows yet. So there is a sum over it.
#include "still.h"
#include <circle/exceptionstub.h>
#include <circle/memory.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <circle/timer.h>

extern "C" char _etext[];

namespace {

enum : uintptr_t { NOTE = 0x62000, CODE = 0x80000 };
enum { STANDS = 3000, SHOWS = 60000, CALLERS = 9 };            // ms, ms, addresses
struct note {
    char what[8];                                              // "STOOD"
    uint32_t at, stood, ticks;                                 // ms since the start; ms; did the timer come through?
    char version[32], task[24];
    uint64_t pc, from[CALLERS];
    char log[2][140];
    uint32_t sum;
} note, before;
bool had;                                                      // "before" is one
volatile uint32_t life, ticked;                                // when the last sign of life came, and the last interrupt
volatile bool stands;

uint32_t sum_of(const struct note *n)
{
    uint32_t sum = 0x57a11;
    for (size_t i = 0; i < offsetof(struct note, sum); i++) sum = sum * 31 + ((const unsigned char *)n)[i];
    return sum;
}

void leave_note(const struct note *n)                          // NULL: none
{
    if (n) memcpy((void *)NOTE, n, sizeof *n);
    else memset((void *)NOTE, 0, sizeof *n);
    CleanAndInvalidateDataCacheRange(NOTE, sizeof *n);
}

bool is_code(uint64_t at) { return at >= CODE && at < (uintptr_t)_etext && !(at & 3); }

// The addresses behind a call that lie on the stack: who has called whom, the newest first. Old ones may be among them
void callers(struct note *n, const uint64_t *sp)
{
    int found = 0;
    const uint64_t *const end = sp + 1500;
    // IRQStub has put it there, and above it the status word, x29 and x30. The address alone may also lie in a frame of ours: only a status word of this level counts
    const auto saved = [n](const uint64_t *at) { return at[0] == n->pc && !((uintptr_t)at & 15) && !(at[1] >> 32) && ((at[1] & 31) == 4 || (at[1] & 31) == 5); };
    while (sp < end && !saved(sp)) sp++;
    if (sp == end) return;
    const auto take = [&](uint64_t at) {
        if (!is_code(at) || (found && n->from[found - 1] == at)) return;
        const uint32_t call = *(const uint32_t *)(at - 4);
        if (call >> 26 == 0x25 || (call & 0xfffffc1f) == 0xd63f0000) n->from[found++] = at;             // bl, blr
    };
    take(sp[3]);                                               // x30. The rest lies on the stack of the task, and that is another one than ours, if the status word says so
    const uint64_t *of_task = sp + 4;
    if (!(sp[1] & 1)) asm volatile("mrs %0, sp_el0" : "=r"(of_task));
    if ((uintptr_t)of_task & 7 || (uintptr_t)of_task < CODE || (uintptr_t)of_task >= CMemorySystem::Get()->GetMemSize() - 12000) return;
    for (int i = 0; i < 1500 && found < CALLERS; i++) take(of_task[i]);
}

void witness(bool from_timer)
{
    if (!stands) memset(&note, 0, sizeof note);
    memcpy(note.what, "STOOD\0\0", 8);
    note.at = life, note.stood = ago(life), note.ticks = from_timer;
    text(note.version, sizeof note.version, "%s", still_version());
    CTask *task = CScheduler::Get()->GetCurrentTask();
    text(note.task, sizeof note.task, "%s", task ? task->GetName() : "?");
    if (from_timer) {
        note.pc = IRQReturnAddress;
        memset(note.from, 0, sizeof note.from);
        callers(&note, (const uint64_t *)((uintptr_t)__builtin_frame_address(0) & ~(uintptr_t)7));
    }
    const unsigned last = log_count();
    static char line[LOG_LENGTH];
    for (unsigned i = 0; i < 2; i++) {
        *note.log[i] = 0;
        if (last < 2 - i || !log_line(last - 2 + i, line)) continue;
        const size_t n = strlen(settings.wifi_name);
        for (char *at; n > 2 && (at = strstr(line, settings.wifi_name)); ) memset(at, '*', n);                 // a photo of the monitor may go anywhere
        text(note.log[i], sizeof note.log[i], "%s", line);
    }
    note.sum = sum_of(&note);
    leave_note(&note);
    asm volatile("dmb ish");
    stands = true;
}

void tick(void)                                                // in the interrupt of the timer, 100 times a second, on core 0
{
    static unsigned n;
    ticked = now();
    if (ago(life) > STANDS && !(n++ % 50)) witness(true);
}

class Life : public CTask
{
public:
    Life(void) { SetName("life"); }
    void Run(void) override
    {
        for (;; let_others(250)) {
            const uint32_t gone = ago(life);
            life = now();
            if (!stands) continue;
            stands = false;
            leave_note(NULL);
            say("still: core 0 stood still for %.1f s in the task \"%s\", at %x, and went on", gone / 1000., note.task, (unsigned)note.pc);
        }
    }
};

void row(uint32_t *to, int y0, int y1, int n, const char *what) { letters_draw(to, screen.pitch, screen.w, y0, y1, &letters_small, 12, y0 + 6 + n * letters_small.h, what, 0xffffff, 255); }

}

void still_start(void)
{
    memcpy(&before, (const void *)NOTE, sizeof before);
    leave_note(NULL);
    had = !memcmp(before.what, "STOOD", 6) && before.sum == sum_of(&before);
    if (had) say("still: the start before this one (%s) stood still after %.1f s, in the task \"%s\", at %x < %x < %x < %x", before.version, before.at / 1000., before.task, (unsigned)before.pc,
                 (unsigned)before.from[0], (unsigned)before.from[1], (unsigned)before.from[2]);
    life = ticked = now();
    new Life;
    CTimer::Get()->RegisterPeriodicHandler(tick);
}

bool still_there(void) { return stands || ago(life) > STANDS || (had && now() < SHOWS); }

bool still_draw(int page)
{
    static bool drew;
    static char line[400];
    if (ago(life) > STANDS + 500 && ago(ticked) > STANDS && (!stands || ago(life) - note.stood > 500)) witness(false);        // else the timer has done it
    const bool live = stands;
    const struct note *n = live ? &note : &before;
    if (!live && !(had && now() < SHOWS)) {
        const bool over = drew;
        return drew = false, over;
    }
    enum { LINES = 5 };
    const int high = LINES * letters_small.h + 12, y0 = screen.h - high, y1 = screen.h;
    uint32_t *to = (uint32_t *)((char *)screen_page(page) + screen.pitch * y0);
    for (int y = 0; y < high; y++) {
        uint32_t *px = (uint32_t *)((char *)to + screen.pitch * y);
        for (int x = 0; x < screen.w; x++) px[x] = live ? 0x7a1212 : 0x4a3a08;
    }
    text(line, sizeof line, live ? "CORE 0 STANDS STILL, for %u s now. Up to %.1f s after the start it was well. Task: %s" : "THE START BEFORE THIS ONE STOOD STILL for %u s, %.1f s after it began. Task: %s", (unsigned)(live ? ago(life) : n->stood) / 1000,
         n->at / 1000., n->task);
    row(to, y0, y1, 0, line);
    text(line, sizeof line, n->ticks ? "at %x" : "no interrupt comes through to core 0. At the last one: %x", (unsigned)(n->ticks ? n->pc : IRQReturnAddress));
    for (int i = 0; i < CALLERS && n->from[i]; i++) text(line + strlen(line), sizeof line - strlen(line), " < %x", (unsigned)n->from[i]);
    row(to, y0, y1, 1, line);
    text(line, sizeof line, "version %s", n->version), row(to, y0, y1, 2, line);
    row(to, y0, y1, 3, n->log[0]), row(to, y0, y1, 4, n->log[1]);
    return drew = true, false;
}
