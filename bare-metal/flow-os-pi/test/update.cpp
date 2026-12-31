// A new system from another computer: src/pi/update.cpp and card.cpp on a normal computer, with Circle's FatFs and a small SD card in memory. What is refused,
// what the next system finds, and above all the card: the power goes off after each single sector that gets written. Whoever starts the Pi then, the firmware,
// is played by a reader of FAT32 that knows nothing of FatFs. Of Circle there is nothing but what stands here
// With -DALONG: the same for a system that a boot loader has got from the network (net-boot-pi)
//     update [SAMPLES [SEED]]     so many times the power goes off three times, one after the other, at moments by chance
#define _circle_bcmpropertytags_h
#define _circle_bcmwatchdog_h
#define _circle_device_h
#define _circle_devicenameservice_h
#define _circle_interrupt_h
#define _circle_machineinfo_h
#define _circle_memio_h
#define _circle_memory_h
#define _circle_spinlock_h
#define _circle_synchronize_h
#define _circle_timer_h
#define _circle_sched_task_h
#define _SDCard_emmc_h
#include <circle/memorymap.h>
#include <circle/types.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

static int failed;
static void check(bool right, const char *what) { printf("%s %s\n", right ? "ok" : "FAILED", what), fflush(stdout); failed |= !right; }
static uint64_t dice = 1;
static unsigned chance(unsigned n) { dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17; return (unsigned)(dice >> 20) % n; }

// ---- the parts of Circle

static uint64_t us = 1000000;                                  // the time
static jmp_buf power;                                          // where it goes on when the system has left
enum { ENDED, LEFT, RESTARTED };                               // how a command ends: normally; it went over to the new one; the Pi started again

class CSpinLock { public: void Acquire(void) { } void Release(void) { } };
class CTask { public: CTask(unsigned = 0) { } virtual ~CTask(void) { } virtual void Run(void) = 0; void SetName(const char *); };
static CTask *trial;                                           // the only task that update.cpp makes
void CTask::SetName(const char *name) { if (!strcmp(name, "trial")) trial = this; }
static uint64_t bites;                                         // when the watchdog starts the Pi again; 0: it does not run
class CBcmWatchdog { public: void Start(unsigned s = 15) { bites = us + s * 1000000ull; } void Stop(void) { bites = 0; } };
class CInterruptSystem { public: static CInterruptSystem *Get(void) { static CInterruptSystem it; return &it; } void Destructor(void) { } };
class CTimer { public: static CTimer *Get(void) { static CTimer it; return &it; } };
static size_t memory_left = 100 << 20;
#define HEAP_LOW 0
class CMemorySystem { public: static CMemorySystem *Get(void) { static CMemorySystem it; return &it; } size_t GetHeapFreeSpace(int) { return memory_left; } };
#define PROPTAG_GET_DMA_CHANNELS 0
class CBcmPropertyTags { public: bool GetTags(uint32_t *question, unsigned) { question[3] = 0x7f35; return true; } };
static uint8_t device_tree[100] = { 0xd0, 0x0d, 0xfe, 0xed, 0, 0, 0, 100, 1, 2, 3 };
class CDeviceTreeBlob { [[maybe_unused]] const uint8_t *at = device_tree; };
class CMachineInfo { public: static CMachineInfo *Get(void) { static CMachineInfo it; return &it; } const CDeviceTreeBlob *GetDTB(void) { static CDeviceTreeBlob it; return &it; } };
static uint32_t read32(uintptr_t) { return 0; }
[[maybe_unused]] static uint8_t read8(uintptr_t) { return 0; }
static void write32(uintptr_t, uint32_t) { }
static uint64_t table[CORES] = { 1, 1, 1, 1 };                 // where cores 1 to 3 begin, if the firmware's piece still held them
static void write64(uintptr_t at, uint64_t v) { table[(at - 0xd8) / 8] = v; }
static void CleanAndInvalidateDataCacheRange(uintptr_t, size_t) { }
static void DataSyncBarrier(void) { }
void leaves(const char *) { }
[[noreturn]] void reboot(void) { longjmp(power, RESTARTED); }

// With -DALONG this is a system that came over the network with its card in the memory (along.S), here the first MB of it. Without, card_along is NULL
#ifdef ALONG
enum { NET = 1, HAVE = 1 << 20 };
asm(".pushsection .bss\n .balign 4096\n .weak card_along, card_along_end\n card_along: .skip 0x100000\n card_along_end:\n .popsection\n");
#else
enum { NET = 0, HAVE = 0 };
#endif
class CDevice
{
public:
    virtual ~CDevice(void) { }
    virtual int Read(void *, size_t) = 0;
    virtual int Write(const void *, size_t) = 0;
    virtual u64 Seek(u64) = 0;
    virtual u64 GetSize(void) const = 0;
    virtual int IOCtl(unsigned long, void *) = 0;
};
static CDevice *device;                                        // what FatFs reads and writes instead of the card in the socket
static bool socket_there = true, socket_gone;                  // a card is in it; nobody reaches it any more
class CDeviceNameService
{
public:
    static CDeviceNameService *Get(void) { static CDeviceNameService it; return &it; }
    void AddDevice(const char *name, CDevice *d, bool block) { if (strcmp(name, "emmc1") || !block || (socket_there && !socket_gone)) puts("FAILED two cards with one name"), exit(1); device = d; }
    void RemoveDevice(const char *name, bool block) { socket_gone = !strcmp(name, "emmc1") && block; }
};

class CEMMCDevice
{
public:
    CEMMCDevice(CInterruptSystem *, CTimer *) { }
    bool Initialize(void) { return socket_there; }
    void *operator new(size_t) { static char it[8]; return it; }
};

// What update.cpp takes from leave.S and from the linker. These two addresses are inside of the kernel, which lies where it does on the Pi
asm(".pushsection .data\n .globl leave_piece, leave_jump, leave_parked, leave_piece_end\n leave_piece: .fill 64\n leave_jump: .fill 64\n leave_parked: .fill 16\n leave_piece_end:\n .popsection\n"
    ".globl pi_end, pi_changes\n .set pi_end, 0x700000\n .set pi_changes, 0x88000\n");
#define _end pi_end
#define __init_start pi_changes

#include "../src/pi/pi.h"
#define private public
#include "../src/pi/shell.h"
#include "../src/pi/card.cpp"
#undef private
#define volatile(...) ("")                                     // asm volatile("..."): instructions of the Arm
#include "../src/pi/update.cpp"
#undef volatile

// ---- the parts of our own kernel

static unsigned frames;                                        // the pictures. They stop when "still" is set
static uint32_t frames_since;
static bool still, says;
static void (*meanwhile)(void);                                // what other tasks do while this one waits
static int slow_core;                                          // it does not hear so many times
static bool errand;                                            // the picture stands still for a "bench"
bool cores_asked(void) { return errand; }
[[noreturn]] void restart(void) { longjmp(power, RESTARTED); }
static int goodbyes;

uint32_t now(void) { return (uint32_t)(us / 1000); }
uint32_t ago(uint32_t when) { return now() - when; }
uint64_t clock_us(void) { return us += 5; }
awake::awake(void) { }
awake::~awake(void) { }
struct drawn picture(void) { struct drawn d = { }; d.frames = frames, d.since = frames_since; return d; }
void remote_end(void) { goodbyes++; }
void hat_stop(void) { goodbyes++; }
void let_others(unsigned ms)
{
    us += ms * 1000ull + 10;
    if (!still) frames += ms / 16;
    if (meanwhile) {
        auto what = meanwhile;
        meanwhile = NULL, what(), meanwhile = what;
    }
}
void say(const char *fmt, ...)
{
    if (!says) return;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap), puts("");
    va_end(ap);
}

static jmp_buf core;
static const void *left_with;
static size_t left_size;
void cores_leave(void (*way)(void))
{
    if (slow_core && slow_core--) return;
    for (volatile int i = 1; i < CORES; i++) if (!setjmp(core)) way(); else ((uint32_t *)(PIECE + (uintptr_t)(leave_parked - leave_piece)))[i] = 1;
}
void leave(uintptr_t to, const void *from, size_t n, uintptr_t)
{
    if (to == PIECE) longjmp(core, 1);
    if (to != PIECE + (uintptr_t)(leave_jump - leave_piece)) puts("FAILED it leaves for a wrong place"), exit(1);
    left_with = from, left_size = n;
    longjmp(power, LEFT);
}

void Shell::Run(void) { }
static std::string answer;
void Shell::print(const char *fmt, ...)
{
    char s[1000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    answer += s;
    if (says) printf("> %s", s);
}

class Visitor : public Shell                                   // somebody with ssh
{
public:
    Visitor(void) : Shell("visitor") { }
    bool updates(void) override { return key; }
    bool gone(void) override { return hangs_up && at == brings.size(); }
    void goodbye(void) override { goodbyes++; }
    int input(char *to, int max) override
    {
        if (at == brings.size()) return silent ? 0 : -1;
        if (!(calls++ % 5)) return 0;                          // nothing just now
        const size_t some = least(least((uint32_t)max, (uint32_t)(brings.size() - at)), 1 + (calls * 7919) % 33000);
        memcpy(to, brings.data() + at, some), at += some;
        return (int)some;
    }
    void write(int, const char *, size_t) override { }
    int read(char *, int) override { return 0; }
    enum edit edit(char) override { return { }; }
    std::string brings;
    size_t at = 0;
    unsigned calls = 0;
    bool key = true, hangs_up = false, silent = false;
};

// ---- the SD card: an MBR, one partition with FAT32 and clusters of 1 KB, as tools/make-card.sh makes it

enum { SECTOR = 512, BEGINS = 8192, RESERVED = 32, CLUSTERS = 65600, PER = 2, FAT = (CLUSTERS + 2 + 127) / 128, DATA = BEGINS + RESERVED + 2 * FAT, SECTORS = DATA + CLUSTERS * PER };
static uint8_t *disk;                                          // most of it is never touched
struct written { uint32_t sector; uint8_t was[SECTOR], is[SECTOR]; };
static std::vector<struct written> journal;                    // sector by sector: so every moment can come back

static int bad_write, bad_read, commands, reads;               // the how manieth command goes wrong, 1 is the next; 0: none
static bool stays_bad;                                         // and all after it
static enum { NOTHING, HALF, ALL, OTHER } bad_way;             // what is on the card then. OTHER: something else, and the card says that all is well
static bool mutex;

static void put_sector(uint32_t s, const uint8_t *from)
{
    struct written w;
    w.sector = s;
    memcpy(w.was, disk + (size_t)s * SECTOR, SECTOR), memcpy(w.is, from, SECTOR), memcpy(disk + (size_t)s * SECTOR, from, SECTOR);
    journal.push_back(w);
}
static void back_to(size_t n) { for (; journal.size() > n; journal.pop_back()) memcpy(disk + (size_t)journal.back().sector * SECTOR, journal.back().was, SECTOR); }

static bool goes_wrong(int *left) { if (!*left) return false; if (--*left) return false; if (stays_bad) *left = 1; return true; }
extern "C" DSTATUS disk_status(BYTE drive) { return drive ? STA_NOINIT : 0; }
extern "C" DSTATUS disk_initialize(BYTE drive) { return drive ? STA_NOINIT : 0; }
extern "C" DRESULT disk_ioctl(BYTE, BYTE, void *) { return RES_OK; }
extern "C" DRESULT disk_read(BYTE, BYTE *to, LBA_t s, UINT n)
{
    reads++;
    if (!mutex) puts("FAILED the card gets read, and nobody has taken the lock"), exit(1);
    if (device) return device->Seek((u64)s * SECTOR) == (u64)s * SECTOR && device->Read(to, n * SECTOR) == (int)(n * SECTOR) ? RES_OK : RES_ERROR;
    if (s >= SECTORS || n > SECTORS - s || goes_wrong(&bad_read)) return RES_ERROR;
    return memcpy(to, disk + (size_t)s * SECTOR, (size_t)n * SECTOR), RES_OK;
}
extern "C" DRESULT disk_write(BYTE, const BYTE *from, LBA_t s, UINT n)
{
    commands++;
    if (!mutex) puts("FAILED the card gets written, and nobody has taken the lock"), exit(1);
    if (device) return device->Seek((u64)s * SECTOR) == (u64)s * SECTOR && device->Write(from, n * SECTOR) == (int)(n * SECTOR) ? RES_OK : RES_ERROR;
    if (s >= SECTORS || n > SECTORS - s) puts("FAILED something gets written beyond the end of the card"), exit(1);
    const bool wrong = goes_wrong(&bad_write);
    const UINT so_many = !wrong || bad_way >= ALL ? n : bad_way == HALF ? n / 2 : 0;
    for (UINT i = 0; i < so_many; i++) {
        uint8_t b[SECTOR];
        memcpy(b, from + i * SECTOR, SECTOR);
        if (wrong && bad_way == OTHER) b[chance(SECTOR)] ^= 4;
        put_sector(s + i, b);
    }
    return wrong && bad_way != OTHER ? RES_ERROR : RES_OK;
}
extern "C" int ff_mutex_create(int) { return 1; }
extern "C" void ff_mutex_delete(int) { }
extern "C" int ff_mutex_take(int) { if (mutex) puts("FAILED the lock of the card is taken twice: on the Pi that is the end"), exit(1); return mutex = true; }
static void (*between)(void);                                  // Circle's mutex lets another task go on when somebody gives it back
static int turns, turn_every = 1;
extern "C" void ff_mutex_give(int)
{
    static bool here;
    mutex = false;
    if (!between || here || ++turns % turn_every) return;
    here = true, between(), here = false;
}
extern "C" void *ff_memalloc(UINT n) { return malloc(n); }
extern "C" void ff_memfree(void *p) { free(p); }
extern "C" DWORD get_fattime(void) { return 0x5d9c4800; }

static void p16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void p32(uint8_t *p, uint32_t v) { p16(p, v & 0xffff), p16(p + 2, v >> 16); }
static unsigned g16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t g32(const uint8_t *p) { return g16(p) | (uint32_t)g16(p + 2) << 16; }
static uint8_t *fat(uint32_t cluster, int copy_ = 0) { return disk + (size_t)(BEGINS + RESERVED + copy_ * FAT) * SECTOR + 4 * (size_t)cluster; }
static uint8_t *cluster(uint32_t c) { return disk + ((size_t)DATA + (size_t)(c - 2) * PER) * SECTOR; }

static void empty_card(void)
{
    if (disk) munmap(disk, (size_t)SECTORS * SECTOR);
    disk = (uint8_t *)mmap(NULL, (size_t)SECTORS * SECTOR, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    uint8_t *b = disk + BEGINS * SECTOR, *i = b + SECTOR;
    disk[446 + 4] = 12, p32(disk + 446 + 8, BEGINS), p32(disk + 446 + 12, SECTORS - BEGINS), p16(disk + 510, 0xaa55);
    memcpy(b, "\xeb\x58\x90MTOO4043", 11);
    p16(b + 11, SECTOR), b[13] = PER, p16(b + 14, RESERVED), b[16] = 2, b[21] = 0xf8, p32(b + 32, SECTORS - BEGINS), p32(b + 36, FAT), p32(b + 44, 2), p16(b + 48, 1);
    memcpy(b + 82, "FAT32   ", 8), p16(b + 510, 0xaa55);
    p32(i, 0x41615252), p32(i + 484, 0x61417272), p32(i + 488, CLUSTERS - 1), p32(i + 492, 2), p32(i + 508, 0xaa550000);
    for (int c = 0; c < 2; c++) p32(fat(0, c), 0x0ffffff8), p32(fat(1, c), 0x0fffffff), p32(fat(2, c), 0x0fffffff);
    journal.clear();
}

// The firmware's eyes. Nothing here may believe what it reads
struct found { bool there; uint32_t first, size; };
template <class What> static void folder(What what)            // what(name, found) of each name, until it says false
{
    char is[256] = "", part[14];
    uint32_t c = 2;
    for (int so_far = 0; c >= 2 && c < CLUSTERS + 2 && so_far < 100; so_far++, c = g32(fat(c)) & 0xfffffff)
        for (const uint8_t *e = cluster(c); e < cluster(c) + PER * SECTOR; e += 32) {
            if (!*e) return;
            if (*e == 0xe5) { *is = 0; continue; }
            if (e[11] == 15) {                                 // a long name comes in pieces of 13, the last one first
                static const uint8_t at[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                for (int i = 0; i < 13; i++) part[i] = (char)(e[at[i]] == 0xff ? 0 : e[at[i]]);
                part[13] = 0;
                if (e[0] & 0x40) *is = 0;
                memmove(is + strlen(part), is, strlen(is) + 1), memcpy(is, part, strlen(part));
                continue;
            }
            if (!*is) {
                int n = 0;
                for (int i = 0; i < 11; i++) {
                    if (i == 8 && e[8] != ' ') is[n++] = '.';
                    if (e[i] != ' ') is[n++] = (char)(e[i] >= 'A' && e[i] <= 'Z' ? e[i] | 32 : e[i]);
                }
                is[n] = 0;
            }
            if (!what((const char *)is, (struct found) { true, g16(e + 20) << 16 | g16(e + 26), g32(e + 28) })) return;
            *is = 0;
        }
}
static struct found look_for(const char *name)
{
    struct found f = { };
    folder([&](const char *is, struct found it) { return strcasecmp(is, name) || (f = it, false); });
    return f;
}
static bool holds(const struct found &f, const std::string &what)                 // the file is this, from the first byte to the last
{
    if (!f.there || f.size != what.size()) return false;
    uint32_t c = f.first;
    for (size_t at = 0; at < what.size(); at += PER * SECTOR, c = g32(fat(c)) & 0xfffffff) {
        if (c < 2 || c >= CLUSTERS + 2) return false;
        const size_t n = what.size() - at < PER * SECTOR ? what.size() - at : PER * SECTOR;
        if (memcmp(cluster(c), what.data() + at, n)) return false;
    }
    return !what.size() || c >= 0xffffff8;                     // and the chain ends there
}
static bool holds(const char *name, const std::string &what) { return holds(look_for(name), what); }

static unsigned free_clusters(void) { unsigned n = 0; for (uint32_t c = 2; c < CLUSTERS + 2; c++) n += !(g32(fat(c)) & 0xfffffff); return n; }

// ---- the systems

#define OTHER_BOARD (RASPPI >= 4 ? '3' : '4')
enum { FIRST, SECOND, THIRD, FOURTH, SYSTEMS };
static std::string systems[SYSTEMS];                           // each with another length
static const std::string img = std::string(NAME) + ".img", old_ = std::string(NAME) + ".old", new_ = std::string(NAME) + ".new";

static std::string make_system(const char *version, size_t n, char board = '0' + RASPPI)
{
    std::string s(n, 0);
    for (char &c : s) c = (char)chance(256);
    memcpy(&s[0], "\x1f\x20\x03\xd5\x00\x01\x02\x03", 8);
    const std::string sign = std::string("FLOW-KERNEL FOR BOARD ") + board + " VERSION " + version + FEEDS;
    s.replace(n - 3000 - chance(2000), sign.size() + 1, sign.c_str(), sign.size() + 1);
    return s;
}

static void runs(const std::string &s)                         // it lies where kernels do, and has changed its variables already
{
    memcpy((void *)SYSTEM_AT, s.data(), s.size());
    memset((void *)0x88000, 0x55, 1000);                       // pi_changes
}

static bool start(const std::string *s)                        // the Pi starts. s: this one, from the memory; NULL: the one on the card
{
    memset(&files, 0, sizeof files);
    f_unmount("SD:");                                          // FatFs forgets the card of the Pi before
    delete trial, trial = NULL;
    if (device) delete[] static_cast<Along *>(device)->rest;   // on the Pi it stays for ever
    delete device, device = NULL, socket_gone = false, sent = false, delete[] loader, loader = NULL;
    mark = { }, tried = kept = came = busy = works = mutex = still = false, bad_write = bad_read = 0, stays_bad = false, meanwhile = NULL, slow_core = 0;
    frames = 1, frames_since = now();
    if (!s) {
        const struct found f = look_for(img.c_str());
        for (const std::string &one : systems) if (holds(f, one)) s = &one;
        if (!s) return false;
        memset((void *)MARK, 0, 64);
    }
    runs(*s);
    update_start();
    return card_start();
}

static int run(void (*what)(Shell *, char **), Visitor *v, const char *word = "")      // ENDED, LEFT or RESTARTED
{
    char *words[] = { (char *)"", (char *)word, NULL };
    answer.clear(), v->failed = 0;
    if (const int how = setjmp(power)) return how;
    return what(v, words), ENDED;
}

static std::string sum_of(const std::string &s)
{
    uint8_t sum[32];
    char hex_[65];
    ssh_sha256(sum, s.data(), s.size());
    for (int i = 0; i < 32; i++) snprintf(hex_ + 2 * i, 3, "%02x", sum[i]);
    return hex_;
}

static bool try_it(const std::string &s)                       // and it runs, as leave.S makes it
{
    Visitor v;
    v.brings = s;
    const size_t so_far = journal.size();
    if (run(update_try, &v, sum_of(s).c_str()) != LEFT || journal.size() != so_far) return false;
    return left_with == (void *)COPY && left_size == (s.size() + 63 & ~(size_t)63) && !memcmp((void *)COPY, s.data(), s.size()) && start(&s) && tried;
}

static bool keep(void)                                         // a minute later
{
    Visitor v;
    us += 61000000, frames += 1000;
    return run(update_keep, &v) == ENDED && !v.failed && kept;
}
static bool back(void)
{
    Visitor v;
    return run(update_back, &v) == ENDED && !v.failed;
}

// ---- what is on the card

static std::string flow_txt = "wifi_name = somebody\r\n", ears;

static int system_in(const char *name)                         // which one; -1: none, or not all of it
{
    const struct found f = look_for(name);
    for (int i = 0; i < SYSTEMS; i++) if (f.size && holds(f, systems[i])) return i;
    return -1;
}
static bool others_are_well(void) { return holds("flow.txt", flow_txt) && holds("ears.bin", ears); }

static std::string damaged;
static const char *in_order(unsigned *lost)                    // the whole card. NULL: yes; lost: clusters that nobody has
{
    static uint8_t has[CLUSTERS + 2];
    memset(has, 0, sizeof has);
    const char *wrong = NULL;
    uint32_t c = 2;
    for (int i = 0; c < CLUSTERS + 2 && i < 100; i++, c = g32(fat(c)) & 0xfffffff) has[c] = 1;
    folder([&](const char *name, struct found f) {
        uint32_t k = f.first;
        damaged = name;
        for (size_t at = 0; at < f.size; at += PER * SECTOR, k = g32(fat(k)) & 0xfffffff) {
            if (k < 2 || k >= CLUSTERS + 2) return wrong = "a file ends too early", false;
            if (has[k]++) return wrong = "two files have the same place", false;
        }
        if (f.size ? k < 0xffffff8 : k != 0) wrong = "a file is longer than its name says";
        return !wrong;
    });
    *lost = 0;
    for (c = 2; c < CLUSTERS + 2; c++) *lost += !has[c] && g32(fat(c)) & 0xfffffff;
    return wrong;
}

static bool write_file(const char *name, const std::string &s)
{
    FIL f;
    UINT n;
    const std::string path = std::string("SD:/") + name;
    return !f_open(&f, path.c_str(), FA_WRITE | FA_CREATE_ALWAYS) && !f_write(&f, s.data(), (UINT)s.size(), &n) && n == s.size() && !f_close(&f);
}

// before: so many other names stand in the folder before ours. A sector has room for 16 entries, a cluster for 32, and a long name needs two or three
static bool new_card(int before, bool with_old)
{
    empty_card();
    f_unmount("SD:"), mutex = false;
    bool ok = !f_mount(&files, "SD:", 1);
    for (int i = 0; ok && i < before; i++) {
        char name[20];
        snprintf(name, sizeof name, "FILE%d.TXT", i);
        ok = write_file(name, i % 3 ? name : "");
    }
    ok = ok && write_file("flow.txt", flow_txt) && write_file("ears.bin", ears) && write_file(img.c_str(), systems[FIRST]) && (!with_old || write_file(old_.c_str(), systems[FOURTH]));
    journal.clear();
    return ok && system_in(img.c_str()) == FIRST;
}

// ---- the power goes off

static std::string trouble;
static bool bad(const char *fmt, ...)
{
    char s[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    if (trouble.empty()) trouble = s;
    return false;
}
static unsigned moments;

// The Pi starts from the card as it is now, does this, and must get to its end. Then the same with the power off after each sector of it: there is always a
// whole system under the name that the firmware starts. which: this one gets kept; -1: "back"
static bool from_here(int which, const char *story, bool every_moment = true)
{
    const size_t begins = journal.size();
    if (!start(NULL)) return bad("%s: the Pi does not start", story);
    const int was = system_in(img.c_str()), older = system_in(old_.c_str()), newer = system_in(new_.c_str());
    const auto another = [](const std::string &name) { return look_for(name.c_str()).first != look_for(img.c_str()).first; };          // two names, one file
    const int way_back = older >= 0 && another(old_) ? older : newer >= 0 && another(new_) ? newer : -1;
    const int stays = which == was ? way_back : was;           // the same one again: that must not cost the one before it
    int will = which;
    if (which >= 0) {
        if (!try_it(systems[which])) return bad("%s: \"try\" does not work: %s", story, answer.c_str());
        if (!keep()) return bad("%s: \"keep\" does not work: %s", story, answer.c_str());
    } else {
        will = way_back;
        if (back() != (will >= 0)) return bad("%s: \"back\" from %d (old: %d, new: %d): %s", story, was, older, newer, answer.c_str());
    }
    if (will >= 0) {
        unsigned lost;
        const int now_ = system_in(img.c_str()), before = system_in(old_.c_str());
        if (now_ != will || before != stays || look_for(new_.c_str()).there) return bad("%s: at the end the card has %d and %d instead of %d and %d", story, now_, before, will, stays);
        if (const char *what = in_order(&lost)) return bad("%s: at the end %s (%s)", story, what, damaged.c_str());
        // A power cut leaves some of these behind. Without one there are none
        if (!begins && (lost || memcmp(fat(0), fat(0, 1), FAT * SECTOR))) return bad("%s: at the end %u clusters belong to nobody, or the two tables are not the same", story, lost);
    }
    if (!others_are_well()) return bad("%s: another file is damaged", story);
    if (every_moment)
        for (size_t n = journal.size(); n-- > begins; moments++) {
            back_to(n);
            const int is = system_in(img.c_str());
            if (is < 0 || (is != was && is != will)) return bad("%s, and the power goes off after %zu more sectors: no whole system is there", story, n - begins);
            if (!others_are_well()) return bad("%s, and the power goes off after %zu more sectors: another file is damaged", story, n - begins);
        }
    return true;
}

static bool twice(int first, int before, bool with_old)        // the power goes off in the middle of the first, at each moment, and then a second one, at each moment
{
    char story[100];
    if (!new_card(before, with_old) || !from_here(first, "the first time", false)) return bad("the first time, %d names before", before);
    for (size_t n = journal.size() + 1; n-- > 0; ) {
        back_to(n);
        const int is = system_in(img.c_str());
        if (is != FIRST && is != (first < 0 ? (int)FOURTH : first)) return bad("no whole system after %zu sectors", n);
        for (int second : { (int)THIRD, -1 }) {
            snprintf(story, sizeof story, "\"%s\" with the power off after %zu sectors, then \"%s\"", first < 0 ? "back" : "keep", n, second < 0 ? "back" : "keep");
            if (!from_here(second, story)) return false;
            back_to(n);
        }
    }
    return true;
}
static bool by_chance(int samples)                             // three times, one after the other
{
    for (int i = 0; i < samples; i++) {
        if (!(i % 50) && !new_card((int)chance(33), chance(2))) return bad("no card");
        back_to(0);
        std::string story;
        for (int k = 0; k < 3; k++) {
            const int which = (int)chance(5) - 1;
            const size_t begins = journal.size();
            story += which < 0 ? "back" : "keep", story += which < 0 ? "" : std::to_string(which);
            if (!from_here(which, story.c_str(), false)) return false;
            const size_t left = journal.size() - begins, end = left > 60 && chance(2) ? left - chance(40) : chance((unsigned)left + 1);       // most happens at the end
            back_to(begins + end);
            story += " cut after " + std::to_string(end) + ", ";
            if (system_in(img.c_str()) < 0 || !others_are_well()) return bad("%s: no whole system, or another file is damaged", story.c_str());
        }
        if (!from_here((int)chance(5) - 1, story.c_str(), !(i % 10))) return false;
    }
    return true;
}

// ---- the card does not do what it should

static bool each_wrong(int which, const char *what, int *left, int *count, int way, bool stays)       // one after the other goes wrong, until there are no more
{
    for (int k = 1; ; k++) {
        back_to(0);
        if (!start(NULL) || (which >= 0 && !try_it(systems[which]))) return bad("%s %d: no start", what, k);
        const int will = which < 0 ? (int)FOURTH : which;
        *count = 0, *left = k, bad_way = (decltype(bad_way))way, stays_bad = stays;
        const bool well = which < 0 ? back() : keep();
        const bool all = *count < k;                           // it had no more of them
        const std::string said = answer;
        const int is = system_in(img.c_str());
        *left = 0, stays_bad = false;
        moments++;
        if (is != FIRST && is != will) return bad("%s %d: no whole system", what, k);
        if (well && is != will) return bad("%s %d: it says that it worked, and it did not", what, k);
        if (!others_are_well()) return bad("%s %d: another file is damaged", what, k);
        if (all) return well || bad("%s %d: nothing went wrong, and still: %s", what, k, said.c_str());
        // Again, at once. Then after a new start
        if (!well && !stays && !(which < 0 ? back() : keep()) && !(which < 0 && is == will)) return bad("%s %d: \"%s\", and the next time \"%s\"", what, k, said.c_str(), answer.c_str());
        if (!well && !stays && which >= 0 && system_in(old_.c_str()) != FIRST) return bad("%s %d: \"%s\", and after the next \"keep\" the one before is gone", what, k, said.c_str());
        if (!start(NULL) || !try_it(systems[THIRD]) || !keep() || system_in(img.c_str()) != THIRD) return bad("%s %d: the next one does not get onto the card: %s", what, k, answer.c_str());
    }
}

static bool goes_wrong_somewhere(int which)
{
    static const char *ways[] = { "a write that is refused", "a write that ends in the middle", "a write that is done, and called wrong" };
    if (!new_card(5, true)) return bad("no card");
    for (int way = NOTHING; way <= ALL; way++)
        for (int stays = 0; stays < 2; stays++) if (!each_wrong(which, ways[way], &bad_write, &commands, way, stays)) return false;
    for (int stays = 0; stays < 2; stays++) if (!each_wrong(which, "a read", &bad_read, &reads, 0, stays)) return false;
    return true;
}

static bool lies(void)                                         // the card says "well", and has written something else into the new system
{
    int seen = 0;
    if (!new_card(5, true)) return bad("no card");
    for (int k = 1; k < 200; k++) {
        back_to(0);
        if (!start(NULL) || !try_it(systems[SECOND])) return bad("no start");
        const size_t begins = journal.size();
        bad_write = k, bad_way = OTHER;
        // Which sector was it? Only those of the file itself are meant: a card that spoils its own tables cannot be helped
        const bool well = keep();
        const bool was_data = !bad_write && [&] {
            for (size_t i = begins; i < journal.size(); i++) if (memcmp(journal[i].is, journal[i].was, SECTOR) && journal[i].sector >= DATA) {
                const size_t at = systems[SECOND].find(std::string((const char *)journal[i].is, 100));
                if (at != std::string::npos && at + SECTOR <= systems[SECOND].size() && memcmp(journal[i].is, systems[SECOND].data() + at, SECTOR)) return true;
            }
            return false;
        }();
        const bool all = bad_write;
        bad_write = 0;
        if (all) break;
        if (!was_data) continue;
        seen++;
        if (well || system_in(img.c_str()) != FIRST) return bad("a wrong bit in the new system, and nobody saw it");
        if (look_for(new_.c_str()).there) return bad("a wrong bit in the new system, and it is still on the card: \"back\" would take it for a whole one");
        if (!keep() || system_in(img.c_str()) != SECOND) return bad("after a wrong bit the next \"keep\" does not work: %s", answer.c_str());
    }
    return seen || bad("no bit was turned around");
}

static bool full(void)                                         // so many clusters are free, from none to one too few
{
    const unsigned needs = (unsigned)(systems[SECOND].size() + PER * SECTOR - 1) / (PER * SECTOR);
    for (unsigned room_ : { 0u, 1u, 7u, needs - 1, needs }) {
        if (!new_card(5, true)) return bad("no card");
        uint32_t last = 0, first = 0;                          // one file takes all the rest
        unsigned left = free_clusters() - room_, size = left * PER * SECTOR;
        for (uint32_t c = 2; c < CLUSTERS + 2 && left; c++) {
            if (g32(fat(c)) & 0xfffffff) continue;
            for (int i = 0; i < 2 && last; i++) p32(fat(last, i), c);
            if (!last) first = c;
            last = c, left--;
        }
        for (int i = 0; i < 2; i++) p32(fat(last, i), 0xfffffff);
        uint8_t *fs = disk + (BEGINS + 1) * SECTOR;
        p32(fs + 488, room_), p32(fs + 492, last);
        f_unmount("SD:"), mutex = false;
        if (f_mount(&files, "SD:", 1) || !write_file("film.bin", "")) return bad("no card");
        for (uint8_t *e = cluster(2); e < cluster(2) + PER * SECTOR; e += 32) if (!memcmp(e, "FILM    BIN", 11)) p16(e + 20, first >> 16), p16(e + 26, first & 0xffff), p32(e + 28, size);
        journal.clear();
        if (!look_for("film.bin").size || free_clusters() != room_) return bad("this test does not make a full card");
        if (!start(NULL) || !try_it(systems[SECOND])) return bad("no start from a full card");
        const bool well = keep();
        const std::string said = answer;
        if (well != (room_ >= needs)) return bad("%u free clusters, %u needed: %s", room_, needs, answer.c_str());
        for (size_t n = journal.size() + 1; !well && n-- > 0; moments++) {
            unsigned lost = 0;
            const char *wrong = n == journal.size() ? in_order(&lost) : NULL;
            if (wrong || lost) return bad("a full card: %s, %u clusters belong to nobody", wrong, lost);
            back_to(n);
            if (system_in(img.c_str()) != FIRST || system_in(old_.c_str()) != FOURTH) return bad("a full card: after %zu sectors a system is gone", n);
        }
        if (well) continue;
        back_to(0);
        if (keep()) return bad("a full card, and it says that it worked");
        if (system_in(img.c_str()) != FIRST || system_in(old_.c_str()) != FOURTH) return bad("a full card: a system is gone");
        if (f_unlink("SD:/film.bin") || !keep() || system_in(img.c_str()) != SECOND || system_in(old_.c_str()) != FIRST) return bad("there is room again, and still: %s", answer.c_str());
    }
    return true;
}

// Somebody records meanwhile: a file that grows between two pieces of ours, and others come and go
static FIL recording;
static int notes;
static void records(void)
{
    static const std::string some(700, 'r');
    UINT n;
    if (!recording.obj.fs && f_open(&recording, "SD:/hello.wav", FA_WRITE | FA_CREATE_ALWAYS)) puts("FAILED no recording"), exit(1);
    if (f_write(&recording, some.data(), (UINT)some.size(), &n) || n != some.size()) puts("FAILED the recording breaks off"), exit(1);
    if (!(++notes % 3) && !write_file("note.txt", some.substr(0, 1 + chance(600)))) puts("FAILED no note"), exit(1);
}
static bool others_write(int every)                            // 0: while the new system gets written. Else after so many steps of FatFs, also of those that turn the names over
{
    if (!new_card(5, true) || !start(NULL) || !try_it(systems[SECOND])) return bad("no start");
    memset(&recording, 0, sizeof recording), notes = 0;
    if (every) records(), between = records, turn_every = every;
    else meanwhile = records;
    const bool well = keep();
    meanwhile = between = NULL;
    const unsigned size = (unsigned)f_size(&recording);
    if (!well) return bad("while somebody records: %s", answer.c_str());
    if (f_close(&recording)) return bad("the recording does not end");
    unsigned lost;
    if (const char *wrong = in_order(&lost)) return bad("while somebody records: %s", wrong);
    if (lost || (!every && notes < 5) || notes < 1 || memcmp(fat(0), fat(0, 1), FAT * SECTOR) || !holds("hello.wav", std::string(size, 'r')) || system_in(img.c_str()) != SECOND || system_in(old_.c_str()) != FIRST) return bad("while somebody records: a file is damaged");
    for (size_t n = journal.size(); n-- > 0; moments++) {
        back_to(n);
        if (system_in(img.c_str()) < 0 || !others_are_well()) return bad("while somebody records, %zu sectors: no whole system", n);
    }
    return true;
}

// ---- what gets in, and what does not

static bool refused(Visitor *v, const char *word, const char *why)                 // and nothing has changed
{
    static uint8_t was[64];
    memcpy(was, (void *)MARK, sizeof was);
    ((char *)COPY)[5] ^= 1;
    const std::string copy_((char *)COPY, 100);
    const size_t so_far = journal.size();
    const int how = run(update_try, v, word);
    if (how != ENDED || !v->failed || busy || !strstr(answer.c_str(), why)) return bad("\"%s\" expected, and it says: %s", why, how == ENDED ? answer.c_str() : "it starts");
    return (!memcmp(was, (void *)MARK, sizeof was) && !memcmp(copy_.data(), (void *)COPY, copy_.size()) && journal.size() == so_far) || bad("%s: something has changed", why);
}
static bool refused(const std::string &s, const std::string &word, const char *why)
{
    Visitor v;
    v.brings = s;
    return refused(&v, word.c_str(), why);
}

static void who_gets_in(void)
{
    const std::string &good = systems[SECOND], sum = sum_of(good);
    bool ok = new_card(3, true) && start(NULL) && !tried;
    check(ok, "a card with a system on it starts, and does not think that it was tried");
    check(refused(good.substr(0, good.size() - 1), sum, "its SHA-256") && refused(good.substr(0, 50000), sum, "its SHA-256"), "a file that is cut");
    std::string other = good;
    other[40000] ^= 1;
    std::string last = sum;
    last[63] = last[63] == '0' ? '1' : '0';
    check(refused(other, sum, "its SHA-256") && refused(good, last, "its SHA-256"), "one wrong bit in the file, or in its checksum");
    check(refused(good, "", "ssh ADDRESS try") && refused(good, sum.substr(1), "ssh ADDRESS try") && refused(good, sum + "0", "ssh ADDRESS try") && refused(good, "g" + sum.substr(1), "ssh ADDRESS try"), "no checksum, one too short or too long, and one with a wrong letter");
    std::string large = make_system("large", MOST + 1), most = make_system("most", MOST);
    check(refused(large, sum_of(large), "longer than 8 MB") && refused(std::string((9 << 20) + 5, 'x'), sum, "longer than 8 MB"), "one byte too long, and much too long");
    check(refused("", sum_of(""), "nothing came along"), "nothing at all");
    std::string noise(200000, 0), begins = noise, small = make_system("small", LEAST);
    for (char &c : noise) c = (char)chance(256);
    begins.replace(0, 8, good, 0, 8);
    check(refused(noise, sum_of(noise), "no kernel of this system") && refused(begins, sum_of(begins), "no kernel of this system")
          && refused(small.substr(0, LEAST - 1), sum_of(small.substr(0, LEAST - 1)), "no kernel of this system"), "no kernel: noise, one without our sign, and one that is too short");
    const std::string strange = make_system("other", 90000, OTHER_BOARD);
    check(refused(strange, sum_of(strange), "for the other board"), "the kernel of the other board");
    Visitor v;
    v.brings = good, v.key = false;
    ok = refused(&v, sum.c_str(), "only for somebody") && !v.at;
    ok &= run(update_keep, &v) == ENDED && v.failed && strstr(answer.c_str(), "only for somebody") && run(update_back, &v) == ENDED && v.failed && strstr(answer.c_str(), "only for somebody");
    check(ok && journal.empty(), "without the key of update_key nothing works, and nothing gets read");
    Visitor w;
    w.brings = good.substr(0, 30000), w.silent = true;
    const uint32_t since = now();
    ok = refused(&w, sum.c_str(), "nothing comes any more") && ago(since) >= SILENT && ago(since) < SILENT + 5000;
    Visitor x;
    x.brings = good.substr(0, 30000), x.hangs_up = true;
    ok &= run(update_try, &x, sum.c_str()) == ENDED && !busy;
    check(ok, "somebody who says nothing for 30 s, or hangs up");
    still = true, frames = 0;
    ok = refused(good, sum, "the picture does not run");
    still = false, frames = 1, memory_left = 20 << 20;
    memory_left = 100 << 20;
    check(ok, "without a picture nobody could see whether the new one works");

    ok = try_it(good);
    check(ok && table[0] == 1 && !table[1] && !table[2] && !table[3] && goodbyes >= 3 && mutex == false, "after all that the right one starts: all of it lies in the memory, and nothing was written to the card");
    ok = try_it(small) && start(NULL);
    Visitor u;
    u.brings = most;
    ok &= run(update_try, &u, sum_of(most).c_str()) == LEFT && left_size == MOST && !memcmp((void *)COPY, most.data(), MOST) && start(NULL);
    check(ok && journal.empty(), "the shortest, and the longest that fits");

    ok = try_it(good) && start(&good);
    check(ok && !tried, "a second start does not believe in the first one's mark");
    ok = start(NULL) && try_it(good);
    struct mark left = { "FLOWTRY", (uint32_t)good.size(), 0, { } };
    memcpy((void *)MARK, &left, sizeof left);                  // the memory has outlived the power switch, and the card has another one
    mark = { }, tried = false, runs(systems[FIRST]), update_start();
    ok &= !tried;
    left.size = MOST + 1, memcpy((void *)MARK, &left, sizeof left), runs(good), update_start();
    check(ok && !tried, "nor one that is not the one in the memory");

    ok = start(NULL);
    Visitor y;
    y.brings = good, slow_core = 5;
    ok &= run(update_try, &y, sum.c_str()) == LEFT && start(NULL);
    Visitor z;
    z.brings = good, slow_core = 1 << 30;
    ok &= run(update_try, &z, sum.c_str()) == RESTARTED && start(NULL) && journal.empty();
    check(ok, "a core that comes late is waited for; if it never comes, the old one starts from the card");
}

// ---- the watchdog, while a new system is on trial

static uint64_t until;                                         // the Pi goes on for so long, and then the test looks at it
static void (*then)(void);
static void looks(void)
{
    if (bites && us > bites) puts("FAILED the watchdog bites a system that is well"), exit(1);
    if (us > until) then();
}
static int runs_for(unsigned seconds, void (*what)(void) = [] { longjmp(power, LEFT); })                   // the trial. LEFT: it goes on; ENDED: it is over
{
    until = us + seconds * 1000000ull, then = what, meanwhile = looks;
    const int how = setjmp(power);
    if (!how) trial->Run();
    return meanwhile = NULL, how;
}

static void on_trial(void)
{
    const std::string &good = systems[SECOND];
    std::string older = good;
    older.replace(older.find("FEEDS"), 5, "KNOWS");
    bool ok = new_card(3, false) && start(NULL) && !trial && (bites = 0, try_it(older)) && strstr(answer.c_str(), "only the power switch helps");
    // try_it() has started it, too: here only the way over counts
    Visitor v;
    v.brings = older, bites = us + 1;
    ok &= start(NULL) && run(update_try, &v, sum_of(older).c_str()) == LEFT && !bites;
    Visitor w;
    w.brings = good;
    ok &= start(NULL) && run(update_try, &w, sum_of(good).c_str()) == LEFT && bites > us + 14000000 && strstr(answer.c_str(), "comes back by itself");
    check(ok, "the watchdog runs before the new system begins, but not for an older one that does not feed it");
    ok = start(NULL) && try_it(good) && trial && bites > us && runs_for(290) == LEFT && start(NULL) && try_it(good) && runs_for(400) == RESTARTED && now() - frames_since < 310000;
    check(ok, "nobody comes in with the key: after five minutes the old one starts");
    ok = start(NULL) && try_it(good) && (update_came(), runs_for(3600) == LEFT);
    still = true;
    const uint32_t since = now();
    ok &= runs_for(3600) == RESTARTED && now() - since < 70000;
    check(ok, "somebody came, so it goes on; when it shows no pictures any more, the old one starts");
    ok = start(NULL) && try_it(good) && (update_came(), still = errand = true, runs_for(600) == LEFT);
    still = errand = false;
    check(ok, "a \"bench\" for ten minutes, without pictures, is no reason");
    ok = start(NULL) && try_it(good) && (update_came(), runs_for(100) == LEFT) && keep() && runs_for(100) == ENDED && !bites;
    check(ok, "after \"keep\" the watchdog sleeps");
}

static bool says_no(void (*what)(Shell *, char **), const char *why)
{
    Visitor v;
    const size_t so_far = journal.size();
    return (run(what, &v) == ENDED && v.failed && strstr(answer.c_str(), why) && journal.size() == so_far && !busy) || bad("\"%s\" expected, and it says: %s", why, answer.c_str());
}

// ---- a boot loader has got this system from the network. Its mark is in the memory, and its own card in the socket

static bool marked(void) { return !memcmp((const void *)MARK, "NETBOOT\0flow", 12); }
static bool cleared(void) { for (int i = 0; i < 64; i++) if (((const char *)MARK)[i]) return false; return true; }
static bool fetched(void)
{
    memset((void *)MARK, 0x77, 64), memcpy((void *)MARK, "NETBOOT\0flow", 13);
    return start(&systems[SECOND]);
}
static bool read_back(const char *name, const std::string &s)
{
    FIL f;
    UINT n;
    std::string is(s.size() + 1, 0);
    const std::string path = std::string("SD:/") + name;
    return !f_open(&f, path.c_str(), FA_READ) && !f_read(&f, &is[0], (UINT)is.size(), &n) && n == s.size() && !f_close(&f) && !is.compare(0, n, s);
}

static void from_the_network(void)
{
    const std::string &good = systems[SECOND], boot = "server = 10.0.5.2\r\nwifi_name = home\r\n";
    const std::string mine = flow_txt;
    bool ok = new_card(3, false);
    memcpy(card_along, disk + BEGINS * SECTOR, HAVE);          // what is behind this is empty, and does not come along
    flow_txt = "wifi_name = the wrong one\r\n";
    ok = ok && new_card(3, false) && write_file("boot.txt", boot);
    journal.clear();
    ok = ok && fetched() && sent && !tried && trial && bites > us && device && socket_gone;
    check(ok, "it knows who has started it, and the watchdog runs from then on");
    size_t n = 0;
    char *text_ = card_loader(&n);
    check(text_ && std::string(text_, n) == boot && !card_loader(&n) && read_back("flow.txt", mine), "boot.txt is that of the card in the socket, and all other files are those that came along");
    delete[] text_;
    std::string large(900000, 0);
    for (char &c : large) c = (char)chance(256);
    ok = write_file("large.bin", large) && read_back("large.bin", large) && read_back("ears.bin", ears) && journal.empty() && others_are_well();
    check(ok, "it writes over the end of what came along, reads it again, and the card in the socket stays as it is");

    ok = fetched() && (still = true, frames = 0, true) && runs_for(50) == LEFT && marked();
    check(ok, "before its first picture the mark stays: if it hangs now, the loader sees that it never arrived");
    still = false;
    ok &= runs_for(5) == LEFT && cleared();
    check(ok, "with the first picture all 64 bytes of the mark are gone");
    ok = fetched() && runs_for(3600) == LEFT && bites > us;
    check(ok, "nobody has to come in with a key: after an hour it still runs, and the watchdog, too");
    ok = fetched() && (still = true, frames = 0, true);
    uint32_t since = now();
    ok = ok && runs_for(3600) == RESTARTED && now() - since < 70000 && marked();
    check(ok, "no picture at all: after a minute the Pi starts again, and the mark is still there");
    ok = fetched() && runs_for(100) == LEFT;
    still = true, since = now();
    ok = ok && runs_for(3600) == RESTARTED && now() - since < 70000;
    check(ok, "no pictures any more, after 100 s: it starts again, too");

    ok = fetched() && refused(good, sum_of(good), "came over the network") && says_no(update_keep, "came over the network") && says_no(update_back, "came over the network") && !kept && bites > us && marked();
    check(ok, "\"try\", \"keep\" and \"back\" say why not, and change nothing");
    socket_there = false;
    ok = fetched() && !card_loader(&n) && read_back("flow.txt", mine);
    check(ok, "no card in the socket: it runs with its own");
    start(&systems[SECOND]);
    delete[] static_cast<Along *>(device)->rest, delete device, device = NULL;
}

static bool no_second(void);
static void second_one(void)                                   // another shell, while the first one works
{
    static bool here;
    if (!here) here = true, no_second(), here = false;
}
static int seconds;
static bool no_second(void)
{
    const std::string first = answer;
    for (auto what : { update_keep, update_back, update_try }) {
        Visitor v;
        char *words[] = { (char *)"", (char *)"", NULL };
        answer.clear();
        what(&v, words);
        if (!v.failed || !strstr(answer.c_str(), "somebody else")) puts("FAILED two at the same time"), exit(1);
        seconds++;
    }
    return answer = first, true;
}

static void when_it_may(void)
{
    bool ok = new_card(3, false) && start(NULL) && says_no(update_keep, "came from the card") && says_no(update_back, "none before this one");
    check(ok, "\"keep\" without a \"try\", and \"back\" without anything before it");
    ok = try_it(systems[SECOND]) && says_no(update_keep, "not yet") && says_no(update_back, "still has the old one");
    us += 59000000, frames += 1000;
    ok &= says_no(update_keep, "not yet");
    us += 2000000, still = true;
    ok &= says_no(update_keep, "no new pictures");
    still = false, ((char *)COPY)[60000] ^= 1;
    ok &= says_no(update_keep, "copy in the memory has changed");
    ((char *)COPY)[60000] ^= 1;
    check(ok && journal.empty(), "\"keep\" before a minute is over, without new pictures, or with a copy that has changed: nothing gets written");
    meanwhile = second_one;
    ok = keep() && seconds > 5;
    meanwhile = NULL;
    const size_t so_far = journal.size();
    ok &= system_in(img.c_str()) == SECOND && system_in(old_.c_str()) == FIRST && keep() && strstr(answer.c_str(), "has it already") && journal.size() == so_far;
    check(ok, "then it works, once, and nobody else gets in between");
    ok = back() && system_in(img.c_str()) == FIRST && system_in(old_.c_str()) == SECOND && start(NULL) && back() && system_in(img.c_str()) == SECOND && system_in(old_.c_str()) == FIRST;
    check(ok, "\"back\", and \"back\" again: the two change places");

    ok = start(NULL) && try_it(systems[THIRD]) && keep() && back() && system_in(img.c_str()) == SECOND && says_no(update_back, "still has the old one") && keep()
        && system_in(img.c_str()) == THIRD && system_in(old_.c_str()) == SECOND;
    check(ok, "\"keep\", \"back\" and \"keep\" once more: the card has what it says");
    ok = true;
    const std::string strange = make_system("other", 90000, OTHER_BOARD), noise(70000, 'x');
    for (const std::string &s : { strange, noise, systems[FOURTH].substr(0, 1000) }) {
        ok = ok && new_card(3, false) && write_file(old_.c_str(), s) && start(NULL);
        Visitor v;
        ok = ok && run(update_back, &v) == ENDED && v.failed && system_in(img.c_str()) == FIRST;
    }
    check(ok, "\"back\" does not take the other board's, or something that is no kernel");
}

int main(int argc, char **argv)
{
    const int samples = argc > 1 ? atoi(argv[1]) : 300;
    dice = 0x9E3779B97F4A7C15ull * (argc > 2 ? strtoull(argv[2], 0, 10) : 1) + 1;
    says = argc > 3;
    // The first 17 MB of the Pi's memory, where they are on the Pi. This program itself lies further up (all.sh)
    if (mmap((void *)PIECE, 0x1100000 - PIECE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)PIECE) return puts("FAILED no memory where the Pi has it"), 1;
    for (int i = 0; i < 5000; i++) ears += (char)chance(256);
    systems[FIRST] = make_system("1.1", 70000), systems[SECOND] = make_system("2.22", 66 << 10), systems[THIRD] = make_system("3.333", 81234), systems[FOURTH] = make_system("4.4444", 65537);

    if (NET) return from_the_network(), failed;

    who_gets_in();
    on_trial();
    when_it_may();

    static const struct { bool (*is)(int); int with; const char *what; } parts[] = {   // each with a card of its own, all at the same time
        { [](int before) { return twice(SECOND, before, true); }, 0, "the power goes off after each sector of \"keep\", and then of the next \"keep\" or \"back\"" },
        { [](int before) { return twice(SECOND, before, true); }, 9, "the same with our names over the end of a sector" },
        { [](int before) { return twice(SECOND, before, true); }, 24, "the same with our names over the end of a cluster" },
        { [](int before) { return twice(SECOND, before, false); }, 5, "the same on a card that has only one system so far" },
        { [](int) { return twice(-1, 0, true) && twice(-1, 9, true) && twice(-1, 24, true); }, 0, "after each sector of \"back\", and then of the next \"keep\" or \"back\"" },
        { by_chance, samples, "three times, one after the other, by chance" },
        { goes_wrong_somewhere, SECOND, "each read and each write of \"keep\" goes wrong, once, or all from there on" },
        { goes_wrong_somewhere, -1, "each read and each write of \"back\"" },
        { [](int) { return lies(); }, 0, "the card has something else than what was written: \"keep\" sees it" },
        { [](int) { return full(); }, 0, "a full card" },
        { others_write, 0, "somebody records meanwhile, and the power goes off after each sector" },
        { others_write, 1, "the same, and the recording gets its turn after each step" },
        { others_write, 2, "after each second one" },
        { others_write, 3, "after each third one" },
    };
    for (const auto &part : parts) {
        if (fork()) continue;
        const bool ok = part.is(part.with);
        char s[500];
        snprintf(s, sizeof s, "%s (%u moments)%s%s", part.what, moments, ok ? "" : ": ", ok ? "" : trouble.c_str());
        check(ok, s);
        exit(!ok);
    }
    for (int status; wait(&status) > 0; ) failed |= !!status;
    return failed;
}
