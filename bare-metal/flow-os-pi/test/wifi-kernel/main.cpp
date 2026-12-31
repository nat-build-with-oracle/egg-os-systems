// A small system for test/wifi.py: nothing but Circle's driver for the Wi-Fi chip, wpa_supplicant and the network behind it.
//   On the card: firmware/ and wpa_supplicant.conf. On the command line: open=NAME joins this network without a password instead
//   ("+" is a space), look=SECONDS first tells which networks are on the air.
// Port 7 sends back what comes (RFC 862). Every 2 seconds a line with the state goes to the serial port, and a line that comes from there
// goes to the driver: "rxkey1 ..." for example puts another key into the chip, "40000*country TH" does that so many times.
#include <circle/actled.h>
#include <circle/devicenameservice.h>
#include <circle/exceptionhandler.h>
#include <circle/interrupt.h>
#include <circle/koptions.h>
#include <circle/logger.h>
#include <circle/memory.h>
#include <circle/net/in.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <circle/serial.h>
#include <circle/startup.h>
#include <circle/string.h>
#include <circle/timer.h>
#include <circle/util.h>
#include <SDCard/emmc.h>
#include <fatfs/ff.h>
#include <wlan/bcm4343.h>
#include <wlan/hostap/wpa_supplicant/wpasupplicant.h>

static CNetSubSystem *net;
static CBcm4343Device *chip;

#define say(...) CLogger::Get()->Write("test", LogNotice, __VA_ARGS__)

class Echo : public CTask                                      // for one connection; the first one (NULL) waits for others
{
public:
    Echo(CSocket *with) : m_socket(with) { }
    void Run(void) override
    {
        if (!m_socket) {
            CSocket door(net, IPPROTO_TCP);
            if (door.Bind(7) < 0 || door.Listen(4) < 0) return say("port 7 does not open");
            for (;;) {
                CIPAddress from;
                u16 port;
                CSocket *s = door.Accept(&from, &port);
                if (s) new Echo(s);
                else CScheduler::Get()->MsSleep(100);
            }
        }
        static const unsigned Size = 16 * FRAME_BUFFER_SIZE;
        u8 *data = new u8[Size];
        int n;
        while ((n = m_socket->Receive(data, Size, 0)) > 0)
            if (m_socket->Send(data, n, 0) != n) break;
        delete m_socket;
        delete[] data;
    }

private:
    CSocket *m_socket;
};

class Status : public CTask
{
public:
    Status(CSerialDevice *serial) : m_serial(serial) { }
    void Run(void) override
    {
        char line[120] = "";
        for (unsigned n = 0, turn = 0;; turn++, CScheduler::Get()->MsSleep(20)) {
            if (turn % 100 == 0) {
                CString address("none");
                if (net->IsRunning()) net->GetConfig()->GetIPAddress()->Format(&address);
                say("address %s, link %d, up %u s, %u KB free", (const char *)address, chip->IsLinkUp(), CTimer::Get()->GetUptime(),
                    (unsigned)(CMemorySystem::Get()->GetHeapFreeSpace(HEAP_ANY) >> 10));
            }
            while (n < sizeof line - 1 && m_serial->Read(&line[n], 1) == 1 && line[n] != '\n') n++;
            if (line[n] != '\n') continue;
            line[n] = 0;
            const char *star = strchr(line, '*');
            bool good = true;
            for (unsigned times = star ? strtoul(line, 0, 10) : 1; times; times--)
                good &= chip->Control("%s", star ? star + 1 : line);
            say("%s: %s", line, good ? "yes" : "no");
            n = 0;
            line[0] = 0;
        }
    }

private:
    CSerialDevice *m_serial;
};

// What a scan finds, straight from the driver: see struct brcmf_escan_result_le in hostap/src/drivers/driver_circle.cpp
static void look(unsigned seconds)
{
    static u8 buffer[FRAME_BUFFER_SIZE];
    unsigned n;
    if (!chip->Control("country TH") || !chip->Control("escan %u", seconds + 2)) return say("the scan does not start");
    CScheduler::Get()->Sleep(seconds);
    chip->Control("escan 0");
    while (chip->ReceiveScanResult(buffer, &n)) {
        const u8 *bss = buffer + 12, *ie = bss + (bss[116] | bss[117] << 8), *end = buffer + n;
        if (n < 12 + 128 || !buffer[10]) continue;             // no network in it
        char name[33] = "";
        memcpy(name, bss + 19, bss[18] < 33 ? bss[18] : 32);
        bool wpa2 = false;
        for (; ie + 2 <= end && ie + 2 + ie[1] <= end; ie += 2 + ie[1]) wpa2 |= ie[0] == 48;
        say("on the air: \"%s\", channel %u, %d dBm, %s", name, bss[72], (s16)(bss[78] | bss[79] << 8), wpa2 ? "WPA2" : "open");
    }
}

int main(void)
{
    CActLED led;
    CKernelOptions options;
    CDeviceNameService names;
    CExceptionHandler exceptions;
    CInterruptSystem interrupts;
    CSerialDevice serial(&interrupts);
    CTimer timer(&interrupts);
    CLogger logger(LogDebug, &timer);
    CScheduler scheduler;
    CEMMCDevice card(&interrupts, &timer, &led);
    static FATFS files;

    if (!interrupts.Initialize() || !serial.Initialize(115200) || !logger.Initialize(&serial) || !timer.Initialize()) return EXIT_HALT;
    if (!card.Initialize() || f_mount(&files, "SD:", 1) != FR_OK) say("no SD card");
    chip = new CBcm4343Device("SD:/firmware/");
    if (!chip->Initialize()) {
        say("the chip does not start");
        for (;;) scheduler.Sleep(10);
    }
    say("the chip works");
    if (unsigned seconds = options.GetAppOptionDecimal("look", 0)) look(seconds);

    CString open(options.GetAppOptionString("open", ""));
    open.Replace("+", " ");
    net = new CNetSubSystem(0, 0, 0, 0, "wifi-test", NetDeviceTypeWLAN);
    if (!net->Initialize(FALSE)) say("the network does not start");
    if (!open.GetLength()) (new CWPASupplicant("SD:/wpa_supplicant.conf"))->Initialize();
    new Echo(0);
    new Status(&serial);
    for (;; scheduler.Sleep(3))                                // no wpa_supplicant looks after an open network
        if (open.GetLength() && !chip->IsLinkUp()) say("join \"%s\": %s", (const char *)open, chip->JoinOpenNet(open) ? "yes" : "no");
}
