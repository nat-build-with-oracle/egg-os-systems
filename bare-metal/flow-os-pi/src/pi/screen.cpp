// The monitor. Its connector belongs to the firmware, which gives us memory and shows what is in it: a page. There are three of them,
// so that nobody sees half of a picture: one is on the monitor, one is on its way there, and one gets drawn.
#include "pi.h"
#include "../core/pace.h"
#include <circle/armv8mmu.h>
#include <circle/bcm2835.h>
#include <circle/bcmpropertytags.h>
#include <circle/memio.h>
#include <circle/translationtable64.h>
#include <math.h>
#include <string.h>

struct screen screen;
static uintptr_t memory;                                       // of the pages, one after the other

static bool ask(int w, int h, int pages)
{
    uint32_t m[] = {                                           // each question: its number, room for the answer, length; values
        0x48003, 8, 8, (uint32_t)w, (uint32_t)h,               //  0: the size of the picture
        0x48004, 8, 8, (uint32_t)w, (uint32_t)(h * pages),     //  5: and of its memory
        0x48009, 8, 8, 0, 0,                                   // 10: starting in the corner
        0x48005, 4, 4, 32,                                     // 15: bits of a pixel
        0x48006, 4, 4, 0,                                      // 19: blue in the lowest byte: 0x00RRGGBB
        0x48007, 4, 4, 2,                                      // 23: the highest byte means nothing
        0x40001, 8, 4, 4096, 0,                                // 27: where its memory is, and how much
        0x40008, 4, 0, 0,                                      // 32: the pitch
    };
    CBcmPropertyTags firmware;
    if (!firmware.GetTags(m, sizeof m)) return false;
    uintptr_t at = m[30] & 0x3FFFFFFF;                         // as the ARM sees it
    size_t size = m[31], pitch = m[35];
    w = (int)m[3];
    h = (int)m[4];
    if (!at || w < 320 || h < 200 || m[18] != 32 || pitch < (size_t)w * 4 || size < pitch * h * pages) return false;
    memory = at;
    screen = { w, h, pages, pitch, 0 };
    return true;
}

// ---- the turns of the monitor

// The line that the display hardware works on just now. Reading it disturbs nobody. Which of its three outputs the firmware uses for HDMI stands
// in no document: Linux takes 1. Registers as in Linux, drivers/gpu/drm/vc4/vc4_regs.h: SCALER_DISPSTAT0 to 2. A Pi 4 has another display hardware
static unsigned line(int output)
{
#if RASPPI == 3
    return read32(ARM_IO_BASE + 0x400048 + 0x10 * (uintptr_t)output) & 0xfff;
#else
    return output & 0;
#endif
}

#if RASPPI == 3
// Does anything answer at this address? In QEMU nothing does, and that would stop the system like any other wrong address. So for this one look
// the exceptions of this core lead to five lines of our own, which go on behind the instruction and say that it did not work
asm(".pushsection .text\n.balign 2048\ncareful_vectors:\n.rept 16\n.balign 128\n"
    "mrs x9, elr_el1\nadd x9, x9, #4\nmsr elr_el1, x9\nmov x10, #0\neret\n.endr\n.popsection\n");
extern "C" const char careful_vectors[];

static bool answers(uintptr_t at)
{
    uint64_t good, usual, flags;
    asm volatile("mrs %2, daif; msr DAIFSet, #2; mrs %1, vbar_el1; msr vbar_el1, %3; isb; mov x10, #1; ldr w11, [%4]; dsb sy; isb; mov %0, x10;"
                 "msr vbar_el1, %1; isb; msr daif, %2" : "=&r"(good), "=&r"(usual), "=&r"(flags) : "r"(careful_vectors), "r"(at) : "x9", "x10", "x11", "memory");
    return good;
}
#else
static bool answers(uintptr_t) { return false; }
#endif

static struct turns turns = { 0, 1000000 / 60., 0, 0 };        // if nobody knows: 60 a second
static int output = 1;                                         // the one whose lines count

uint64_t turn_time(uint64_t n) { return turns_time(&turns, n); }
uint64_t turn_number(uint64_t us) { return turns_number(&turns, us); }

void turn_look(void)
{
    if (!turns.each_line) return;
    const uint64_t start = clock_us();
    const unsigned at = line(output);
    if (clock_us() - start <= 5) turns_see(&turns, start, at);
}

static double middle(double *of, int n)                        // sorts them. The middle one is right even if some are far off
{
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && of[k - 1] > of[k]; k--) { double d = of[k]; of[k] = of[k - 1], of[k - 1] = d; }
    return of[n / 2];
}

// The firmware does not know how many pictures a second the monitor shows (a 4K monitor gets 30 from it), but it can wait until the next one
// begins. So this takes some of them, and the time over eight turns counts: an answer that comes late spoils only a little of it. Between
// two answers it looks at the line counters
static void ask_monitor(void)
{
    enum { LONG = 8, TIMES = 2 * LONG + 1, OUTPUTS = 3 };
    static uint64_t at[TIMES], when[TIMES][OUTPUTS][2];
    static unsigned lines[TIMES][OUTPUTS][2];
    double some[TIMES];
    const bool counts = answers(ARM_IO_BASE + 0x400058);
    uint64_t least_us = 10000;                                 // for a turn, as far as it is known
    for (int i = 0; i < TIMES; i++) {
        uint32_t m[] = { 0x4800e, 4, 4, 0 };
        CBcmPropertyTags firmware;
        if (!firmware.GetTags(m, sizeof m)) return;
        at[i] = clock_us();
        if (i == 1 && (at[1] - at[0] < 1000 || at[1] - at[0] > 100000)) return;        // it does not wait
        if (i && at[i] - at[i - 1] < least_us) least_us = at[i] - at[i - 1];
        for (int k = 0; k < 2 && counts && i; k++) {           // well before the next one begins. After the first answer nobody knows yet when that is
            while (clock_us() < at[i] + least_us * (k ? 7 : 3) / 10) { }
            for (int o = 0; o < OUTPUTS; o++) when[i][o][k] = clock_us(), lines[i][o][k] = line(o);
        }
    }
    for (int i = 0; i < LONG; i++) some[i] = (double)(at[i + LONG] - at[i]) / LONG;
    const double turn = middle(some, LONG);
    if (turn < 1000 || turn > 50000) return;
    screen.turn = (unsigned)(turn + 0.5);
    turns.length = turn;
    for (int i = 0; i < TIMES; i++) some[i] = (double)at[i] - i * turn;
    turns.begin = middle(some, TIMES);

    static const int order[] = { 1, 0, 2 };
    for (int o : order) {                                      // does one of them go through its lines once in each turn?
        int n = 0, good = 0;
        for (int i = 0; i < TIMES; i++)
            if (lines[i][o][1] > lines[i][o][0]) some[n++] = (double)(when[i][o][1] - when[i][o][0]) / (lines[i][o][1] - lines[i][o][0]);
        if (n < TIMES - 4) continue;
        const double us = middle(some, n);
        for (int i = 0; i < TIMES; i++) some[i] = turns.begin + i * turn - ((double)when[i][o][0] - lines[i][o][0] * us);
        const double usual = middle(some, TIMES);
        for (int i = 0; i < TIMES; i++) good += some[i] > usual - turn / 50 && some[i] < usual + turn / 50;
        if (good < TIMES - 4 || turn / us < 400 || turn / us > 4095) continue;
        output = o, turns.each_line = us, turns.before = usual;
        say("screen: %u us for a turn of the monitor. Line counter %d says when one begins, %d lines each", screen.turn, o, (int)(turn / us + 0.5));
        return;
    }
    turns.length += turns.length / 4096;                       // a little longer: never two pages in one turn. So one of 4096 turns is one too many
    say("screen: %u us for a turn of the monitor. The clock says when one begins: %s", screen.turn, counts ? "no line counter moves as it should" : "there is no line counter");
}

// Circle treats this memory like the registers of a chip: each write waits for the one before. As "normal memory without a cache" the
// processor may collect them, which is many times faster. Kind 3 of memory is from our patch: each core has to know it.
static void collect_writes(void)
{
    uint64_t table;
    asm volatile("mrs %0, ttbr0_el1" : "=r"(table));
    auto level2 = (TARMV8MMU_LEVEL2_DESCRIPTOR *)table;
    for (uint64_t page = memory >> 16; page <= (memory + screen.pitch * screen.h * screen.pages - 1) >> 16; page++) {
        auto entry = (TARMV8MMU_LEVEL3_DESCRIPTOR *)((uint64_t)level2[page / 8192].Table.TableAddress << 16) + page % 8192;
        TARMV8MMU_LEVEL3_DESCRIPTOR changed = *entry;
        if (changed.Page.AttrIndx != ATTRINDX_DEVICE) continue;
        changed.Page.AttrIndx = 3;
        *(volatile uint64_t *)entry = 0;                       // a page may not change while the processor remembers how it was
        asm volatile("dsb ish; tlbi vaae1is, %0; dsb ish; isb" : : "r"(page << 4));
        memcpy(entry, &changed, sizeof changed);
        asm volatile("dsb ish; isb");
    }
}

bool screen_open(int w, int h)
{
    if (!ask(w, h, 3) && !ask(1280, 720, 3) && !ask(w, h, 1)) return false;
    if (screen.w != w || screen.h != h) say("screen: %dx%d is not possible", w, h);
    collect_writes();
    ask_monitor();
    if (!screen.turn) say("screen: the firmware does not say how long a turn of the monitor takes. The clock says when one begins, 60 a second");
    char hz[40] = "";
    if (screen.turn) text(hz, sizeof hz, ", monitor with %u Hz", (1000000 + screen.turn / 2) / screen.turn);
    say("screen: %dx%d, %d pages%s", screen.w, screen.h, screen.pages, hz);
    return true;
}

uint32_t *screen_page(int page) { return (uint32_t *)(memory + screen.pitch * screen.h * page); }

bool screen_flip(int page)
{
    asm volatile("dsb sy");                                    // all of it has arrived there
    if (screen.pages < 2) return true;
    uint32_t m[] = { 0x48009, 8, 8, 0, (uint32_t)(page * screen.h) };
    CBcmPropertyTags firmware;
    const bool good = firmware.GetTags(m, sizeof m);
    static bool told;
    if (!good && !told) told = true, say("screen: the firmware does not show another page. If that goes on, each picture gets drawn where the monitor shows it, and may look torn");
    return good;
}
