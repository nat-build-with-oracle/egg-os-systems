// The way from the loader to the system that it has loaded, and what is left of it if the board comes back here. Made from ../../flow-os-pi/src/pi/update.cpp
#include "loader.h"
#include <circle/bcm2835.h>
#include <circle/bcm2836.h>
#include <circle/bcmpropertytags.h>
#include <circle/bcmwatchdog.h>
#include <circle/interrupt.h>
#include <circle/memio.h>
#include <circle/memory.h>
#include <circle/synchronize.h>
#include <circle/sysconfig.h>
#include <circle/timer.h>
#include <circle/usb/dwhci.h>
#include <string.h>

// The first 512 KB belong to nobody but the firmware, which has the other cores waiting at the very beginning. src/arrived.h knows MARK as well
enum : uintptr_t { PIECE = 0x60000, MARK = 0x61000, SYSTEM_AT = MEM_KERNEL_START };
enum : size_t { TWO_MB = 2 << 20, KEEP_FREE = 24 << 20, MOST = 256 << 20 };

extern "C" {
extern char leave_jump[], leave_jump_end[];
[[noreturn]] void leave(uintptr_t to, const void *from, size_t n, uintptr_t where, uintptr_t tree);
}

static struct mark { char what[8]; struct before was; uint32_t sum; } mark;

static uint32_t sum(const struct mark *m)                      // what a memory without power for a moment has in it is no mark
{
    uint32_t s = 2166136261u;
    for (size_t i = 0; i < offsetof(struct mark, sum); i++) s = (s ^ ((const uint8_t *)m)[i]) * 16777619u;
    return s;
}

struct before start_before(void)
{
    auto left = (struct mark *)MARK;
    mark = *left;
    memset(left, 0, sizeof *left);
    CleanAndInvalidateDataCacheRange(MARK, sizeof *left);
    if (memcmp(mark.what, "NETBOOT", 8) || mark.sum != sum(&mark)) memset(&mark, 0, sizeof mark);
    return mark.was;
}

bool start_usb;
static CBcmWatchdog watchdog;
void start_fed(void) { watchdog.Start(); }

char *start_room(size_t *n)
{
    static char *room;
    static size_t size;
    if (!room) {
        const size_t free = CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW);
        size = free > KEEP_FREE + 2 * TWO_MB ? free - KEEP_FREE - TWO_MB : 0;
        if (size > MOST) size = MOST;
        if (size) room = new char[size + TWO_MB];
        if (!room) size = 0;
        room += (TWO_MB - (uintptr_t)room % TWO_MB) % TWO_MB;
    }
    *n = size;
    return size ? room : NULL;
}

const char *start_fits(const struct plan *p, const char *kernel, size_t room)
{
    const uint32_t size = p->piece[KERNEL].size;
    const bool is_linux = size > 64 && !memcmp(kernel + 56, "ARM\x64", 4);     // Linux: Documentation/arch/arm64/booting.rst
    if (is_linux != p->linux_system) return is_linux ? "this kernel is a Linux, and the plan says it is not" : "this kernel is no Linux for 64 bits";
    if (!is_linux) return size < 64 ? "this kernel is too short" : NULL;
    uint64_t offset, needs;
    memcpy(&offset, kernel + 8, 8);
    memcpy(&needs, kernel + 16, 8);
    if (offset) return "this Linux is too old: it wants to be at a certain place";
    return needs > room ? "there is not enough memory for this Linux" : NULL;
}

static void wait_until(uintptr_t at, uint32_t bits, uint32_t value)             // of a register; 20 ms, then go on without it
{
    for (const uint64_t end = CTimer::GetClockTicks64() + 20000; (read32(at) & bits) != value && CTimer::GetClockTicks64() < end; ) { }
}

// Interrupts are off. What still writes into the memory by itself: as after the power switch
static void silence(uint32_t channels)
{
    CInterruptSystem::Get()->Destructor();
    if (start_usb) {                                           // a system from the card starts without it, and then it may have no power, and must not be asked anything
    // The USB controller always has a question to the adapter open: a packet for us? The answer would go into memory that is the next system's by then. So each channel gets
    // stopped first, as Linux does it (drivers/usb/dwc2), while the controller still works: it is the one that has to end them
    for (unsigned i = 0, n = DWHCI_CORE_HW_CFG2_NUM_HOST_CHANNELS(read32(DWHCI_CORE_HW_CFG2)); i < n; i++) {
        const uintptr_t at = DWHCI_HOST_CHAN_CHARACTER(i);
        const uint32_t is = read32(at);
        if (!(is & DWHCI_HOST_CHAN_CHARACTER_ENABLE)) continue;
        write32(at, (is & ~DWHCI_HOST_CHAN_CHARACTER_EP_DIRECTION_IN) | DWHCI_HOST_CHAN_CHARACTER_ENABLE | DWHCI_HOST_CHAN_CHARACTER_DISABLE);
        wait_until(at, DWHCI_HOST_CHAN_CHARACTER_ENABLE, 0);
    }
    // The USB port loses its power, so that the next system sees the adapter come. A 1 in the bits of the mask would clear them, or switch the port off alone
    write32(DWHCI_HOST_PORT, read32(DWHCI_HOST_PORT) & ~(DWHCI_HOST_PORT_DEFAULT_MASK | DWHCI_HOST_PORT_POWER));
    write32(DWHCI_CORE_AHB_CFG, 0);                            // the USB controller
    wait_until(DWHCI_CORE_RESET, DWHCI_CORE_RESET_AHB_IDLE, DWHCI_CORE_RESET_AHB_IDLE);
    write32(DWHCI_CORE_RESET, DWHCI_CORE_RESET_SOFT_RESET);
    wait_until(DWHCI_CORE_RESET, DWHCI_CORE_RESET_SOFT_RESET, 0);
    }
    write32(ARM_LOCAL_TIMER_INT_CONTROL0, 0);
    write32(ARM_LOCAL_MAILBOX_INT_CONTROL0, 0);
    enum : uint32_t { RESET = 1u << 31 };
    for (int i = 0; i < 11; i++) {                             // DMA: all channels that the firmware does not keep for itself
        if (!(channels >> i & 1)) continue;
        write32(ARM_DMA_BASE + 0x100 * i, RESET);
        wait_until(ARM_DMA_BASE + 0x100 * i, RESET, 0);
    }
    DataSyncBarrier();
}

[[noreturn]] void start_go(const struct plan *p, char *kernel, uintptr_t tree, const struct note *note)
{
    const size_t n = (p->piece[KERNEL].size + 63) & ~(size_t)63;                // the room has space behind it
    uint32_t question[] = { PROPTAG_GET_DMA_CHANNELS, 4, 0, 0 };
    CBcmPropertyTags firmware;
    const uint32_t channels = firmware.GetTags(question, sizeof question) ? question[3] : 0;

    // From here on no other task gets a turn
    struct mark m;
    memset(&m, 0, sizeof m);
    memcpy(m.what, "NETBOOT", 8);
    memcpy(m.was.system, p->system, sizeof m.was.system);
    m.was.times = strcmp(mark.was.system, p->system) ? 1 : mark.was.times + 1;
    m.sum = sum(&m);
    memcpy((void *)MARK, &m, sizeof m);
    static_assert(NOTE_AT >= MARK + 64 && NOTE_AT + sizeof *note <= PIECE + 0x2000);
    memcpy((void *)NOTE_AT, note, sizeof *note);
    memcpy((void *)PIECE, leave_jump, (size_t)(leave_jump_end - leave_jump));
    CleanAndInvalidateDataCacheRange(PIECE, 0x2000);
    asm volatile("ic ialluis; dsb sy; isb");
    if (p->watchdog) watchdog.Start();
    else watchdog.Stop();
    asm volatile("msr DAIFSet, #0xf");
    silence(channels);
    leave(PIECE, kernel, n, p->linux_system ? (uintptr_t)kernel : (uintptr_t)SYSTEM_AT, tree);
}
