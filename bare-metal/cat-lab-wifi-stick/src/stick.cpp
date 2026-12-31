// Between the driver of the Wi-Fi stick and Cat Lab OS
#include "pi.h"
#include "ralink.h"
#include <fatfs/ff.h>

volatile bool usb_looked;
volatile enum port usb_port;

bool stick_plugged(void) { return stick_chip && !stick_chip->gone; }
bool stick_ready(void) { return stick_plugged() && stick_chip->ready && !stick_chip->stuck(); }
bool stick_dead(void) { return stick_plugged() && !stick_chip->ready && !stick_chip->tries; }

char *card_read(const char *name, size_t *n)
{
    FIL f;
    char path[80];
    text(path, sizeof path, "SD:/%s", name);
    if (f_open(&f, path, FA_READ) != FR_OK) return NULL;
    const size_t size = f_size(&f);
    char *all = size && size < 1 << 20 ? new char[size + 1] : NULL;
    UINT got = 0;
    if (all && (f_read(&f, all, size, &got) != FR_OK || got != size)) {
        delete[] all;
        all = NULL;
    }
    f_close(&f);
    if (all) all[size] = 0, *n = size;
    return all;
}
