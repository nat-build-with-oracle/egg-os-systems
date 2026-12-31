// Circle's <circle/synchronize.h> for the test on a normal computer: interrupts and the cache are in board.cpp
#ifndef _circle_synchronize_h
#define _circle_synchronize_h
#include <circle/macros.h>
#include <circle/types.h>
#define TASK_LEVEL 0
#define IRQ_LEVEL 1
#define FIQ_LEVEL 2
#define DATA_CACHE_LINE_LENGTH_MIN 64
#define DATA_CACHE_LINE_LENGTH_MAX 64
#define CACHE_ALIGN ALIGN (DATA_CACHE_LINE_LENGTH_MAX)
#define DataSyncBarrier() ((void) 0)
#define DataMemBarrier() ((void) 0)
#define CompilerBarrier() ((void) 0)
#define PeripheralEntry() ((void) 0)
#define PeripheralExit() ((void) 0)
#ifdef __cplusplus
extern "C" {
#endif
unsigned CurrentExecutionLevel (void);
void EnterCritical (unsigned nTargetLevel = IRQ_LEVEL);
void LeaveCritical (void);
void CleanAndInvalidateDataCacheRange (u64 nAddress, u64 nLength);
#ifdef __cplusplus
}
#endif
#endif
