// Instead of Circle, for pi.cpp: only what cores.cpp, screen.cpp, times.cpp and bench.cpp need of it. run.sh puts it before each of them
#pragma once
#define _circle_spinlock_h
#define _circle_memory_h
#define _circle_multicore_h
#define _circle_machineinfo_h
#define _circle_synchronize_h
#define _circle_memio_h
#define _circle_armv8mmu_h
#define _circle_bcm2835_h
#define _circle_bcmpropertytags_h
#define _circle_translationtable64_h
#define _circle_sched_task_h
#include <circle/types.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { CORES = 4, IRQ_LEVEL = 1, IPI_USER = 10, HEAP_LOW = 0 };
class CSpinLock { public: CSpinLock(unsigned = IRQ_LEVEL) { } void Acquire(void) { } void Release(void) { } };
class CTask { public: CTask(unsigned = 0) { } virtual ~CTask(void) { } virtual void Run(void) { } void SetName(const char *) { } };
class CMemorySystem { public: static CMemorySystem *Get(void) { static CMemorySystem it; return &it; } size_t GetHeapFreeSpace(int) const { return 100 << 20; } };
class CMachineInfo { public: static CMachineInfo *Get(void) { static CMachineInfo it; return &it; } const char *GetMachineName(void) const { return "played"; } };
class CMultiCoreSupport
{
public:
    CMultiCoreSupport(CMemorySystem *) { }
    virtual void Run(unsigned) = 0;
    virtual void IPIHandler(unsigned, unsigned) { }
    bool Initialize(void);
    static unsigned ThisCore(void);
    static void SendIPI(unsigned, unsigned);
};

struct CBcmPropertyTags { bool GetTags(void *m, unsigned size); };
extern uintptr_t played_io;                                    // where the registers of the display are. Nothing may be there, as in QEMU
#define ARM_IO_BASE played_io
u32 read32(uintptr_t at);

// The kinds of memory: here no page has the wrong one
struct TARMV8MMU_LEVEL2_DESCRIPTOR { struct { uint64_t TableAddress; } Table; };
struct TARMV8MMU_LEVEL3_DESCRIPTOR { struct { uint64_t AttrIndx; } Page; };
enum { ATTRINDX_DEVICE = 99 };
