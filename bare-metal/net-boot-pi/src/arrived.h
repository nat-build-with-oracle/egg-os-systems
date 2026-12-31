// For a bare-metal system that this loader starts with "watchdog on": it calls net_boot_arrived() once it has shown that it works. Until then, for 15 seconds, the
// watchdog of the chip runs, and brings the loader back if the system hangs. A system that is not ours can do the same in two lines: stop the watchdog
// (PM_RSTC = 0x5a000102), and write zeros to 0x61000, so that the loader does not take the next start for a failure
#pragma once
#include <circle/bcmwatchdog.h>
#include <circle/synchronize.h>
#include <string.h>

static inline void net_boot_arrived(void)
{
    CBcmWatchdog watchdog;
    watchdog.Stop();
    memset((void *)0x61000, 0, 64);
    CleanAndInvalidateDataCacheRange(0x61000, 64);
}
