// A kernel for the emulator, without a network: the wall around the program's side. Its engine is engine-fake.c, and each "program" does something that has to
// end that program only. After each of them comes one that says hello
#include <pi.h>
#include "../src/program.h"
#include "../src/core.h"
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/logger.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/timer.h>
#include <string.h>

static CSerialDevice *port;
static size_t taken;
uint32_t now(void) { return (uint32_t)(CTimer::GetClockTicks64() / 1000); }
void rest(unsigned ms) { CTimer::SimpleMsDelay(ms); }
void say(const char *format, ...)
{
    char line[300];
    va_list a;
    va_start(a, format);
    const int n = text_list(line, sizeof line - 2, format, a);
    va_end(a);
    port->Write(line, (size_t)n);
    port->Write("\r\n", 2);
}
void program_says(bool, const char *, size_t n) { taken += n; }

int main(void)
{
    CDeviceNameService names;
    CInterruptSystem interrupts;
    CSerialDevice serial(&interrupts);
    CExceptionHandler exceptions;
    CTimer timer(&interrupts);
    CLogger logger(LogNotice);
    port = &serial;
    if (!interrupts.Initialize() || !serial.Initialize(115200) || !timer.Initialize()) return EXIT_HALT;
    serial.SetOptions(0);
    logger.Initialize(&serial);
    const uint32_t start = now();
    if (!program_make()) { say("core 1 does not answer"); for (;;) { } }
    say("core 1 answers after %u ms, %u MB for a program", now() - start, (unsigned)(program_heap() >> 20));
    static const struct { const char *word, *why; unsigned least, most; } all[] = {                    // what has to come out, and after how many ms
        { "hello", "", 0, 100 }, { "loop", "stopped: for 1 s it has not asked for anything", 990, 1200 }, { "wild", "wanted to write at 0x123456780, where it has nothing", 0, 100 },
        { "null", "wanted to write at 0x0, where it has nothing", 0, 100 }, { "kernel", "wanted to read at 0x80000, which it may not", 0, 100 },
        { "code", "which it may not", 0, 100 }, { "stack", "it has used up its stack", 0, 200 }, { "register", "an instruction that it may not use", 0, 100 },
        { "call", "a call to the kernel that does not exist: 77", 0, 100 }, { "interrupts", "an instruction that it may not use", 0, 100 },
        { "jump", "where it has no code", 0, 100 }, { "sleep", "", 300, 400 }, { "talk", "stopped: it may run for 3 s, and no longer", 2990, 3200 },
    };
    int bad = 0;
    for (auto &one : all) for (int again = 0; again < 2; again++) {
        size_t n;
        char *room = program_room(again, &n);
        const char *what = again ? "hello" : one.word, *why = again ? "" : one.why;
        strcpy(room, what);
        static struct program p;
        p.wasm = (const uint8_t *)room, p.wasm_size = strlen(what), p.memory = 1, p.seconds = 3, p.silence = 1;
        struct result r;
        taken = 0;
        const uint64_t us = CTimer::GetClockTicks64();
        program_start(&p);
        while (!program_serve(&r)) CTimer::SimpleusDelay(100);
        const unsigned took = (unsigned)(CTimer::GetClockTicks64() - us);
        const bool good = (*why ? !r.good && strstr(r.why, why) : r.good && !r.code) && (again || (took / 1000 >= one.least && took / 1000 <= one.most));
        bad += !good;
        if (!again || !good) say("%s %s: %s (%u us, %u bytes of text)", good ? "ok " : "BAD", what, r.good ? "code 0" : r.why, took, (unsigned)taken);
    }
    say(bad ? "%d BAD" : "all of them, and a good one after each", bad);
    say("done");
    for (;;) { }
}
