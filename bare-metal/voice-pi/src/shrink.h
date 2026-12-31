#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { SHRINK_MOST = 1600 };                                   // samples at a time: 100 ms of sound
void shrink_start(void);                                       // once
// The samples "first" to first + samples - 1 of the phrase go to "to"; the phrase is all that lies in "from". In whatever pieces, the result is the same
void shrink(int16_t *to, int samples, const int16_t (*from)[2], int frames, int first);
void shrink_wipe(void);                                        // what it still remembers of the sound
#ifdef __cplusplus
}
#endif
