// A new system from another computer, over ssh and only with the key of update_key in flow.txt. In two steps, so that nobody has to take the card out:
//
//   try    starts it from the memory. Nothing gets written to the card: if it is no good, the old one comes back by itself, or with the power switch
//   keep   the one that runs has shown pictures for a minute: now it writes itself onto the card. "back" takes the one before it again
//
// Or a boot loader has fetched this system over the network (net-boot-pi), with its card in the memory. Then there is nothing here to change: whoever has
// sent it sends another one. Its watchdog is ours from then on
//
// Where things lie. Circle leaves the first 512 KB alone, but for a few words that the firmware has put there and a table at 0x70000 (Pi 4). The 16 MB
// behind them are for the system, which needs less than half of them: a copy of the new one waits in the other half until somebody wants to keep it.
#include "shell.h"
#include "../core/ssh.h"
#include <circle/bcm2835.h>
#include <circle/bcmpropertytags.h>
#include <circle/bcmwatchdog.h>
#include <circle/interrupt.h>
#include <circle/machineinfo.h>
#include <circle/memio.h>
#include <circle/memory.h>
#include <circle/sched/task.h>
#include <circle/synchronize.h>
#include <circle/sysconfig.h>
#if RASPPI >= 4
#include <circle/bcm2711.h>
#else
#include <circle/bcm2836.h>
#include <circle/usb/dwhci.h>
#endif
#include <string.h>

enum : uintptr_t { TABLE = 0xd8, PIECE = 0x60000, MARK = 0x61000, SYSTEM_AT = MEM_KERNEL_START, COPY = 0x780000, TREE = 0xf80000 };
enum { MOST = 8 << 20, LEAST = 64 << 10, SILENT = 30000, MINUTE = 60000, ALONE = 5 * MINUTE };                 // bytes; ms
static_assert(COPY + MOST <= TREE && TREE + (1 << 20) <= MEM_KERNEL_END);

#define NAME (RASPPI >= 4 ? "kernel8-rpi4" : "kernel8")
#define DIGIT(n) #n
#define BOARD(n) DIGIT(n)
enum { SIGN = sizeof "FLOW-KERNEL FOR BOARD " - 1 };
// By this we know a kernel of ours, for which board it is, and which version. It stands only here, and tools/update.sh looks for it as well.
// The second line: it feeds the watchdog. An older one does not know of it, and would be gone after 15 s
#define FEEDS "\nFEEDS THE WATCHDOG\n"
extern const char update_sign[];
__attribute__((used)) const char update_sign[] = "FLOW-KERNEL FOR BOARD " BOARD(RASPPI) " VERSION " VERSION FEEDS;

static struct mark { char what[8]; uint32_t size, zero; uint8_t sum[32]; } mark;  // from the old system for the new one
static bool tried, kept, busy;
static bool sent;                                              // by a computer in the network, to a boot loader that has started it
static bool feeds;                                             // the kernel that check() has seen last
static bool came;                                              // somebody with the key of update_key, since the start

extern "C" {
extern char leave_piece[], leave_jump[], leave_parked[], leave_piece_end[], _end[];
extern void (*__init_start)(void);
[[noreturn]] void leave(uintptr_t to, const void *from, size_t n, uintptr_t tree);
}

struct only_one { only_one(void) { busy = true; } ~only_one(void) { busy = false; } };

// ---- was this one started with "try"?

static const char *copy(void) { return (const char *)COPY; }

// It has to prove itself. The watchdog of the chip starts the Pi again, and with it the system on the card, if nobody feeds it for 15 s. It runs from before
// the way over until "keep". So it also gets a system that hangs in its first line, and nobody has to come to the Pi for that. Behind a boot loader it
// runs for ever: the loader gets the system once more
static CBcmWatchdog watchdog;

static void forget(void)                                       // what was left there. Memory can outlive a restart: next time nobody shall believe it
{
    enum { ALL = 64 };                                         // the loader's is a little longer than ours
    memset((void *)MARK, 0, ALL);
    CleanAndInvalidateDataCacheRange(MARK, ALL);
}

class Trial : public CTask
{
public:
    Trial(void) { SetName("trial"); }
    void Run(void) override
    {
        unsigned frames = 0;
        const char *wrong = NULL;
        const uint32_t since = now();
        for (uint32_t last = since; !wrong; let_others(1000)) {
            if (kept) return watchdog.Stop();
            const unsigned n = picture().frames;
            if (n != frames || cores_asked()) frames = n, last = now();            // "bench" draws no pictures for a while
            if (sent && frames) forget();                      // the loader looks there: did the system that it had started last ever arrive?
            if (now() - last > MINUTE) wrong = "it shows no pictures";
            else if (!sent && !came && now() - since > ALONE) wrong = "for 5 minutes nobody has come in with the key of update_key, so perhaps nobody can";
            else watchdog.Start();
        }
        say("update: %s. The Pi starts again, %s", wrong, sent ? "and gets its system from the network once more" : "with the system from the card");
        restart();
    }
};

void update_came(void) { came = true; }

void update_start(void)
{
    mark = *(const struct mark *)MARK;
    if (!memcmp(mark.what, "NETBOOT", 8)) {                    // as in src/arrived.h of net-boot-pi
        sent = true;
        watchdog.Start();
        new Trial;
        return say("update: a boot loader has got this system from the network, and gets it once more if it hangs");
    }
    forget();
    // The copy has to be the one that runs. What comes behind this piece has changed already: its variables
    const size_t fixed = (uintptr_t)&__init_start - SYSTEM_AT;
    tried = !memcmp(mark.what, "FLOWTRY", 8) && mark.size > fixed && mark.size <= MOST && (uintptr_t)_end <= COPY && !memcmp((const void *)SYSTEM_AT, copy(), fixed);
    if (!tried) return;
    watchdog.Start();
    new Trial;
    say("update: this system was started from the memory. The card has another one, until somebody says \"keep\"");
}

void update_state(bool *t, bool *k) { *t = tried, *k = kept; }

// ---- is this a kernel for us?

static const char *check(const char *image, size_t n, char (&version)[32])         // NULL: yes
{
    const char *wrong = "this is no kernel of this system";
    if (n < LEAST || n > MOST || memcmp(image, (const void *)SYSTEM_AT, 8)) return wrong;           // both boards begin with the same two instructions
    for (size_t i = 0; i + 90 < n; i++) {
        if (image[i] != 'F' || memcmp(image + i, update_sign, SIGN)) continue;
        if (image[i + SIGN] != update_sign[SIGN]) {
            wrong = "this kernel is for the other board";
            continue;
        }
        const char *from = image + i + SIGN + sizeof " VERSION" + 1;
        size_t k = 0;
        for (; k < sizeof version - 1 && from[k] > ' ' && from[k] < 127; k++) version[k] = from[k];
        version[k] = 0;
        feeds = !memcmp(from + k, FEEDS, sizeof FEEDS - 1);
        return NULL;
    }
    return wrong;
}

static char *room(void)                                        // for one kernel. Once: Circle never uses the memory of large blocks again
{
    static char *all;
    if (!all && CMemorySystem::Get()->GetHeapFreeSpace(HEAP_LOW) > 3 * MOST) {
        all = new char[MOST + 128 + 65536];
        if (all) all += 64 - (uintptr_t)all % 64;
    }
    return all;
}

static bool hex(const char *s, uint8_t to[32])
{
    for (int i = 0; i < 64; i++) {
        const char c = s[i] | 32;
        const int v = c >= '0' && c <= '9' && s[i] != c - 32 ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return false;
        to[i / 2] = (uint8_t)(to[i / 2] << 4 | v);
    }
    return !s[64];
}

// ---- the way over

static void wait_until(uintptr_t at, uint32_t bits, uint32_t value)                // of a register; 20 ms, then go on without it
{
    for (const uint64_t end = clock_us() + 20000; (read32(at) & bits) != value && clock_us() < end; ) { }
}

// Interrupts are off. What still writes into the memory by itself, or could call a core that does not expect it: as after the power switch
static void silence(uint32_t channels)
{
    CInterruptSystem::Get()->Destructor();
#if RASPPI <= 3
    write32(DWHCI_CORE_AHB_CFG, 0);                            // the USB controller
    wait_until(DWHCI_CORE_RESET, DWHCI_CORE_RESET_AHB_IDLE, DWHCI_CORE_RESET_AHB_IDLE);
    write32(DWHCI_CORE_RESET, DWHCI_CORE_RESET_SOFT_RESET);
    wait_until(DWHCI_CORE_RESET, DWHCI_CORE_RESET_SOFT_RESET, 0);
    for (int core = 0; core < CORES; core++) {
        write32(ARM_LOCAL_TIMER_INT_CONTROL0 + 4 * core, 0);
        write32(ARM_LOCAL_MAILBOX_INT_CONTROL0 + 4 * core, 0);
        write32(ARM_LOCAL_MAILBOX0_CLR0 + 0x10 * core, ~0u);
    }
#else
    enum : uintptr_t { MAC = ARM_BCM54213_BASE + 0x808, FROM_NET = ARM_BCM54213_BASE + 0x3044, TO_NET = ARM_BCM54213_BASE + 0x5044, BRIDGE = ARM_PCIE_HOST_BASE + 0x9210 };
    write32(MAC, read32(MAC) & ~3);                            // Ethernet: lib/bcm54213.cpp has the names of these. Nothing comes in, nothing goes out
    write32(FROM_NET, 0);
    write32(TO_NET, 0);
    if (!(read32(BRIDGE) & 3)) {                               // USB: the controller behind the PCIe bridge, then the bridge
        const uintptr_t usb = ARM_XHCI0_BASE + read8(ARM_XHCI0_BASE), command = usb, status = usb + 4;
        write32(command, read32(command) & ~1);                // runs
        wait_until(status, 1, 1);
        write32(command, read32(command) | 2);                 // reset
        wait_until(command, 2, 0);
        write32(BRIDGE, read32(BRIDGE) | 1);
        write32(BRIDGE, read32(BRIDGE) | 2);
    }
    write32(ARM_HW_RNG200_BASE, 0);                            // the random numbers. If they still run, Circle's start of them gives none
#endif
    enum : uint32_t { RESET = 1u << 31 };
    for (int i = 0; i < 11; i++) {                             // DMA: all channels that the firmware does not keep for itself
        if (!(channels >> i & 1)) continue;
        write32(ARM_DMA_BASE + 0x100 * i, RESET);
        wait_until(ARM_DMA_BASE + 0x100 * i, RESET, 0);
    }
    DataSyncBarrier();
}

static uintptr_t tree(void)                                    // of devices, from the firmware. Circle has a copy of it, and looks for it when it starts
{
#if RASPPI >= 4
    if (const CDeviceTreeBlob *t = CMachineInfo::Get()->GetDTB()) {
        static_assert(sizeof *t == sizeof(void *));            // it has no other member, and does not show that one
        const uint8_t *from = *(const uint8_t *const *)t;
        const size_t n = from ? (size_t)from[4] << 24 | from[5] << 16 | from[6] << 8 | from[7] : 0;
        if (n && n <= 1 << 20) {
            memcpy((void *)TREE, from, n);
            CleanAndInvalidateDataCacheRange(TREE, n);
            return TREE;
        }
    }
#endif
    return 0;
}

static void other_core(void) { leave(PIECE, NULL, 0, 0); }     // 1 to 3: they wait in that piece

[[noreturn]] static void go(Shell *s, const char *image, size_t n, const uint8_t sum[32])
{
    s->goodbye();
    remote_end();
    let_others(200);                                           // the log gets out
    uint32_t question[] = { PROPTAG_GET_DMA_CHANNELS, 4, 0, 0 };
    CBcmPropertyTags firmware;
    const uint32_t channels = firmware.GetTags(question, sizeof question) ? question[3] : 0;
    card_rest();
    hat_stop();

    // From here on no other task gets a turn
    memcpy((void *)COPY, image, n);
    memset((char *)COPY + n, 0, 64);
    CleanAndInvalidateDataCacheRange(COPY, n + 64);
    struct mark m = { "FLOWTRY", (uint32_t)n, 0, { } };
    memcpy(m.sum, sum, sizeof m.sum);
    memcpy((void *)MARK, &m, sizeof m);
    CleanAndInvalidateDataCacheRange(MARK, sizeof m);
    memcpy((void *)PIECE, leave_piece, (size_t)(leave_piece_end - leave_piece));
    CleanAndInvalidateDataCacheRange(PIECE, (size_t)(leave_piece_end - leave_piece));
    asm volatile("ic ialluis; dsb sy; isb");
    for (int core = 1; core < CORES; core++) write64(TABLE + 8 * core, 0);         // else they would begin again at once, in the old one
    CleanAndInvalidateDataCacheRange(TABLE, 8 * CORES);

    auto parked = (volatile uint32_t *)(PIECE + (leave_parked - leave_piece));
    const uint64_t since = clock_us();
    for (uint64_t next = since; ; ) {
        CleanAndInvalidateDataCacheRange((uintptr_t)parked, 4 * CORES);            // they write past the caches
        if (parked[1] && parked[2] && parked[3]) break;
        if (clock_us() < next) continue;
        if (next - since > 3000000) reboot();                  // a core hangs: then the old one from the card
        cores_leave(other_core);
        next += 10000;
    }
    if (feeds) watchdog.Start();
    else watchdog.Stop();                                      // this system may have been on trial itself
    leaves("a new system was sent");
    asm volatile("msr DAIFSet, #0xf");
    silence(channels);
    leave(PIECE + (uintptr_t)(leave_jump - leave_piece), (const void *)COPY, (n + 63) & ~(size_t)63, tree());
}

// ---- the commands

static bool may(Shell *s)
{
    if (card_came_along()) s->print("this system came over the network, with its card in the memory. The computer that has sent it can send another one: then \"reboot\"\n");
    else if (!s->updates()) s->print("this is only for somebody who comes with ssh and with the key of update_key in flow.txt\n");
    else if (busy) s->print("somebody else does this just now\n");
    else return true;
    return s->fail(), false;
}

void update_try(Shell *s, char **w)
{
    uint8_t wanted[32], sum[32];
    char version[32];
    if (!may(s)) return;
    only_one me;
    if (!hex(w[1], wanted)) return s->print("ssh ADDRESS try SHA256 < kernel8.img, or: tools/update.sh ADDRESS\n"), s->fail();
    if (!picture().frames || (uintptr_t)_end > COPY) return s->print("not possible: the picture does not run\n"), s->fail();
    char *image = room();
    if (!image) return s->print("there is not enough memory\n"), s->fail();
    size_t n = 0;
    const char *wrong = NULL;
    for (uint32_t last = now(); !wrong; ) {
        const int got = s->input(image + n, (int)(MOST + 1 - n));
        if (got < 0) break;
        if (got) n += (size_t)got, last = now();
        else if (now() - last > SILENT) wrong = "nothing comes any more";
        else let_others(1);
        if (n > MOST) wrong = "it is longer than 8 MB";
    }
    if (s->gone()) return say("update: the connection ended after %u bytes. Nothing has changed", (unsigned)n);
    if (!wrong) {
        ssh_sha256(sum, image, n);
        wrong = !n ? "nothing came along" : memcmp(sum, wanted, sizeof sum) ? "its SHA-256 is another one: something is missing, or was changed" : check(image, n, version);
    }
    if (wrong) {
        say("update: refused after %u bytes, %s", (unsigned)n, wrong);
        return s->print("%u bytes, refused: %s. Nothing has changed\n", (unsigned)n, wrong), s->fail();
    }
    say("update: %u bytes, version %s. It starts from the memory now", (unsigned)n, version);
    s->print("%u bytes, version %s. It starts now, and this connection ends. The card stays as it is: the power switch brings the old one back\n", (unsigned)n, version);
    s->print(feeds ? "It also comes back by itself if the new one hangs, or if nobody comes in with this key within 5 minutes\n"
                   : "This version is an older one, without the watchdog: if it hangs, only the power switch helps\n");
    go(s, image, n, sum);
}

void update_keep(Shell *s, char **)
{
    uint8_t sum[32];
    if (!may(s)) return;
    only_one me;
    if (kept) return s->print("the card has it already\n");
    if (!tried) return s->print("this system came from the card. \"keep\" is for one that was started with \"try\"\n"), s->fail();
    const struct drawn before = picture();
    if (!before.frames || now() - before.since < MINUTE) return s->print("not yet: first it has to show pictures for a minute\n"), s->fail();
    let_others(2000);
    if (picture().frames == before.frames) return s->print("no: there are no new pictures\n"), s->fail();
    ssh_sha256(sum, copy(), mark.size);
    const char *wrong = memcmp(sum, mark.sum, sizeof sum) ? "the copy in the memory has changed" : NULL;
    if (!wrong) wrong = card_settle(NAME);
    // The one before this one may be lost only once: the last "keep" may have come as far as this, and then said that something went wrong
    const bool there = !wrong && card_has(NAME, copy(), mark.size);
    if (!wrong && !there) wrong = card_new(NAME, copy(), mark.size);
    if (!wrong && !there) wrong = card_switch(NAME);
    if (wrong) return say("update: not on the card, %s", wrong), s->print("this did not work: %s\n", wrong), s->fail();
    kept = true;
    say("update: this system is on the card now, as " "%s.img. The one before it is %s.old", NAME, NAME);
    s->print("it is on the card now. The one before it stays there as %s.old: \"back\" takes that again\n", NAME);
}

void update_back(Shell *s, char **)
{
    char name[2][20], version[32];
    if (!may(s)) return;
    only_one me;
    if (tried && !kept) return s->print("the card still has the old one: \"reboot\" starts it\n"), s->fail();
    text(name[0], sizeof name[0], "%s.old", NAME);
    text(name[1], sizeof name[1], "%s.new", NAME);
    const char *wrong = card_settle(NAME);
    const size_t n = wrong ? 0 : card_file(name[0]);
    char *image = room();
    if (!wrong && !n) wrong = "there is none before this one";
    if (!wrong && (!image || n > MOST || !card_load(name[0], image, n))) wrong = "it cannot be read";
    if (!wrong) wrong = check(image, n, version);
    if (!wrong && !card_rename(name[0], name[1])) wrong = "the card does not answer";
    if (!wrong) wrong = card_switch(NAME);
    if (wrong) return s->print("this did not work: %s\n", wrong), s->fail();
    kept = false;                                              // whoever changes his mind once more can say "keep" again
    say("update: from the next start on it is version %s again", version);
    s->print("from the next start on it is version %s again: \"reboot\"\n", version);
}
