// Does the Pi get enough voltage? With too little the firmware makes the processor and the graphics chip slower, and then a number says nothing about our program.
// The driver raspberrypi-hwmon asks the firmware every two seconds. It writes "Undervoltage detected!" into the log of the kernel by itself; here only for the lines that say how quick
// something was: hat/orb.c, ../openwrt-gpu/src/glow.c. Without the driver nobody knows, and that is what it says then
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *power(void)
{
    const char *from = getenv("POWER_FROM");                   // for tests
    for (int i = 0; i < 8; i++) {
        char at[200], is[32] = "";
        snprintf(at, sizeof at, "%s/hwmon%d/name", from ? from : "/sys/class/hwmon", i);
        FILE *f = fopen(at, "r");
        if (!f) continue;
        const int ours = fgets(is, sizeof is, f) && !strcmp(is, "rpi_volt\n");
        fclose(f);
        if (!ours) continue;
        snprintf(at, sizeof at, "%s/hwmon%d/in0_lcrit_alarm", from ? from : "/sys/class/hwmon", i);
        if (!(f = fopen(at, "r"))) break;
        const int c = fgetc(f);
        fclose(f);
        return c == '1' ? ", TOO LITTLE VOLTAGE" : c == '0' ? ", voltage good" : ", voltage unknown";
    }
    return ", voltage unknown";
}
