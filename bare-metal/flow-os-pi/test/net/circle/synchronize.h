// Circle's <circle/synchronize.h> for the test on a normal computer: interrupts come when net.cpp says so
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
#define CACHE_ALIGN_SIZE(type, num) (((((num)*sizeof (type) - 1) | (DATA_CACHE_LINE_LENGTH_MAX-1)) + 1) / sizeof (type))
#define IS_CACHE_ALIGNED(ptr, size) (((uintptr) (ptr) & (DATA_CACHE_LINE_LENGTH_MAX-1)) == 0 && ((size) & (DATA_CACHE_LINE_LENGTH_MAX-1)) == 0)
#define DMA_BUFFER(type, name, num) type name[CACHE_ALIGN_SIZE (type, num)] CACHE_ALIGN
#define DataSyncBarrier() ((void) 0)
#define DataMemBarrier() ((void) 0)
#define CompilerBarrier() ((void) 0)
#ifdef __cplusplus
extern "C" {
#endif
unsigned CurrentExecutionLevel (void);
void EnterCritical (unsigned nTargetLevel = IRQ_LEVEL);
void LeaveCritical (void);
#ifdef __cplusplus
}
#endif
#endif
