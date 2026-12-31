// The second one who watches the end of a trial (trial.h). The keeper does it in time, and tidily. This one comes ten seconds later, needs nothing of the keeper, and does not
// clean up behind itself: then the loader counts it as a failed start, and after three of them it asks the server, whatever is on its card
#include <linux/reboot.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/reboot.h>
#include <time.h>
#include "trial.h"

int main(void)
{
    const int seconds = trial_seconds();
    static const char says[] = "<5>claw: TRIAL: nobody said stay, and the keeper did not see to it. Restart\n";
    struct timespec t;
    int64_t late = 10;                                         // seconds after the end. If the card was written until now, the keeper gets its ten seconds from then on
    for (;; sleep(1)) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        if (trial_over(t.tv_sec * 1000ll, seconds, (int)late)) break;
        if (seconds && t.tv_sec > seconds && t.tv_sec < seconds + 600 && trial_held()) late = t.tv_sec - seconds + 10;
    }
    const int log = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (log >= 0 && write(log, says, sizeof says - 1)) {}
    usleep(300000);                                            // the recorder writes it down
    if (!fork()) reboot(RB_AUTOBOOT), _exit(0);                // it says goodbye to every driver first, and one of them may not answer
    sleep(10);
    const int fd = open("/proc/sysrq-trigger", O_WRONLY);
    if (fd >= 0 && write(fd, "b", 1)) {}                       // it asks nobody
    for (;;) sleep(1);
}
