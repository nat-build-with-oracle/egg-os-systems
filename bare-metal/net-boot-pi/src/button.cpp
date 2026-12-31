// A test over the network: the button of the ReSpeaker 2-Mics Pi HAT. It connects GPIO 17 with ground. Held down: the chick in the light, with the count.
// Up: the egg in the dark. Held for three seconds: the Pi starts again, and the loader gets whatever the server has now. Every change goes to the serial port, too
#include "arrived.h"
#include </template/src/egg.h>
#include <circle/bcmframebuffer.h>
#include <circle/devicenameservice.h>
#include <circle/gpiopin.h>
#include <circle/logger.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/timer.h>

enum { BUTTON = 17, SURE = 20, HOLD = 3 };                     // the pin; so many ms it has to stay the same: a contact bounces; seconds until the restart

static u32 *shown, *picture;
static unsigned width, height, line;

static void draw(int stage, const char *word)
{
    egg_draw(picture, (int)width, (int)height, stage, word);
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++) shown[y * line + x] = picture[y * width + x] | 0xff000000;
}

int main(void)
{
    CDeviceNameService names;
    CSerialDevice serial;
    CLogger logger(LogNotice);
    if (serial.Initialize(115200)) logger.Initialize(&serial);
    CGPIOPin button(BUTTON, GPIOModeInputPullUp);              // nothing there, or not pressed: high
    CBcmFrameBuffer screen(0, 0, 32);
    if (!screen.Initialize() || screen.GetDepth() != 32) return EXIT_HALT;    // the watchdog brings the loader back
    width = screen.GetWidth(), height = screen.GetHeight(), line = screen.GetPitch() / 4;
    shown = (u32 *)(uintptr)screen.GetBuffer(), picture = new u32[width * height];
    draw(2, "PUSH_THE_BUTTON");
    logger.Write("button", LogNotice, "ready, GPIO %u is %u", BUTTON, button.Read());
    net_boot_arrived();
    unsigned count = 0, since = 0;
    int left = HOLD;                                           // seconds until the restart, as the monitor shows them
    for (bool down = false;; ) {
        int same = 0;
        while (same < SURE && (button.Read() == LOW) != down) same++, CTimer::SimpleMsDelay(1);
        CString word;
        if (same == SURE) {
            down = !down;
            since = CTimer::GetClockTicks(), left = HOLD;
            word.Format("PRESSED_%u", down ? ++count : count);
            draw(down ? 2 : 0, word);
            logger.Write("button", LogNotice, "%s, %u", down ? "down" : "up", count);
        }
        int now = HOLD - (int)((CTimer::GetClockTicks() - since) / CLOCKHZ);
        if (down && now <= 0) {
            draw(1, "RESTART");
            logger.Write("button", LogNotice, "held for %d s, restart", HOLD);
            CTimer::SimpleMsDelay(500);                        // time to read it
            reboot();
        }
        if (down && now < left) {
            word.Format("RESTART_IN_%d", left = now);
            draw(2, word);
        }
        CTimer::SimpleMsDelay(1);
    }
}
