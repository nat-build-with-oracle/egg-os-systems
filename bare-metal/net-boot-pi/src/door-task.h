// The door for orders over the network (door.h), for a program on Circle. Whoever includes this has text() and say() already. Every answer goes out three times, a tenth of a
// second apart, because after some of them this Pi is gone
#pragma once
#include "door.h"
#include <circle/bcm2835.h>
#include <circle/bcmrandom.h>
#include <circle/device.h>
#include <circle/memio.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <circle/timer.h>
#include <monocypher-ed25519.h>
#include <string.h>

struct door_host {
    bool has_key;
    uint8_t key[32];
    int (*state)(char *to, size_t size);                       // what runs here, in lines
    const char *(*forget)(void);                               // NULL: the kept system is forgotten, and that stands on the card. Else what is wrong
    void (*restart)(void);
};

// The generator of the chip may be silent, and Circle would wait for it for ever
static inline bool door_random(uint8_t *to, size_t n)
{
    CBcmRandomNumberGenerator chip;
    for (size_t i = 0; i < n; i += 4) {
        for (int ms = 0; !(read32(ARM_HW_RNG_STATUS) >> 24); ms++) {
            if (ms > 3000) return false;
            CScheduler::Get()->MsSleep(1);
        }
        const uint32_t r = chip.GetNumber();
        memcpy(to + i, &r, n - i < 4 ? n - i : 4);
    }
    return true;
}

static inline bool door_card_read(void *card, uint32_t sector, void *to, uint32_t n)
{
    CDevice *d = (CDevice *)card;
    d->Seek((u64)sector * SECTOR);
    return d->Read(to, (size_t)n * SECTOR) == (int)(n * SECTOR);
}
static inline bool door_card_write(void *card, uint32_t sector, const void *from, uint32_t n)
{
    CDevice *d = (CDevice *)card;
    d->Seek((u64)sector * SECTOR);
    return d->Write(from, (size_t)n * SECTOR) == (int)(n * SECTOR);
}

namespace {                                                    // this name is ours alone: a system may have another class Door, and the linker would keep only one of them
class Door : public CTask
{
public:
    Door(CNetSubSystem *n, const struct door_host *h) : CTask(0x10000), net(n), host(h) { SetName("door"); }

    void Run(void) override
    {
        while (!net->IsRunning()) CScheduler::Get()->MsSleep(200);
        CSocket s(net, IPPROTO_UDP);
        if (s.Bind(DOOR_PORT) < 0) return say("door: port %u is taken", DOOR_PORT);
        say("door: listens at UDP port %u, %s", DOOR_PORT, host->has_key ? "for orders with the right signature" : "only for questions: there is no key");
        for (;;) {
            static u8 in[FRAME_BUFFER_SIZE];                   // all doors take turns, and nobody waits between here and the end of answer()
            CIPAddress from;
            u16 port = 0;
            const int n = s.ReceiveFrom(in, sizeof in, 0, &from, &port);
            if (n <= 0) { CScheduler::Get()->MsSleep(100); continue; }
            memcpy(order, in, (size_t)n < sizeof order ? (size_t)n : sizeof order);
            enum what then = STATUS;
            const char *wrong = (size_t)n > sizeof order ? "this is too long" : answer((size_t)n, &then);
            if (wrong) text(out, sizeof out, "net-boot-pi answer 1\nrefused: %s\n", wrong), say("door: refused, %s", wrong);
            const size_t length = strlen(out);
            for (int i = 0; i < (then == STATUS ? 1 : 3); i++) {
                s.SendTo(out, (unsigned)length, 0, from, port);
                if (then != STATUS) CScheduler::Get()->MsSleep(100);
            }
            if (then != STATUS) host->restart();
        }
    }

private:
    const char *answer(size_t n, enum what *then)
    {
        static struct numbers numbers;                         // of all doors together
        struct order o;
        const char *wrong = order_read(&o, order, n);
        if (wrong) return wrong;
        const auto ms = [] { return (uint32_t)(CTimer::GetClockTicks64() / 1000); };
        if (o.what == STATUS) {
            uint8_t number[NUMBER];
            if (!door_random(number, sizeof number)) return "the chip gives no random numbers yet";
            number_out(&numbers, number, ms());
            size_t at = (size_t)text(out, sizeof out, "net-boot-pi answer 1\n");
            at += (size_t)host->state(out + at, sizeof out - at);
            at += (size_t)text(out + at, sizeof out - at, "up %u\norders %s\nnumber ", ms() / 1000, host->has_key ? "signed" : "none");
            for (const uint8_t b : number) at += (size_t)text(out + at, sizeof out - at, "%02x", b);
            text(out + at, sizeof out - at, "\n");
            return NULL;
        }
        // Nothing of what this says helps somebody without the key
        if (!host->has_key) return "there is no key in boot.txt, so nobody can give orders";
        if (memcmp(o.to, net->GetConfig()->GetIPAddress()->Get(), sizeof o.to)) return "it is for another address";
        if (!number_known(&numbers, o.number, ms())) return "its number is old, was used, or is not from here";
        if (crypto_ed25519_check(o.signature, host->key, (const uint8_t *)order, o.is_signed)) return "the signature is wrong";
        number_used(&numbers, o.number);
        if (o.what == FACTORY_RESET && (wrong = host->forget())) return wrong;
        *then = o.what;
        text(out, sizeof out, "net-boot-pi answer 1\n%s\n", o.what == REBOOT ? "restarting" : "resetting");
        say("door: a signed order: %s", o.what == REBOOT ? "restart" : "factory reset");
        return NULL;
    }

    CNetSubSystem *net;
    const struct door_host *host;
    char order[ORDER_LONGEST], out[500];
};
}
