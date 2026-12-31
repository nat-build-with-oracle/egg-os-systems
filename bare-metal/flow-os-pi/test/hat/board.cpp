// See board.h
#include "board.h"
#include "../net/fiber.h"
#include <assert.h>
#include <circle/bcm2835.h>
#include <circle/bcm2835int.h>
#include <circle/devicenameservice.h>
#include <circle/dmacommon.h>
#include <circle/gpiomanager.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/machineinfo.h>
#include <circle/memio.h>
#include <circle/memory.h>
#include <circle/new.h>
#include <circle/sched/scheduler.h>
#include <circle/spinlock.h>
#include <circle/synchronize.h>
#include <circle/timer.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct board board;
int board_failures;
static enum plug plugged;
static uint64_t now, accesses;                                 // now: in ns
enum : uint64_t { NEVER = ~0ull, CORE_CLOCK = 500000000 };      // the second one is what the firmware says when somebody asks
static uint64_t core_clocks(uint64_t n) { return (uint64_t)((double)n * 1e9 / board.core); }                  // in ns

static void wrong(const char *what) { printf("FAILED board: %s\n", what), board_failures++; }

// ---- interrupts. One at a time, and none while the program has switched them off

static unsigned critical;
static bool inside;                                            // of an interrupt
static TIRQHandler *handler[IRQ_LINES];
static void *handler_for[IRQ_LINES];
static void interrupts(void);

unsigned CurrentExecutionLevel(void) { return inside || critical ? IRQ_LEVEL : TASK_LEVEL; }
void EnterCritical(unsigned) { critical++; }
void LeaveCritical(void)
{
    assert(critical);
    critical--;
    interrupts();
}

CSpinLock::CSpinLock(unsigned level) : m_nTargetLevel(level), m_nLocked(0) { }
CSpinLock::~CSpinLock(void) { if (m_nLocked) wrong("a lock goes away while somebody holds it"); }
void CSpinLock::Acquire(void)
{
    if (m_nTargetLevel >= IRQ_LEVEL) EnterCritical();
    else if (inside) wrong("an interrupt takes a lock that is only for tasks");
    if (m_nLocked) {
        puts("FAILED board: somebody waits for a lock that will never be released");
        fflush(stdout);
        _exit(1);
    }
    m_nLocked = 1;
}
void CSpinLock::Release(void)
{
    if (!m_nLocked) wrong("a lock gets released that nobody holds");
    m_nLocked = 0;
    if (m_nTargetLevel >= IRQ_LEVEL) LeaveCritical();
}

void CInterruptSystem::ConnectIRQ(unsigned n, TIRQHandler *run, void *with)
{
    if (handler[n]) wrong("two handlers for one interrupt");
    handler[n] = run, handler_for[n] = with;
}
void CInterruptSystem::DisconnectIRQ(unsigned n)
{
    if (!handler[n]) wrong("this interrupt has no handler that could be taken away");
    handler[n] = NULL;
}
alignas(16) static char room[4096];                            // the objects themselves are not needed, only some of their functions
CInterruptSystem *CInterruptSystem::Get(void) { return (CInterruptSystem *)room; }

// ---- memory that the DMA controller can reach, and the cache before it. The program sees near[], the controller far[]. A line that the
// program wrote gets to far[] when it is cleaned, or at any other time. What the controller wrote is seen after the line was given up.

enum { MEMORY = 256 << 10, LINE = 64 };
static uint8_t *near, far[MEMORY], known[MEMORY];              // known: what near[] was when both were the same
static size_t used;
static int blocks;

static void line_out(size_t at)
{
    if (!memcmp(near + at, known + at, LINE)) return;
    memcpy(far + at, near + at, LINE);
    memcpy(known + at, near + at, LINE);
}

static void lines_out(void) { for (size_t at = 0; at < used; at += LINE) line_out(at); }

void CleanAndInvalidateDataCacheRange(u64 address, u64 length)
{
    size_t from = address - (uintptr_t)near;
    if (from + length > used) return wrong("the cache is cleaned for memory that nobody has asked for");
    for (size_t at = from & ~(size_t)(LINE - 1); at < from + length; at += LINE) {
        line_out(at);
        memcpy(near + at, far + at, LINE);
        memcpy(known + at, far + at, LINE);
    }
}

static void *take(size_t size, int kind)                       // like Circle: each block starts with a line for itself
{
    if (kind != HEAP_DMA30) wrong("memory of the wrong kind");
    size = (size + LINE - 1) & ~(size_t)(LINE - 1);
    if (!blocks) lines_out(), used = 0;
    uint8_t *block = near + used + LINE;
    if (used + LINE + size > MEMORY) abort();
    used += LINE + size;
    memset(block - LINE, 0xa5, LINE + size);                   // somebody else had it before, and the cache still holds that
    blocks++;
    return block;
}
void *operator new(size_t size, int kind) { return take(size, kind); }
void *operator new[](size_t size, int kind) { return take(size, kind); }

static int objects;                                            // in the usual memory
static void *get(size_t size) { objects++; return malloc(size); }
static void give(void *p)
{
    if (!p) return;
    if (near && (uint8_t *)p >= near && (uint8_t *)p < near + MEMORY) blocks--;
    else objects--, free(p);
}
int board_objects(void) { return objects; }
void *operator new(size_t size) { return get(size); }
void *operator new[](size_t size) { return get(size); }
void operator delete(void *p) noexcept { give(p); }
void operator delete[](void *p) noexcept { give(p); }
void operator delete(void *p, size_t) noexcept { give(p); }
void operator delete[](void *p, size_t) noexcept { give(p); }

// ---- the chips on the I2C bus

static struct written list[4096];
static int lines;
static uint64_t last_written;

static struct {
    uint16_t r[56], latch[2], gain[2], digital_latch[2], digital[2];
    uint8_t first; int n; uint64_t pll_on, vmid_on, vref_on; const char *trouble;
} wm;
static struct { uint8_t r[2][128], pointer; int n; uint64_t bias_on; const char *trouble; } aic;
static uint64_t clocks_since, sent, frame;                     // the codec's clocks; frames since then, and altogether
static unsigned rate, told;                                    // 0: they stand still. told: what the registers say
static bool torn;                                              // only one half of the next frame comes: the clocks have just begun
static struct path present;                                    // what the registers make of the sound now

static void wm_reset(void)                                     // pages 67 to 69
{
    static const uint16_t reset[56] = {
        0x097, 0x097, 0, 0, 0, 0x008, 0, 0x00a, 0x1c0, 0, 0x0ff, 0x0ff, 0, 0, 0, 0, 0, 0x07b, 0x100, 0x032, 0, 0x0c3, 0x0c3, 0x1c0, 0, 0, 0, 0,
        0, 0, 0, 0, 0x100, 0x100, 0x050, 0x050, 0x050, 0x050, 0, 0, 0, 0, 0x040, 0, 0, 0x050, 0x050, 0, 0x002, 0x037, 0x04d, 0x080,
        0x008, 0x031, 0x026, 0x0e9,
    };
    memcpy(wm.r, reset, sizeof reset);
    wm.latch[0] = wm.latch[1] = wm.gain[0] = wm.gain[1] = 0x97;
    wm.digital_latch[0] = wm.digital_latch[1] = wm.digital[0] = wm.digital[1] = 0xc3;
    wm.trouble = NULL;
}

static void wm_write(unsigned reg, unsigned value)
{
    if (reg >= 56) return wrong("the WM8960 has no such register");
    if (reg == 15) return wm_reset();                          // page 72
    unsigned was = wm.r[reg];
    wm.r[reg] = value;
    auto trouble = [](const char *what) { if (!wm.trouble) wm.trouble = what; };
    bool adc = wm.r[25] & 0xc;
    if (reg < 2) {                                             // page 22: both change when a value with IPVU comes
        wm.latch[reg] = value & 0xff;
        if (value & 0x100) wm.gain[0] = wm.latch[0], wm.gain[1] = wm.latch[1];
    }
    if (reg == 21 || reg == 22) {                              // page 26: ADCVU does the same for the digital volume
        wm.digital_latch[reg - 21] = value & 0xff;
        if (value & 0x100) wm.digital[0] = wm.digital_latch[0], wm.digital[1] = wm.digital_latch[1];
    }
    if (reg == 9 && adc && (was ^ value) & 0x40) trouble("ALRCGPIO changes while the ADC is on (p. 48)");
    if (reg >= 52 && wm.r[26] & 1) trouble("the PLL gets other numbers while it runs");
    if (reg == 25) {
        if ((value & 0x180) && !(was & 0x180)) wm.vmid_on = now;
        if ((value & 0x40) && !(was & 0x40)) {
            wm.vref_on = now;
            uint64_t need = (value & 0x180) == 0x180 ? 75000000 : 750000000;   // 3 times 10 uF times half the divider
            if (!(value & 0x180) || now - wm.vmid_on < need) trouble("VREF is on before VMID is there");
        }
        if (value & 0x3c && !(value & 0x40)) trouble("something is on without VREF (p. 64)");
        if (value & 1 && adc) trouble("DIGENB while an ADC is on (p. 66)");
    }
    if (reg == 26) {
        if (value & 1 && !(was & 1)) {
            wm.pll_on = now;
            if (!(wm.r[25] & 0x40)) trouble("the PLL is on without VREF (p. 64)");
        }
        if (value & 0x1fe) trouble("an output is on");
    }
    if (reg == 4 && value & 1 && (!(wm.r[26] & 1) || now - wm.pll_on < 1000000)) trouble("the PLL has not settled when it gets used");
    if ((reg == 4 || reg == 7 || reg == 8) && adc && was != value) trouble("the clocks change while the ADC runs");
}

static double wm_sysclk(void)
{
    double clock = board.crystal;
    if (wm.r[4] & 1) {
        if (!(wm.r[26] & 1) || !(wm.r[25] & 0x40)) return 0;
        double k = (wm.r[53] & 0xff) * 65536. + (wm.r[54] & 0xff) * 256. + (wm.r[55] & 0xff);
        double ratio = (wm.r[52] & 15) + (wm.r[52] & 0x20 ? k / 16777216. : 0);
        clock *= ratio / (wm.r[52] & 0x10 ? 2 : 1) / 4;        // pages 60 and 61
        if (clock * 4 < 90e6 || clock * 4 > 100e6 || (wm.r[52] & 15) <= 5 || (wm.r[52] & 15) >= 13)
            wm.trouble = "the PLL is outside of its range (p. 61)";
    }
    return wm.r[25] & 1 ? 0 : clock / ((wm.r[4] >> 1 & 3) == 2 ? 2 : 1);       // page 57
}

static struct path wm_sound(void)
{
    static const double adc_divider[8] = { 1, 1.5, 2, 3, 4, 5.5, 6, 0 };
    static const double bit_divider[16] = { 1, 1.5, 2, 3, 4, 5.5, 6, 8, 11, 12, 16, 22, 24, 32, 32, 32 };
    static const int boost[4] = { 0, 1300, 2000, 2900 }, bits[4] = { 16, 20, 24, 32 };
    struct path s = {};
    const uint16_t *r = wm.r;
    double sysclk = wm_sysclk(), adc = adc_divider[r[4] >> 6 & 7] ? sysclk / 256 / adc_divider[r[4] >> 6 & 7] : 0;
    double dac = adc_divider[r[4] >> 3 & 7] ? sysclk / 256 / adc_divider[r[4] >> 3 & 7] : 0;             // DACLRC (p. 57): the Pi's frames
    bool on = r[25] & 0xc, pin = r[24] & 4 && on;              // DACLRC: with only the ADC on, it runs if LRCM says so (p. 53, 54)
    if (!(r[9] & 0x40) && r[7] & 0x40 && on) s.trouble = "two outputs at one wire: ADCLRC and DACLRC (p. 48)";
    s.master = r[7] & 0x40;                                    // page 52
    if (on && adc != dac) s.trouble = "the ADC and DACLRC have different rates (p. 48)";
    s.rate = s.master && pin ? (unsigned)lround(dac) : 0;
    s.bits = bits[r[7] >> 2 & 3];
    s.slot = dac ? (unsigned)lround(sysclk / bit_divider[r[8] & 15] / dac / 2) : 0;      // page 58
    s.i2s = (r[7] & 0x1b3) == 0x002;                           // FORMAT, and nothing turned round
    s.outputs_off = !(r[26] & 0x1fe) && !(r[47] & 0xc) && !(r[49] & 0xc0);
    s.highpass = r[5] & 1 ? 0 : 3.7;                           // page 27
    for (int side = 0; side < 2; side++) {
        unsigned path = r[32 + side], digital = wm.digital[side];              // pages 20 to 27
        bool open = path & 0x100 && path & 8 && !(path & 0xc0) && r[25] & 0x40 && r[25] >> (5 - side) & 1 && r[47] >> (5 - side) & 1 &&
            r[25] >> (3 - side) & 1 && !(wm.gain[side] & 0x80) && digital;
        s.gain[side] = !open ? -10000 : -1725 + 75 * (wm.gain[side] & 0x3f) + boost[path >> 4 & 3] + ((int)digital - 195) * 50;
    }
    if (!s.trouble) s.trouble = wm.trouble;
    return s;
}

static void aic_reset(void)                                    // pages 48 to 87
{
    memset(aic.r, 0, sizeof aic.r);
    static const uint8_t reset[][2] = { { 3, 0x10 }, { 4, 0x04 }, { 11, 0x01 }, { 15, 0x80 }, { 16, 0x80 }, { 17, 0xff }, { 18, 0xff }, { 19, 0x78 },
        { 20, 0x78 }, { 21, 0x78 }, { 22, 0x78 }, { 23, 0x78 }, { 24, 0x78 }, { 43, 0x80 }, { 44, 0x80 }, { 102, 0x02 }, { 107, 0x30 } };
    for (auto &r : reset) aic.r[0][r[0]] = r[1];
    static const uint8_t filter[6] = { 0x39, 0x55, 0xf3, 0x2d, 0x53, 0x7e };
    for (int at : { 21, 47, 65, 71 }) memcpy(&aic.r[1][at], filter, 6);
    aic.trouble = NULL;
}

static void aic_write(unsigned reg, unsigned value)
{
    auto trouble = [](const char *what) { if (!aic.trouble) aic.trouble = what; };
    unsigned page = aic.r[0][0] & 1;
    if (!reg) {
        if (value > 1) trouble("there are only two pages");
        aic.r[0][0] = aic.r[1][0] = value & 1;
        return;
    }
    if (page) {
        if (reg > 76 || (reg > 54 && reg < 65)) trouble("a register of page 1 that nobody may write (p. 85, 87)");
        if (aic.r[0][19] & 4 || aic.r[0][22] & 4) trouble("the filter changes while the ADC runs");
    }
    if (page || reg != 1) aic.r[page][reg] = value;
    if (page) return;
    if (reg == 1 && value & 0x80) return aic_reset();          // page 48
    static const uint8_t reserved[] = { 20, 23, 36, 42, 81 };
    for (uint8_t r : reserved) if (reg == r) trouble("a register that nobody may write");
    if (reg == 107 && (value & 0x32) != 0x30) trouble("register 107: two bits have to be ones (p. 77)");
    if (reg == 25) aic.bias_on = value & 0xc0 ? now : 0;
    bool adc = aic.r[0][19] & 4 || aic.r[0][22] & 4;
    if (adc && (reg == 2 || reg == 3 || reg == 8 || reg == 9 || reg == 101 || reg == 102)) trouble("the clocks change while the ADC runs");
}

static struct path aic_sound(void)
{
    static const int bits[4] = { 16, 20, 24, 32 };
    struct path s = {};
    const uint8_t *r = aic.r[0], *f = aic.r[1];
    double clock = board.crystal, codec = 0;
    unsigned q = r[3] >> 3 & 15;
    if (r[101] & 1 && !(r[102] & 0xc0)) codec = clock / (128 * (q < 2 ? q + 16 : q));                    // pages 27, 49, 75
    static const double divider[16] = { 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5, 5.5, 6, 0, 0, 0, 0, 0 };
    codec = divider[r[2] >> 4] ? codec / divider[r[2] >> 4] : 0;                                         // page 48
    bool on = r[19] & 4 || r[22] & 4;
    s.master = (r[8] & 0xc0) == 0xc0;                          // page 50
    s.rate = s.master && (on || r[8] & 0x10) ? (unsigned)lround(codec) : 0;
    s.bits = bits[r[9] >> 4 & 3];
    s.slot = r[9] & 8 ? 128 : s.bits;                          // page 51
    if (s.bits == 20 || s.bits == 24) s.trouble = "the bit clock is not even with this word length (p. 22)";
    s.i2s = !(r[9] & 0xc0) && !r[10];
    s.outputs_off = !(r[37] & 0xf0) && !(r[38] & 0xff);        // page 62
    for (int reg : { 51, 58, 65, 72, 86, 93 }) if (r[reg] & 1) s.outputs_off = false;                    // pages 66 to 72
    if (r[12] >> 6 == 1 && (r[12] >> 4 & 3) == 1 && (r[107] & 0xc0) == 0xc0 && !memcmp(f + 65, f + 71, 6)) {
        double n0 = (int16_t)(f[65] << 8 | f[66]), n1 = (int16_t)(f[67] << 8 | f[68]), d1 = (int16_t)(f[69] << 8 | f[70]);
        double loudest = (n0 - n1) / (32768 + d1);             // half the sample rate has to pass as it is, and nothing at 0 Hz (p. 29)
        if (n0 + n1 == 0 && fabs(loudest - 1) < 1e-4) s.highpass = -log(d1 / 32768) * s.rate / 2 / M_PI;
        else s.trouble = "the filter is no high-pass filter";
    } else if (r[12] & 0xf0) s.highpass = 0.0045 * s.rate;     // page 52
    for (int side = 0; side < 2; side++) {                     // pages 54 to 58
        unsigned line = r[side ? 22 : 19], other = r[side ? 24 : 21], level = line >> 3 & 15;
        bool open = r[25] & 0xc0 && line & 4 && !(line & 0x80) && level <= 8 && !(r[15 + side] & 0x80);
        if ((other & 0x78) != 0x78 || r[17 + side] != 0xff) s.trouble = "another input is mixed into it";
        s.gain[side] = open ? (r[15 + side] & 0x7f) * 50 - (int)level * 150 : -10000;
    }
    if (r[0]) s.trouble = "page 1 is left open";
    if (!s.trouble) s.trouble = aic.trouble;
    return s;
}

void board_look(void)
{
    present = plugged == V1 ? wm_sound() : plugged == V2 ? aic_sound() : (struct path){};
    bool begins = present.rate && !told;
    told = present.rate;
    if (board.stops) present.rate = 0;
    if (present.rate == rate) return;
    rate = present.rate, clocks_since = now, sent = 0;
    if (begins) torn = true, clocks_since += board.begins;     // no data sheet says how long it takes, nor what the first clocks look like
}

struct path board_sound(void) { return present; }

// One transfer: begin, then bytes, then end. A chip that does not answer lets the data line high
static uint8_t talks_to, pointer;
static struct written transfer;

static bool chip_begin(uint8_t address, bool read)
{
    talks_to = address;
    transfer = {};
    transfer.address = address;
    wm.n = aic.n = 0;
    switch (address) {
    case 0x1a: return !read ? plugged == V1 || plugged == WM8731 || plugged == READABLE_1A || plugged == SILENT_1A : plugged == READABLE_1A;
    case 0x18: return plugged == V2 || plugged == ACCELEROMETER || plugged == DEAF_18;
    default: return false;
    }
}

static bool chip_put(uint8_t byte)
{
    if (transfer.n < 2) transfer.byte[transfer.n] = byte;
    transfer.n++;
    if (plugged == V1) {
        if (++wm.n == 1) wm.first = byte;
        else if (wm.n == 2) wm_write(wm.first >> 1, (wm.first & 1) << 8 | byte), board_look();
        else return false;
    } else if (plugged == V2) {
        if (!aic.n++) aic.pointer = byte;
        else aic_write(aic.pointer++ & 127, byte), board_look();
    } else if (transfer.n == 1) pointer = byte;
    return true;
}

static uint8_t chip_get(void)
{
    if (plugged == V2) return aic.r[aic.r[0][0] & 1][aic.pointer++ & 127];
    if (plugged == ACCELEROMETER) return pointer++ == 0x0f ? 0x33 : 0;
    return 0xff;
}

static void chip_end(void)
{
    if (!transfer.n || lines >= (int)(sizeof list / sizeof *list)) return;
    transfer.us = (now - last_written) / 1000;
    last_written = now;
    list[lines++] = transfer;
}

int board_written(const struct written **to) { *to = list; return lines; }
void board_forget(void) { lines = 0, last_written = now; }

// ---- the I2C block (BSC1, page 24 to 30)

enum : uint32_t { I2CEN = 1 << 15, ST = 1 << 7, CLEAR = 3 << 4, READ = 1 };                   // control
enum : uint32_t { TA = 1, DONE = 2, TXD = 1 << 4, RXD = 1 << 5, ERR = 1 << 8, CLKT = 1 << 9 };  // status
static struct {
    uint32_t dlen, a, div, flags;
    uint8_t queue[16], shift;
    int fill, left, again_left, count;
    bool active, read, addressed, again, again_read;
    uint64_t due;
} i2c;

static void i2c_begin(bool read, uint32_t n)
{
    i2c.active = true, i2c.addressed = i2c.again = false, i2c.read = read, i2c.left = n;
    i2c.due = board.clock_down || (board.hang >= 0 && i2c.count >= board.hang) ? NEVER : now + core_clocks(10ull * i2c.div);
}

static void i2c_finish(uint32_t flags) { i2c.active = false, i2c.flags |= DONE | flags, i2c.due = NEVER, i2c.count++; }

static void i2c_next(void)                                     // byte, or the end
{
    if (i2c.left) {
        if (!i2c.read) {
            if (!i2c.fill) { i2c.due = NEVER; return; }        // it waits for the program
            i2c.shift = i2c.queue[0];
            memmove(i2c.queue, i2c.queue + 1, --i2c.fill);
        }
        i2c.due = now + core_clocks(9ull * i2c.div);
        return;
    }
    if (!board.data_down) chip_end();
    if (i2c.again) return i2c_begin(i2c.again_read, i2c.again_left);
    i2c_finish(0);
}

static void i2c_event(void)
{
    bool good = true;
    if (board.data_down) {
        if (i2c.addressed && i2c.read && i2c.fill < 16) i2c.queue[i2c.fill++] = 0;
        if (i2c.addressed) i2c.left--;
    } else if (!i2c.addressed) {
        good = chip_begin(i2c.a & 0x7f, i2c.read);
        if (board.refuse >= 0 && i2c.count == board.refuse) good = false, board.refuse = -1;
    } else if (i2c.read) {
        if (i2c.fill < 16) i2c.queue[i2c.fill++] = chip_get();
        i2c.left--;
    } else {
        good = chip_put(i2c.shift);
        i2c.left--;
    }
    i2c.addressed = true;
    if (!good) return i2c_finish(ERR);
    i2c_next();
}

// ---- the pins (page 65)

static uint32_t function[6], pull[4], out;
static int released;                                           // clocks that the program made by hand
static bool clock_was = true;

unsigned board_pins(int pin) { return function[pin / 10] >> pin % 10 * 3 & 7; }
unsigned board_pull(int pin) { return pull[pin / 16] >> pin % 16 * 2 & 3; }
static bool pulled_down(int pin) { return board_pins(pin) == 1 && !(out >> pin & 1); }

static void pins_changed(void)
{
    if (board_pins(2) == 1 && out >> 2 & 1) wrong("the I2C data line is driven high: a chip may pull it down");
    bool clock = !pulled_down(3) && !board.clock_down;
    if (clock && !clock_was && !pulled_down(2) && ++released >= 9) board.data_down = false;
    clock_was = clock;
}

static uint32_t levels(void)
{
    uint32_t l = 0;
    if (!board.button) l |= 1 << 17;
    if (!board.data_down && !pulled_down(2)) l |= 1 << 2;
    if (!board.clock_down && !pulled_down(3)) l |= 1 << 3;
    return l;
}

// ---- the SPI block (page 136), and the lights behind it. Each light takes the first 32 bits that begin with 111 after 32 zeros, and passes
// on the rest. Its new colour is seen when the clock went on for a while after that

static struct { uint32_t cs, clk; uint8_t queue[64]; int fill; uint64_t due; } spi = {};
static uint32_t light[3];
static int light_at, zeros;                                    // light_at: the next one that takes something; 3: all have it
static uint32_t word;
static int word_bytes;
static unsigned light_bytes;
static bool lit;

static void light_byte(uint8_t b)
{
    light_bytes++;
    if (board_pins(10) != 4 || board_pins(11) != 4 || (plugged != V1 && plugged != V2)) return;
    if (light_at < 0) {
        zeros = b ? 0 : zeros + 1;
        if (zeros == 4) light_at = word_bytes = 0;
        return;
    }
    if (light_at == 3) {                                       // the clocks after the last one: at least 2 for three lights; clones want 32
        zeros = b ? 0 : zeros + 1;
        if (zeros == 4) lit = true, zeros = 0, light_at = -1;
        return;
    }
    if (!word_bytes && !b) return;                             // more than 32 zeros
    if (!word_bytes && b >> 5 != 7) { zeros = 0, light_at = -1; return; }
    word = word << 8 | b;
    if (++word_bytes == 4) light[light_at++] = word, word_bytes = 0, zeros = 0;
}

static void spi_event(void)
{
    light_byte(spi.queue[0]);
    memmove(spi.queue, spi.queue + 1, --spi.fill);
    spi.due = spi.fill ? now + core_clocks(8ull * (spi.clk ? spi.clk : 65536)) : NEVER;
}

bool board_lights(uint32_t to[3], int brightness[3])
{
    for (int i = 0; i < 3; i++) {
        brightness[i] = light[i] >> 24 & 31;
        to[i] = (light[i] & 0xff) << 16 | (light[i] & 0xff00) | (light[i] >> 16 & 0xff);
    }
    return lit;
}
unsigned board_light_bytes(void) { return light_bytes; }

// ---- the sound block (page 113 to 131) and the DMA controller (page 34 to 64)

enum : uint32_t { EN = 1, RXON = 2, RXCLR = 16, DMAEN = 1 << 9, RXERR = 1 << 16, RXFULL = 1 << 20, RXSEX = 1 << 23, STBY = 1 << 25 };
static struct { uint32_t cs, mode, rxc, txc, dreq, queue[64]; unsigned first; int fill; uint64_t on, clear; } pcm;
static struct channel { uint32_t cs, block, info, from, to, length, next; uint64_t due, raised; uint32_t value; bool waiting; } channels[16];
static uint32_t enabled;
static uint16_t taken;                                         // by the program

void board_sample(uint64_t frame, int32_t to[2])
{
    static const int32_t edges[] = { 0x7fffff, 0x7fff80, 0x7fff7f, -0x800000, -0x7fff81, -0x7fff80, -0x7fff7f, 0x80, 0x7f, -0x80, -0x81, 0, -1, 1 };
    uint32_t n = (uint32_t)frame;
    to[0] = (int32_t)((n * 0x9e3779b1u) ^ 0x5a5a5a00u) >> 8;
    to[1] = (int32_t)((n * 0x85ebca6bu) ^ 0x13579b00u) >> 8;
    if (n % 7 == 3) to[0] = edges[n / 7 % 14];
    if (n % 11 == 5) to[1] = edges[n / 11 % 14];
}
uint64_t board_frame(void) { return frame; }

static bool pcm_put(uint32_t w)
{
    if (pcm.fill == 64) { pcm.cs |= RXERR; return false; }     // the new one is lost
    pcm.queue[(pcm.first + pcm.fill++) % 64] = w;
    return true;
}

static uint32_t pcm_get(void)
{
    if (!pcm.fill) { wrong("the sound block is read while it has nothing"); return 0; }
    pcm.fill--;
    return pcm.queue[pcm.first++ % 64];
}

static uint32_t channel_bits(const uint8_t slots[64], uint32_t field)
{
    if (!(field & 0x4000)) return 0;
    int width = 8 + (field & 15) + (field & 0x8000 ? 16 : 0), at = field >> 4 & 0x3ff;
    uint32_t w = 0;
    for (int i = 0; i < width; i++) w = w << 1 | (at + i < 64 ? slots[at + i] : 0);
    return pcm.cs & RXSEX && width < 32 && w >> (width - 1) & 1 ? w | ~0u << width : w;
}

static void frame_event(void)                                  // the codec has sent both samples
{
    uint64_t begin = clocks_since + sent * 1000000000 / rate;
    int32_t s[2];
    const struct path &is = present;
    board_sample(frame++, s);
    sent++;
    if (board.stall) board.stall--;
    if (pcm.clear) pcm.fill = 0, pcm.clear = 0;
    if (board_pins(18) != 4 || board_pins(19) != 4 || board_pins(20) != 4) return;
    if ((pcm.cs & (STBY | RXON | EN)) != (STBY | RXON | EN)) { torn = false; return; }
    if (torn) { torn = false; pcm_put(0); return; }
    if (begin < pcm.on) return;
    uint8_t slots[64] = {};                                    // the data line, from the falling edge of the frame clock on: left first, one bit late
    for (int side = 0; side < 2; side++) for (int i = 0; i < 24 && is.i2s; i++)
        slots[32 * side + 1 + i] = is.gain[side] > -10000 ? (uint32_t)s[side] >> (23 - i) & 1 : 0;
    if (!(pcm.mode & 1 << 23) || !(pcm.mode & 1 << 21)) return wrong("both the Pi and the codec make the clocks");
    if (!(pcm.mode & 1 << 20)) { uint8_t t[32]; memcpy(t, slots, 32), memcpy(slots, slots + 32, 32), memcpy(slots + 32, t, 32); }
    if (!(pcm.mode & 1 << 22)) wrong("the sound block reads the data line just when it changes");
    pcm_put(channel_bits(slots, pcm.rxc >> 16));
    pcm_put(channel_bits(slots, pcm.rxc & 0xffff));
}

static void block_load(struct channel &c)
{
    size_t at = (c.block & 0x3fffffff) - (uintptr_t)near;
    if (c.block & 31 || at + 32 > used) { c.cs |= CS_ERROR | CS_INT, c.cs &= ~CS_ACTIVE; return wrong("the DMA controller finds no control block"); }
    uint32_t w[8];
    memcpy(w, far + at, sizeof w);
    c.info = w[0], c.from = w[1], c.to = w[2], c.length = w[3], c.next = w[5];
    if (w[4] || w[6] || w[7]) wrong("a control block has something in fields that have to be 0");
}

static void far_write(uint32_t bus, uint32_t value)
{
    size_t at = (bus & 0x3fffffff) - (uintptr_t)near;
    if (at + 4 > used) return wrong("the DMA controller writes where it must not");
    memcpy(far + at, &value, 4);
}

static uint64_t piece;
uint64_t board_piece(void) { return piece; }

static void block_done(struct channel &c)                      // its last word is in the memory now
{
    piece = now;
    far_write(c.to, c.value);
    c.waiting = false, c.due = NEVER;
    c.cs |= CS_END;
    if (c.info & TI_INTEN && !(c.cs & CS_INT)) c.cs |= CS_INT, c.raised = now;
    if (!c.block) c.cs &= ~CS_ACTIVE;
    else block_load(c);
}

static void dma_work(void)
{
    for (uint32_t left = enabled & 0xffff; left; left &= left - 1) {
        struct channel &c = channels[__builtin_ctz(left)];
        while (c.cs & CS_ACTIVE && !c.waiting) {
            if (!(c.info & TI_SRC_DREQ) || (c.info >> TI_PERMAP_SHIFT & 31) != DREQSourcePCMRX ||
                (c.from & 0xffffff) != (ARM_PCM_FIFO_A & 0xffffff)) {
                wrong("a DMA transfer that is not from the sound block");
                break;
            }
            if (!(pcm.cs & DMAEN) || pcm.fill <= (int)(pcm.dreq & 0x7f) || board.stall) break;
            c.value = pcm_get();
            c.length -= 4;
            if (c.length) { far_write(c.to, c.value); c.to += c.info & TI_DEST_INC ? 4 : 0; continue; }
            c.block = c.next;                                  // page 44: known before the last word has arrived
            c.waiting = true, c.due = now + board.write_time;
            if (!board.write_time) block_done(c);
        }
    }
}

const char *board_dma(void)
{
    for (auto &c : channels) if (c.cs & CS_ACTIVE) return "a DMA channel still works";
    return enabled ? "a DMA channel is still switched on" : taken ? "a DMA channel was not given back" :
        blocks ? "DMA memory was not given back" : NULL;
}

unsigned CMachineInfo::AllocateDMAChannel(unsigned kind)
{
    if (kind != DMA_CHANNEL_LITE) wrong("which kind of DMA channel is this?");
    for (int n = 7; n >= 0; n--) if (!(taken >> n & 1)) { taken |= 1 << n; return n; }
    return DMA_CHANNEL_NONE;
}
void CMachineInfo::FreeDMAChannel(unsigned n) { taken &= ~(1 << n); }

static void interrupts(void)
{
    auto other = [] {
        uint64_t length = accesses >= board.interrupt_at ? board.interrupt_for : 0;
        if (length) board.interrupt_for = 0, board_time(length);
    };
    if (board.frozen) other();
    if (critical || inside) return;
    inside = true;
    other();
    for (uint32_t left = enabled & 0xffff; left; left &= left - 1)
        for (int n = __builtin_ctz(left), again = 0; channels[n].cs & CS_INT && now >= channels[n].raised + board.late; again++) {
            if (!handler[ARM_IRQ_DMA0 + n]) { wrong("an interrupt without a handler"); break; }
            if (again > 3) { wrong("an interrupt that never ends"); break; }
            handler[ARM_IRQ_DMA0 + n](handler_for[ARM_IRQ_DMA0 + n]);
        }
    inside = false;
}

void board_interrupt(void)
{
    for (int n = ARM_IRQ_DMA0; n < ARM_IRQ_DMA0 + 16; n++) if (handler[n]) inside = true, handler[n](handler_for[n]), inside = false;
}

// ---- time

static uint64_t power;                                         // when it came
uint64_t board_ns(void) { return now; }
uint64_t board_accesses(void) { return accesses; }

void board_time(uint64_t ns)
{
    for (uint64_t end = now + ns; ; ) {
        uint64_t codec = rate ? clocks_since + (sent + 1) * 1000000000 / rate : NEVER, next = codec;
        if (i2c.active && i2c.due < next) next = i2c.due;
        if (spi.due < next && !board.spi_stops) next = spi.due;
        for (uint32_t left = enabled & 0xffff; left; left &= left - 1) {
            const struct channel &c = channels[__builtin_ctz(left)];
            if (c.waiting && c.due < next) next = c.due;
            if (c.cs & CS_INT && c.raised + board.late > now && c.raised + board.late < next) next = c.raised + board.late;
        }
        if (next - power > 100000000000 && next <= end) {
            puts("FAILED board: it hangs");
            fflush(stdout);
            _exit(1);
        }
        if (next > end) { now = end; break; }
        now = next > now ? next : now;
        if (next == codec) {
            frame_event();
            bool works = false;
            for (auto &c : channels) works |= c.cs & CS_ACTIVE;
            if (works && sent % 97 == 0) lines_out();          // the cache makes room for something else, when it hurts most
        }
        if (i2c.active && i2c.due <= now) i2c_event();
        if (spi.due <= now && !board.spi_stops) spi_event();
        for (uint32_t left = enabled & 0xffff; left; left &= left - 1)
            if (auto &c = channels[__builtin_ctz(left)]; c.waiting && c.due <= now) block_done(c);
        dma_work();
        interrupts();
    }
    interrupts();
}

u32 read32(uintptr at)
{
    accesses++;
    board_time(100);
    switch (at & ~(uintptr)0xfff) {
    case ARM_GPIO_BASE:
        if (at - ARM_GPIO_BASE < 24) return function[(at - ARM_GPIO_BASE) / 4];
        if (at - ARM_GPIO_GPPUPPDN0 < 16) return pull[(at - ARM_GPIO_GPPUPPDN0) / 4];
        return at == ARM_GPIO_GPLEV0 ? levels() : 0;
    case ARM_IO_BASE + 0x804000:
        switch (at & 0xff) {
        case 0x04: return (i2c.active && (i2c.addressed || i2c.due != NEVER) ? TA : 0) | i2c.flags | (i2c.fill < 16 ? TXD : 0) | (i2c.fill ? RXD : 0);
        case 0x10: {
            if (!i2c.fill) { wrong("the I2C block is read while it has nothing"); return 0; }
            uint8_t b = i2c.queue[0];
            memmove(i2c.queue, i2c.queue + 1, --i2c.fill);
            return b;
        }
        }
        break;
    case ARM_IO_BASE + 0x204000: return spi.cs & ~CLEAR & ~0x30000 | (spi.cs & 0x80 && !spi.fill ? 1 << 16 : 0) | 1 << 18;
    case ARM_PCM_BASE:
        switch (at) {
        case ARM_PCM_CS_A: return pcm.cs | (pcm.fill ? RXFULL : 0);
        case ARM_PCM_FIFO_A: return pcm_get();
        case ARM_PCM_MODE_A: return pcm.mode;
        case ARM_PCM_DREQ_A: return pcm.dreq;
        }
        break;
    case ARM_DMA_BASE: {
        if (at == ARM_DMA_ENABLE) return enabled;
        struct channel &c = channels[at >> 8 & 15];
        switch (at & 0xff) {
        case 0x00: return c.cs | (c.waiting ? 1 << 6 : 0);
        case 0x04: return c.block;
        }
        if (at == ARM_DMA_INT_STATUS) { uint32_t s = 0; for (int n = 0; n < 16; n++) s |= (channels[n].cs & CS_INT ? 1 : 0) << n; return s; }
        break;
    }
    case ARM_CM_BASE: return 0;
    }
    wrong("a register is read that nobody knows here");
    printf("  %lx\n", (unsigned long)at);
    return 0;
}

void write32(uintptr at, u32 value)
{
    accesses++;
    board_time(100);
    switch (at & ~(uintptr)0xfff) {
    case ARM_GPIO_BASE:
        if (at - ARM_GPIO_BASE < 24) function[(at - ARM_GPIO_BASE) / 4] = value;
        if (at - ARM_GPIO_GPPUPPDN0 < 16) pull[(at - ARM_GPIO_GPPUPPDN0) / 4] = value;
        if (at == ARM_GPIO_GPSET0) out |= value;
        if (at == ARM_GPIO_GPCLR0) out &= ~value;
        pins_changed();
        return;
    case ARM_IO_BASE + 0x804000:
        switch (at & 0xff) {
        case 0x00:
            if (value & CLEAR) i2c.fill = 0;
            if (!(value & I2CEN)) { if (i2c.active) i2c.active = false, i2c.count++; return; }
            if (!(value & ST)) return;
            if (board_pins(2) != 4 || board_pins(3) != 4) return wrong("the I2C pins do not belong to the I2C block");
            if (i2c.active) i2c.again = true, i2c.again_read = value & READ, i2c.again_left = i2c.dlen;
            else i2c_begin(value & READ, i2c.dlen);
            return;
        case 0x04: i2c.flags &= ~(value & (DONE | ERR | CLKT)); return;
        case 0x08: i2c.dlen = value; return;
        case 0x0c: i2c.a = value; return;
        case 0x10:
            if (i2c.fill < 16) i2c.queue[i2c.fill++] = value;
            if (i2c.active && i2c.addressed && i2c.due == NEVER && i2c.left && !i2c.read) i2c_next();
            return;
        case 0x14: i2c.div = value; return;
        }
        break;
    case ARM_IO_BASE + 0x204000:
        switch (at & 0xff) {
        case 0x00:
            if (value & 0x20) spi.fill = 0, spi.due = NEVER;   // CLEAR: the queue for sending
            if (!(value & 0x80)) spi.fill = 0, spi.due = NEVER;                // nobody clocks it out any more
            spi.cs = value;
            return;
        case 0x04:
            if (!(spi.cs & 0x80)) return wrong("the SPI block is not switched on, this would be taken for something else (p. 140)");
            if (spi.fill == 64) return wrong("the queue of the SPI block is full");
            spi.queue[spi.fill++] = value;
            if (spi.fill == 1) spi.due = now + core_clocks(8ull * (spi.clk ? spi.clk : 65536));
            return;
        case 0x08: spi.clk = value; return;
        }
        break;
    case ARM_PCM_BASE:
        switch (at) {
        case ARM_PCM_CS_A: {
            uint32_t was = pcm.cs;
            if (was & RXON && value & RXON && (value & ~7u & ~RXERR & ~RXFULL) != (was & ~7u & ~RXERR))
                wrong("only the lowest 3 bits may change while the sound block runs (p. 121)");
            pcm.cs = (value & ~(RXERR | RXCLR | RXFULL | 8)) | (was & ~value & RXERR);
            if (value & RXCLR && rate) pcm.clear = now;        // needs two clocks of the codec (p. 122). Without them, let nothing happen
            if (value & RXON && !(was & RXON)) pcm.on = now;
            break;
        }
        case ARM_PCM_MODE_A: pcm.mode = value; break;
        case ARM_PCM_RXC_A: pcm.rxc = value; break;
        case ARM_PCM_TXC_A: pcm.txc = value; break;
        case ARM_PCM_DREQ_A: pcm.dreq = value; break;
        default: wrong("a register of the sound block that nobody knows here");
        }
        if (pcm.clear && rate && now - pcm.clear > 1000) pcm.fill = 0, pcm.clear = 0;
        return;
    case ARM_DMA_BASE: {
        if (at == ARM_DMA_INT_STATUS) return;
        if (at == ARM_DMA_ENABLE) { enabled = value; return; }
        struct channel &c = channels[at >> 8 & 15];
        switch (at & 0xff) {
        case 0x00:
            if (value & CS_RESET) { c = {}; c.due = NEVER; return; }
            if (c.cs & CS_ACTIVE && !(value & CS_ACTIVE) && pcm.fill) pcm_get();                 // this word was on its way already
            c.cs = (c.cs & ~(value & (CS_INT | CS_END)) & (CS_INT | CS_END | CS_ERROR)) | (value & ~(CS_INT | CS_END | CS_ERROR | 1 << 6));
            if (value & CS_ACTIVE && c.block && !c.waiting && !c.length) block_load(c);
            return;
        case 0x04: c.block = value, c.length = 0; return;
        case 0x1c: c.next = value; return;
        }
        break;
    }
    case ARM_CM_BASE: return;
    }
    wrong("a register is written that nobody knows here");
    printf("  %lx\n", (unsigned long)at);
}

// ---- what else the driver takes from Circle

unsigned CTimer::GetClockTicks(void) { board_time(100); return (unsigned)(now / 1000); }
void CTimer::SimpleusDelay(unsigned us) { board_time(us * 1000ull); }
void CTimer::SimpleMsDelay(unsigned ms) { board_time(ms * 1000000ull); }
CTimer *CTimer::Get(void) { return (CTimer *)room; }

CMachineInfo *CMachineInfo::Get(void) { return (CMachineInfo *)room; }
unsigned CMachineInfo::GetClockRate(u32) const { return CORE_CLOCK; }
unsigned CMachineInfo::GetGPIOClockSourceRate(unsigned) { return 750000000; }
unsigned CMachineInfo::GetGPIOPin(TGPIOVirtualPin) const { return GPIO_PINS; }
TMachineModel CMachineInfo::GetMachineModel(void) const { return MachineModel4B; }
void CGPIOManager::ConnectInterrupt(CGPIOPin *) { wrong("nobody asked for an interrupt of a pin"); }
void CGPIOManager::DisconnectInterrupt(CGPIOPin *) { }
CKernelOptions *CKernelOptions::Get(void) { return NULL; }
int CKernelOptions::GetAppOptionSignedDecimal(const char *, int usual) const { return usual; }

static int devices;
CDeviceNameService *CDeviceNameService::Get(void) { return (CDeviceNameService *)room; }
void CDeviceNameService::AddDevice(const char *, CDevice *, boolean) { if (devices++) wrong("two sound devices of the same name"); }
void CDeviceNameService::RemoveDevice(const char *, boolean) { devices--; }

extern "C" void assertion_failed(const char *what, const char *file, unsigned line)
{
    printf("FAILED assertion %s in %s:%u\n", what, file, line);
    fflush(stdout);
    abort();
}

// ---- tasks: the test itself, and maybe one more. One of them works until it waits for something

static struct { bool lives; uint64_t wake; void (*run)(void); } tasks[2] = { { true } };
static int running;

static void second(void *)
{
    for (;;) {
        tasks[1].run();
        tasks[1].lives = false;
        tasks[1].wake = NEVER;
        running = 0;
        fiber_switch(NULL, NULL);
    }
}

static void sleep_ms(unsigned ms)
{
    if (inside || critical) wrong("something sleeps in an interrupt, or while it holds a lock");
    int me = running, other = !me;
    tasks[me].wake = now + ms * 1000000ull;
    if (tasks[other].lives && tasks[other].wake <= tasks[me].wake) {
        if (tasks[other].wake > now) board_time(tasks[other].wake - now);
        running = other;
        fiber_switch(other ? &tasks[1] : NULL, second);        // it comes back when the other one sleeps for longer, or ends
    }
    board_time(tasks[me].wake > now ? tasks[me].wake - now : 1000);            // the round of all tasks also takes a moment
}

CScheduler *CScheduler::Get(void) { return (CScheduler *)room; }
void CScheduler::MsSleep(unsigned ms) { sleep_ms(ms); }
void let_others(unsigned ms) { sleep_ms(ms); }

void board_task(void (*run)(void))
{
    assert(!tasks[1].lives);
    tasks[1] = { true, now, run };
}
bool board_task_runs(void) { return tasks[1].lives; }

// ---- on and off

void board_restart(void)
{
    critical = 0, inside = false, devices = 0;
    memset(handler, 0, sizeof handler);
    if (!near) near = (uint8_t *)mmap((void *)0x10000000, MEMORY, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (near != (void *)0x10000000) abort();                   // the DMA controller knows only 30 bits of an address
    memset(near, 0, MEMORY), memset(far, 0, sizeof far), memset(known, 0, sizeof known);
    used = 0, blocks = 0;
    i2c = {};
    i2c.div = 1500, i2c.due = NEVER;
    spi = {};
    spi.due = NEVER;
    pcm = {};
    pcm.dreq = 0x10303020;                                     // page 128
    for (auto &c : channels) c = {}, c.due = NEVER;
    enabled = 0, taken = 0;
    memset(function, 0, sizeof function);
    pull[0] = 0xaaa95555, pull[1] = 0xa0aaaaaa;                // pages 74 to 76. Those above 31 have nothing to do with a HAT
    out = 0, released = 0, clock_was = true;
    light_at = -1, zeros = 0;
}

void board_plug(enum plug hat)
{
    if (hat != NOTHING) wm_reset(), aic_reset();               // it had no power
    plugged = hat;
    board_look();
}

void board_on(enum plug hat)
{
    plugged = NOTHING;
    board = {};
    board.refuse = board.hang = -1;
    board.crystal = hat == V2 ? 24.576e6 : 24e6;
    board.core = CORE_CLOCK;
    board.begins = 5000000;
    power = now;
    rate = told = 0, sent = 0, torn = false;
    wm_reset(), aic_reset();
    board_restart();
    plugged = hat;
    memset(light, 0, sizeof light), lit = false, light_bytes = 0;
    board_forget();
}
