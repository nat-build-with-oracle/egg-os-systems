// voice-pi: a Raspberry Pi 3 without Linux. Hold the button of the ReSpeaker 2-Mics HAT and speak: the sound goes to black, and the text comes back onto the monitor.
#include "pi.h"
#include <arrived.h>
#include <broker.h>
#include <circle/actled.h>
#include <circle/bcmwatchdog.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/logger.h>
#include <circle/machineinfo.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/timer.h>
#include <circle/usb/usbhcidevice.h>
#include <math.h>
#include <string.h>

enum { WATCHDOG = 15, STANDS = 60000, EACH_PICTURE = 50 };     // s; ms that a text stays on the monitor and in the memory; ms

static CSerialDevice *port;
static const char who[] = "@(#)app voice-pi " VERSION;          // the shelf of hatcher-os finds it in the image, and compares it with the fact "version"

uint64_t clock_us(void) { return CTimer::GetClockTicks64(); }
uint32_t now(void) { return (uint32_t)(clock_us() / 1000); }

void say(const char *format, ...)
{
    char line[300];
    va_list a;
    va_start(a, format);
    int n = text(line, sizeof line, "[%4u.%03u] ", now() / 1000, now() % 1000);
    n += text_list(line + n, sizeof line - (size_t)n - 2, format, a);
    va_end(a);
    line[n++] = '\r';
    line[n++] = '\n';
    port->Write(line, (size_t)n);
}

class Ports : public CTask
{
public:
    Ports(void) { SetName("usb"); }
    void Run(void) override
    {
        CUSBHCIDevice usb(CInterruptSystem::Get(), CTimer::Get(), TRUE);
        if (!usb.Initialize()) {
            say("usb: it does not start");
            for (;;) let_others(1000);                         // and not return: that would take the driver apart
        }
        for (;; let_others(50)) usb.UpdatePlugAndPlay();
    }
};

static void lights(uint32_t c)                                 // all three alike, dim: they are very bright
{
    static uint32_t was = 1;
    if (c == was) return;
    const uint32_t three[3] = { c, c, c };
    hat_lights(three);
    was = c;
}

static void picture(void)
{
    const struct take t = take();
    const struct sent *s = sent();
    if ((s->way == ARRIVED || s->way == FAILED) && ago(s->at) > STANDS) sent_forget();
    const bool net = *s->address, ready = t.there && t.listens;
    screen(0, TITLE, "voice-pi");
    screen(1, GREY, "%s   without Linux   MQTT: %s%s", VERSION, broker.state == broker::CONNECTED ? "pi/" : "no broker", broker.state == broker::CONNECTED ? broker.id : "");
    screen(2, ready ? WHITE : RED, "HAT:  %s%s", t.name, !t.there ? "" : t.listens ? "" : ", starts");
    screen(3, net ? WHITE : RED, "CABLE:  %s", net ? "in, has an address" : s->cable ? "asks for an address" : s->plugged ? "not connected" : "no adapter in the USB socket");
    screen(4, WHITE, "PHRASES:  %u with a text, %u without, %u sent again", s->arrived, s->failed, s->again);

    if (t.held) screen(5, GREEN, "LISTENS   %d.%d s of %d", t.ms / 1000, t.ms / 100 % 10, LONGEST);
    else if (t.full) screen(5, RED, "NOT HEARD: three phrases wait already");
    else switch (s->way) {
    case SENDS: screen(5, *s->trouble ? RED : BLUE, "SENDS   %d %% of %d.%d s   %s", s->part / 10, s->samples / RATE, s->samples / (RATE / 10) % 10, s->trouble); break;
    case WAITS: screen(5, BLUE, "SENT   %d samples, waits for the text", s->samples); break;
    case ARRIVED: screen(5, WHITE, "ARRIVED   %d samples, text after %d.%d s", s->samples, s->ms / 1000, s->ms / 100 % 10); break;
    case FAILED: screen(5, RED, "NO TEXT:  %s", s->trouble); break;
    default: screen(5, GREY, "%s", ready ? "does not listen" : "");
    }
    // 60 dB for the whole bar
    screen_level(t.held && t.level > 0 ? 1 + 20 * log10f(t.level) / 60 : 0, GREEN);
    screen(7, s->way == ARRIVED ? WHITE : GREY, "%s", s->way == ARRIVED ? s->text : t.held || s->way != NOTHING_YET || !ready ? "" : "Hold the button and speak.");
    screen(6, GREY, "It listens only while the button is held. The sound goes to black, not encrypted, and nowhere else.");
    lights(t.held ? 0x001800 : t.full || s->way == FAILED ? 0x180000 : s->way == SENDS || s->way == WAITS ? 0x000018 : 0);
}

static void tell(void)                                         // what the home network may know, by the broker on black: below pi/ID/
{
    const struct take t = take();
    const struct sent *s = sent();
    broker_fact("state", "%s", !t.there ? "no HAT" : !t.listens ? "starts" : t.held ? "listens" : s->way == SENDS || s->way == WAITS ? "sends" : "ready");
    broker_fact("hat", "%s", t.name);
    broker_fact("phrases", "with a text %u without %u sent again %u", s->arrived, s->failed, s->again);
}

static void restart(void)
{
    static uint32_t since;
    if (!since) since = now() | 1, say("order: restart");
    if ((take().held || phrase_next()) && ago(since) < 10000) return;          // let somebody finish the phrase
    broker_bye();
    take_end();
    sent_forget();
    lights(0);
    say("restart");
    let_others(50);
    reboot();
}

int main(void)
{
    CActLED led;
    CDeviceNameService names;
    CInterruptSystem interrupts;
    static CSerialDevice serial(&interrupts);
    CExceptionHandler exceptions;
    CTimer timer(&interrupts);
    CLogger logger(LogWarning);
    CScheduler scheduler;
    port = &serial;
    if (!serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;    // the watchdog brings the loader back
    serial.SetOptions(0);
    logger.Initialize(&serial);
    say("voice-pi " VERSION " on a %s", CMachineInfo::Get()->GetMachineName());
    if (!screen_start()) say("there is no monitor: the firmware gives no memory for a picture");
    new Ports;
    take_start();
    send_start();
    broker_fact("version", "%s", who + 8);
    picture();
    net_boot_arrived();
    CBcmWatchdog watchdog;                                     // from here on our own: if we hang, the loader comes back
    for (uint32_t fed = 0; ; let_others(EACH_PICTURE)) {
        if (!fed || ago(fed) > 1000) watchdog.Start(WATCHDOG), fed = now() | 1;
        picture();
        tell();
        if (ordered) restart();
    }
}
