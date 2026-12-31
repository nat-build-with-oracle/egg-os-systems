// Who has started this system? A loader that keeps systems leaves a note in the memory (door.h), an older one leaves none
#pragma once
#include "arrived.h"
#include "door.h"
#include <circle/synchronize.h>
#include <string.h>

static inline bool note_from_loader(void)                      // and takes it away: a reset may leave the memory as it is, and then an old note would lie
{
    struct note note;
    memcpy(&note, (const void *)NOTE_AT, sizeof note);
    memset((void *)NOTE_AT, 0, sizeof note);
    CleanAndInvalidateDataCacheRange(NOTE_AT, sizeof note);
    return note_good(&note);
}
