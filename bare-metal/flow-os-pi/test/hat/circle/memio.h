// Circle's <circle/memio.h> for the test on a normal computer: the registers of the Pi are in board.cpp
#ifndef _circle_memio_h
#define _circle_memio_h
#include <circle/types.h>
#ifdef __cplusplus
extern "C" {
#endif
u32 read32 (uintptr ulAddress);
void write32 (uintptr ulAddress, u32 nValue);
#ifdef __cplusplus
}
#endif
#endif
