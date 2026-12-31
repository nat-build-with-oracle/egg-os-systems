// What view.cpp uses of Circle, the library of the bare Pi, in our own words: just these few names. tasks.cpp and main.cpp do the work.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef bool boolean;
typedef uint64_t u64;
#define TRUE true

enum { HEAP_LOW, HEAP_HIGH, HEAP_ANY };
struct CMemorySystem {                                         // the memory of the whole Pi, with Linux in it
    static CMemorySystem *Get(void);
    size_t GetMemSize(void) const;
    size_t GetHeapFreeSpace(int heap) const;
    static void *HeapAllocate(size_t size, int heap);
};

struct CTimer { static u64 GetClockTicks64(void); };           // in us, since the kernel has started

struct CBcmRandomNumberGenerator { uint32_t GetNumber(void); };

struct CBcmWatchdog { void Start(unsigned seconds); };         // without another call within this time, the viewer starts again

struct CCPUThrottle {
    static CCPUThrottle *Get(void);
    unsigned GetTemperature(void) const;                       // 0: this machine has no thermometer
    void SetOnTemperature(void) { }                            // Linux itself slows a hot processor down
};

enum TTaskState { TaskStateReady, TaskStateSleeping };
enum TTaskFlags { TaskFlagNone, TaskFlagRunning };

class CTask                                                    // one of those that take turns. It starts by itself
{
public:
    CTask(unsigned stack = 65536);                             // 0: the one that the program has started with
    virtual ~CTask(void) { }
    virtual void Run(void) = 0;
    void SetName(const char *n) { name = n; }

    const char *name = "";
    uint64_t wake = 0;                                         // sleeps until then, in us ...
    bool listens = false;                                      // ... or until something comes from the server
    void *stack;                                               // where it goes on
};

struct CScheduler {
    static CScheduler *Get(void);
    boolean EnumerateTasks(boolean (*look)(CTask *, const char *, TTaskState, TTaskFlags, void *), void *ctx);
};
