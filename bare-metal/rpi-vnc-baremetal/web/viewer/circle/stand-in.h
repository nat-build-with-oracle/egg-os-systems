// What view.cpp uses of Circle, in our own words: just these few names, for a program that runs in a web page. See ../pi.cpp.
#pragma once
#include <emscripten/fiber.h>
#include <stddef.h>
#include <stdint.h>

typedef bool boolean;
typedef uint64_t u64;

enum { HEAP_LOW, HEAP_HIGH, HEAP_ANY };
struct CMemorySystem {                                         // the memory of this WebAssembly program, and not of a Pi
    static CMemorySystem *Get(void);
    size_t GetMemSize(void) const;
    size_t GetHeapFreeSpace(int heap) const;
    static void *HeapAllocate(size_t size, int heap);
};

struct CTimer { static u64 GetClockTicks64(void); };           // in us

struct CBcmRandomNumberGenerator { uint32_t GetNumber(void); };

struct CBcmWatchdog { void Start(unsigned) { } };              // the page itself looks whether the program still runs

struct CCPUThrottle {
    static CCPUThrottle *Get(void);
    unsigned GetTemperature(void) const { return 0; }          // a browser has no thermometer: better 0 than an invented number
    void SetOnTemperature(void) { }
};

enum TTaskState { TaskStateReady, TaskStateSleeping };
enum TTaskFlags { TaskFlagNone, TaskFlagRunning };

class CTask                                                    // one of those that take turns. It starts by itself
{
public:
    CTask(unsigned stack = 65536);
    virtual ~CTask(void) { }
    virtual void Run(void) = 0;
    void SetName(const char *n) { name = n; }

    const char *name = "";
    uint64_t wake = 0;                                         // sleeps until then, in us ...
    bool listens = false;                                      // ... or until something comes from the network
    emscripten_fiber_t fiber;
};

struct CScheduler {
    static CScheduler *Get(void);
    boolean EnumerateTasks(boolean (*look)(CTask *, const char *, TTaskState, TTaskFlags, void *), void *ctx);
};
