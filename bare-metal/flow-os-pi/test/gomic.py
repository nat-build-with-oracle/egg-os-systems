#!/usr/bin/env python3
"""The emulated USB microphone (tools/qemu/new/hw/usb/dev-gomic.c) without a Pi: here the test itself is the driver.

  gomic.py                  in the tool box, takes some seconds. QEMU=... for another QEMU than the installed one

No processor runs. The test writes the registers and rings of QEMU's USB controller through QEMU's own test port (qtest), and time goes on
only when it says so. So a busy computer changes nothing here, and what happens when QEMU is late can be made at will.
It ends with 0 only if every line says ok."""
import base64, ctypes, json, os, random, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time

RATES = 8000, 11025, 16000, 22050, 32000, 44100, 48000
MIC = {"driver": "usb-gomic", "id": "mic", "bus": "xhci.0", "port": "1", "chardev": "ear"}
prctl = ctypes.CDLL(None).prctl
failed = 0

# What a real Go Mic says of itself, read with libusb
DEVICE = bytes.fromhex("12 01 1001 00 00 00 10 a017 0503 0902 01 02 00 01")
CONFIGURATION = bytes.fromhex("""09021d010401008032
    090400000001010000 0a240100016600020102 0c2402010101000203000000 0c2402020102000203000000 092403030103000500 092403040101000800
        0a240605090101020200 0a240606020101020200 0a240607020101000000 07240508010600 0d240409020107020300000000
    090401000001020000 090401010101020000 07240101010100
        1d240201020210 07 401f00 112b00 803e00 225600 007d00 44ac00 80bb00 0905010dc400010000 07250101000000
    090402000001020000 090402010101020000 07240104010100
        1d240201020210 07 401f00 112b00 803e00 225600 007d00 44ac00 80bb00 0905820dc400010000 07250101000000
    090403000103000000 092100010001222e00 07058703100001""")
REPORTS = bytes.fromhex("""050c 0901 a101 8501 1500 2501 09e9 09ea 7501 9502 8142 0900 9506 8106
    06ff07 0901 7508 950e 8106 0900 950f 9102 c0""")


def say(good, text):
    global failed
    failed += not good
    print(("ok     " if good else "FAILED ") + text, flush=True)


# ---- the driver. Numbers and layouts are those of the xHCI specification, chapters 5 and 6

RAM, PCI, CONTROLLER = 0x41000000, 0x3f000000, 0x10000000      # of QEMU's board "virt". The last one is where we put the registers
NORMAL, SETUP, DATA, STATUS, ISOCHRONOUS, LINK = 1, 2, 3, 4, 5, 6
ENABLE_SLOT, DISABLE_SLOT, ADDRESS_DEVICE, CONFIGURE_ENDPOINT, RESET_ENDPOINT, SET_DEQUEUE = 9, 10, 11, 12, 14, 16
DONE, REFUSED, SHORT, NONE_LEFT = 1, 6, 13, (14, 15)           # how a transfer ended; the last two are only news about an empty ring
TELL, IN, EVENTS = 0x20, 1 << 16, 4096
SPEAKER, SOUND, BUTTONS = 2, 5, 15                             # endpoints 0x01, 0x82 and 0x87 as the controller counts them


class Ring:
    """Orders for the controller. The last place is a link back to the first"""
    def __init__(self, usb, size=2048):
        self.usb, self.size, self.at, self.turn, self.first = usb, size, 0, 1, usb.memory(size * 16)

    def put(self, orders):                                     # (parameter, status, control) each. Returns their addresses
        where = []
        while orders:
            n, here = self.size - 1 - self.at, self.first + self.at * 16
            data = b"".join(struct.pack("<QII", a, b, c | self.turn) for a, b, c in orders[:n])
            where += range(here, here + len(data), 16)
            self.at, orders = self.at + len(orders[:n]), orders[n:]
            if self.at == self.size - 1:
                data += struct.pack("<QII", self.first, 0, LINK << 10 | 2 | self.turn)
                self.at, self.turn = 0, self.turn ^ 1
            self.usb.write(here, data)
        return where


class Usb:
    """QEMU: a USB controller and the microphone in its first socket"""
    def __init__(self, **options):
        Usb.last, self.folder, self.socket = self, tempfile.mkdtemp(), None
        with open(f"{self.folder}/log", "w") as log:
            self.log = open(log.name, errors="replace")
            self.qemu = subprocess.Popen([os.environ.get("QEMU", "qemu-system-aarch64"), *"""-M virt,highmem=off -m 64 -nodefaults
                -display none -accel qtest -qtest unix:qtest.sock,server=on,wait=off -qtest-log none -qmp unix:qmp.sock,server=on,wait=off
                -device qemu-xhci,id=xhci,msi=off,msix=off -chardev socket,id=ear,path=mic.sock,server=on,wait=off""".split(),
                "-device", ",".join(f"{k}={v}" for k, v in {**MIC, **options}.items())], cwd=self.folder, stdout=log, stderr=log,
                preexec_fn=lambda: prctl(1, signal.SIGKILL))   # it ends when we end
        self.port = self.connect("qtest.sock")
        self.answers, self.visitor = self.port.makefile("rb"), self.connect("qmp.sock").makefile("rw")
        self.visitor.readline()
        self.qmp("qmp_capabilities")
        self.start()

    def connect(self, name):
        end = time.time() + 20
        while True:
            s = socket.socket(socket.AF_UNIX)
            try:
                s.connect(f"{self.folder}/{name}")
                return s
            except OSError:
                if self.qemu.poll() is not None or time.time() > end:
                    raise RuntimeError(f"no {name}") from None
                time.sleep(0.01)

    def qmp(self, command, **arguments):                       # news can come before the greeting, if it is said while we connect
        self.visitor.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.visitor.flush()
        while not {"return", "error"} & set(answer := json.loads(self.visitor.readline())):
            pass
        if "error" in answer:
            raise ValueError(answer["error"]["desc"])
        return answer["return"]

    def get(self, *names):
        values = [self.qmp("qom-get", path="/machine/peripheral/mic", property=n) for n in names]
        return values if len(names) > 1 else values[0]

    def set(self, name, value): self.qmp("qom-set", path="/machine/peripheral/mic", property=name, value=value)

    def ask(self, order):
        self.port.sendall(order.encode() + b"\n")
        answer = self.answers.readline()
        if not answer.startswith(b"OK"):
            raise RuntimeError(f"QEMU, {order[:60]}: {answer}")
        return answer[3:].strip().decode()

    def write(self, at, data): self.ask(f"b64write {at:#x} {len(data):#x} {base64.b64encode(data).decode()}")
    def read(self, at, n): return base64.b64decode(self.ask(f"b64read {at:#x} {n:#x}"))
    def put(self, register, value): self.ask(f"writel {register:#x} {value:#x}")
    def put_address(self, register, value): self.ask(f"writeq {register:#x} {value:#x}")
    def look(self, register): return int(self.ask(f"readl {register:#x}"), 0)
    def wait(self, ms): self.ask(f"clock_step {ms * 1000000}")

    def memory(self, size):                                    # a new, empty piece of the guest's memory
        at, self.free = self.free, self.free + (size + 4095 & ~4095)
        self.ask(f"memset {at:#x} {size:#x} 0")
        return at

    def start(self):                                           # after power on and after a reset
        self.free, self.others, self.event, self.turn = RAM, [], 0, 1
        pci = next(a for a in range(PCI, PCI + (32 << 15), 1 << 15) if self.look(a + 8) >> 8 == 0x0c0330)
        self.put(pci + 0x10, CONTROLLER)
        self.put(pci + 4, 6)
        self.op, self.bells, news = (CONTROLLER + (self.look(CONTROLLER + a) & m) for a, m in ((0, 0xff), (0x14, ~3), (0x18, ~31)))
        self.contexts, self.commands, self.events_at, table = self.memory(4096), Ring(self), self.memory(EVENTS * 16), self.memory(64)
        self.write(table, struct.pack("<QII", self.events_at, EVENTS, 0))
        self.done = news + 0x38
        self.put(self.op, 2)                                   # reset
        self.put(self.op + 0x38, 8)                            # room for 8 devices
        self.put(news + 0x28, 1)                               # one piece of memory for its news
        for register, value in ((self.op + 0x30, self.contexts), (self.op + 0x18, self.commands.first | 1), (self.done, self.events_at),
                                (news + 0x30, table)):
            self.put_address(register, value)
        self.put(self.op, 1)                                   # go

    def events(self):
        """(kind, address of the order, how it ended, bytes that did not come, slot, endpoint) each"""
        new, self.others = self.others, []
        while True:
            n = min(256, EVENTS - self.event)
            data = self.read(self.events_at + self.event * 16, n * 16)
            k = next((i for i in range(n) if data[i * 16 + 12] & 1 != self.turn), n)
            new += [(c >> 10 & 63, a, b >> 24, b & 0xffffff, c >> 24, c >> 16 & 31)
                    for a, b, c in struct.iter_unpack("<QII", data[:k * 16])]
            self.event += k
            if self.event == EVENTS:
                self.event, self.turn = 0, self.turn ^ 1
            if k < n:
                self.put_address(self.done, self.events_at + self.event * 16 | 8)
                return new

    def command(self, kind, parameter=0, control=0):
        at, = self.commands.put([(parameter, 0, kind << 10 | control)])
        self.put(self.bells, 0)
        news = self.events()
        done = next(e for e in news if e[:2] == (33, at))
        assert done[2] == DONE, f"command {kind}: {done}"
        self.others = [e for e in news if e is not done]
        return done[4]

    def speak(self, data):
        if not self.socket:
            self.socket = self.connect("mic.sock")
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 1 << 20)
        self.socket.sendall(data)

    def speak_while_late(self, data, late, last=False):
        """The sound arrives while QEMU stands still. Then come rounds of its main loop, one for each number in late, and in each so many ms
        pass. QEMU reads 1024 bytes of its test port in a round, and 4096 of the microphone's socket: hence the long orders"""
        os.kill(self.qemu.pid, signal.SIGSTOP)
        self.speak(data)
        if last:
            self.socket.shutdown(socket.SHUT_WR)
        self.port.sendall(b"".join((b"clock_step %d" % (ms * 1000000) if ms else b"readl %d" % self.op).ljust(1023) + b"\n" for ms in late))
        os.kill(self.qemu.pid, signal.SIGCONT)
        assert all([self.answers.readline().startswith(b"OK") for _ in late])

    def end(self):                                             # of the sound: QEMU hangs up when it has read the last of it
        self.socket.shutdown(socket.SHUT_WR)
        self.socket.recv(1)
        self.socket = None

    def waits(self, frames):                                   # until so many wait in the microphone and QEMU has seen that this was all
        end = time.time() + 20
        while (n := self.get("waiting")) != frames:
            assert time.time() < end, f"{n} frames wait, not {frames}"
        for _ in range(4):
            self.look(self.op)

    def off(self):
        self.qmp("quit")
        code = self.qemu.wait(20)
        assert not code, f"QEMU ended with {code}"
        shutil.rmtree(self.folder)


class Microphone:
    """What a driver does with it"""
    def __init__(self, usb, configured=True):
        self.usb, self.rings = usb, {}
        usb.put(usb.op + 0x400, 0x210)                         # resets the first socket
        self.slot = usb.command(ENABLE_SLOT)
        self.input, self.data = usb.memory(4096), usb.memory(4096)
        usb.write(usb.contexts + self.slot * 8, struct.pack("<Q", usb.memory(4096)))
        self.endpoint(1, 4, 16, ADDRESS_DEVICE)
        if configured:
            self.configure()

    def configure(self): return self.request(0x00, 9, 1), self.request(0x01, 11, 1, 2)

    def endpoint(self, number, kind, size, command=CONFIGURE_ENDPOINT):            # kind: 1 to it, 4 control, 5 from it, 7 reports
        self.rings[number] = Ring(self.usb)
        context = bytearray(4096)
        struct.pack_into("<II", context, 0, 0, 1 | 1 << number)
        struct.pack_into("<II", context, 32, 31 << 27 | 1 << 20, 1 << 16)
        struct.pack_into("<IIQ", context, 32 + 32 * number, 3 << 16, size << 16 | kind << 3 | 6, self.rings[number].first | 1)
        self.usb.write(self.input, bytes(context))
        self.usb.command(command, self.input, self.slot << 24)

    def order(self, number, orders):
        where = self.rings[number].put(orders)
        self.usb.put(self.usb.bells + 4 * self.slot, number)
        return where

    def came(self, number):                                    # {address of the order: (how it ended, bytes that did not come)}
        news, mine = self.usb.events(), (32, self.slot, number)
        self.usb.others = [e for e in news if (e[0], *e[4:]) != mine]
        return {e[1]: e[2:4] for e in news if (e[0], *e[4:]) == mine and e[2] not in NONE_LEFT}

    def request(self, kind, request, value=0, index=0, data=0):
        """data: what to send, or how many bytes are wanted. Returns the answer, or None if the microphone refuses"""
        n, inward = data if isinstance(data, int) else len(data), kind >> 7
        orders = [(kind | request << 8 | value << 16 | index << 32 | n << 48, 8, SETUP << 10 | 0x40 | (2 + inward << 16 if n else 0))]
        if n:
            self.usb.write(self.data, bytes(n) if inward else data)
            orders.append((self.data, n, DATA << 10 | TELL | IN * inward))
        where = self.order(1, orders + [(0, 0, STATUS << 10 | TELL | (0 if inward and n else IN))])
        came, ring = self.came(1), self.rings[1]
        if any(how == REFUSED for how, _ in came.values()):
            self.usb.command(RESET_ENDPOINT, 0, self.slot << 24 | 1 << 16)
            self.usb.command(SET_DEQUEUE, ring.first + ring.at * 16 | ring.turn, self.slot << 24 | 1 << 16)
            return None
        assert came[where[-1]][0] == DONE, came
        return self.usb.read(self.data, n - came[where[1]][1]) if inward and n else b""

    def want(self, n, room=196):                               # packets of sound, one for each of the next n milliseconds
        if SOUND not in self.rings:
            self.endpoint(SOUND, 5, 196)
            self.packets, self.asked, self.places = self.usb.memory(2048 * 256), 0, {}
        at = [self.packets + (self.asked + i) % 2048 * 256 for i in range(n)]
        self.asked += n
        self.places.update(zip(self.order(SOUND, [(a, room, ISOCHRONOUS << 10 | 1 << 31 | TELL) for a in at]), [(a, room) for a in at]))

    def got(self):                                             # the packets that have come; None: nobody answered
        came = [(*self.places.pop(order), *how) for order, how in self.came(SOUND).items()] or [(self.packets, 0, 0, 0)]
        first, last = min(came)[0], max(came)[0]
        memory = self.usb.read(first, last - first + 256)
        return [memory[at - first:][:room - missing] if how in (DONE, SHORT) else None for at, room, how, missing in came if how]

    def hear(self, ms, room=196):
        self.want(ms, room)
        self.usb.wait(ms + 2)
        packets = self.got()
        assert len(packets) == ms, f"{len(packets)} packets in {ms} ms"
        return packets

    def rate(self, hz, endpoint=0x82): return self.request(0x22, 1, 0x100, endpoint, hz.to_bytes(3, "little"))


def plugged(**options):
    usb = Usb(**options)
    return usb, Microphone(usb)


def frames(first, n):                                          # a sound without silence in it, and left is not right
    return b"".join(struct.pack("<hh", i % 32767 + 1, -(i % 32767) - 2) for i in range(first, first + n))


def refused(f, *arguments, **more):
    try:
        f(*arguments, **more)
        return False
    except ValueError:
        return True


# ---- the tests

def descriptors():
    usb, mic = plugged()
    say(mic.request(0x80, 6, 0x100, 0, 255) == DEVICE and mic.request(0x80, 6, 0x200, 0, 4096) == CONFIGURATION
        and mic.request(0x81, 6, 0x2200, 3, 255) == REPORTS and mic.request(0x81, 6, 0x2100, 3, 255) == CONFIGURATION[-16:-7],
        f"what it says of itself is what a real one says: {len(DEVICE)}, {len(CONFIGURATION)} and {len(REPORTS)} bytes")
    words = [mic.request(0x80, 6, 0x300 + i, 0x409, 255) for i in range(3)]
    say(words == [b"\4\3\x09\4"] + [bytes([2 + 2 * len(w), 3]) + w.encode("utf-16-le") for w in ("Samson Technologies", "Samson Go Mic")]
        and [mic.request(0x80, 6, v, 0x409, 255) for v in (0x303, 0x3ee, 0xf00)] == [None] * 3,
        "two strings, in English; not a third one, and no descriptors of a later USB")
    short = [mic.request(0x80, 6, 0x200, 0, n) for n in (1, 2, 8, 9, 64, 284, 285, 286)]
    say(short == [CONFIGURATION[:n] for n in (1, 2, 8, 9, 64, 284, 285, 286)], "asked for less, it says less")

    tries = ((0x100, 0x600, 1), (0x201, 0x600, 2), (0x100, 0x82, 3), (1, 0, 0), (0, 0, 0),
             (0x2200, 3, 1), (0x101, 3, 1), (0x201, 3, 16), (0, 3, 1))
    def takes(kind, request):
        return any(mic.request(kind, request, value, index, max(n, 1) if kind & 0x80 else bytes(n)) is not None
                   for value, index, n in tries)
    taken = {kind << 8 | request for kind in (0, 1, 2, 3, 0x20, 0x21, 0x22, 0x40, 0x41, 0x80, 0x81, 0x82, 0xa0, 0xa1, 0xa2, 0xc0, 0xc1)
             for request in (*range(16), *range(0x80, 0x88), ord("Q"), 0xff)
             if (kind, request) != (0, 5) and takes(kind, request)}        # an address: that is for the controller to say
    known = {0x0009, 0x010b, 0x0201, 0x2101, 0x2109, 0x210a, 0x2201, 0x8000, 0x8006, 0x8008, 0x8100, 0x8106, 0x810a, 0x8200, 0xa101, 0xa102,
             0xa181, 0xa182, 0xa183, 0xa184, 0xa281, 0xa282, 0xa283}
    say(taken == known, f"it takes {len(taken)} kinds of requests and refuses all others"
        + (f": {[hex(x) for x in taken ^ known]} should be otherwise" if taken != known else ""))
    usb.off()


def units():
    usb, mic = plugged()
    SET, GET, MIN, MAX, STEP, on, off, wrong = 1, 0x81, 0x82, 0x83, 0x84, b"\1", b"\0", []
    def dB(*v): return struct.pack(f"<{len(v)}h", *(-32768 if x is None else round(x * 256) for x in v))
    def ask(unit, *rows):                                      # (what, value, bytes to send or how many are wanted, the answer)
        for what, value, data, answer in rows:
            got = mic.request(0x21 if isinstance(data, bytes) else 0xa1, what, value, unit << 8, data)
            if got != answer:
                wrong.append(f"; unit {unit}, {what:#x} {value:#x} {data}: {got}, not {answer}")

    for unit in (6, 5):                                        # the microphone, the headphones
        ask(unit, (SET, 0x100, on, b""), (GET, 0x100, 1, on), (GET, 0x1ff, 1, on), (MIN, 0x100, 1, None), (GET, 0x101, 1, None),
            (SET, 0x100, b"\0\0", None),
            (SET, 0x201, dB(-10.3), b""), (GET, 0x201, 2, dB(-10.5)), (GET, 0x202, 2, dB(0)), (SET, 0x202, dB(-90), b""),
            (GET, 0x202, 2, dB(-60)), (SET, 0x202, dB(100), b""), (GET, 0x2ff, 4, dB(-10.5, 20)), (GET, 0x2ff, 2, dB(-10.5)),
            (SET, 0x2ff, dB(None, 3), b""), (GET, 0x2ff, 9, dB(None, 3)),
            (MIN, 0x201, 2, dB(-60)), (MAX, 0x202, 2, dB(20)), (STEP, 0x201, 2, dB(0.5)),
            (SET, 0x2ff, dB(1), None), (SET, 0x201, dB(1, 1), None), (SET, 0x203, dB(1), None), (GET, 0x200, 2, None),
            (GET, 0x203, 2, None), (GET, 0x300, 1, None), (2, 0x201, dB(1), None))
    seen = usb.get("mute", "volume-left", "volume-right")
    say(not wrong and seen == [True, -32768, 768], "mute and volume: it takes the closest that it has" + "".join(wrong))
    ask(6, (SET, 0x100, off, b""), (SET, 0x2ff, dB(0, 0), b""))
    ask(5, (SET, 0x100, on, b""), (SET, 0x2ff, dB(-10, 10), b""))
    ask(7, (SET, 0x100, on, b""), (GET, 0x100, 1, on), (GET, 0x201, 2, None))
    usb.speak(frames(0, 480)), usb.waits(480)
    say(not wrong and b"".join(mic.hear(10)) == frames(0, 480), "those of the headphones change nothing of what the microphone hears")
    ask(8, (GET, 0, 1, on), (MAX, 0, 1, on), (SET, 0, on, b""), (SET, 0, b"\2", b""), (GET, 0, 1, on), (SET, 0, b"\1\0", None),
        (GET, 1, 1, None))
    ask(9, (GET, 0, 99, dB(0, None, None, 0) * 2), (GET, 0x101, 2, dB(0)), (GET, 0x102, 2, dB(None)), (GET, 0x302, 2, dB(None)),
        (GET, 0x402, 2, dB(0)), (GET, 0x501, 2, None), (GET, 0x103, 2, None), (MIN, 0x101, 2, None), (SET, 0x101, dB(0), None))
    for unit in (0, 1, 2, 3, 4, 10, 255):
        ask(unit, (GET, 0x100, 1, None))
    say(not wrong, "the selector has one place, the mixer keeps left and right apart, and there are no other units" + "".join(wrong))
    idle = [mic.request(0x21, 10, 0, 3), mic.request(0x21, 10, 1, 3), mic.request(0xa1, 2, 0, 3, 1), mic.request(0x21, 10, 0x400, 3)]
    say(idle == [b"", b"", off, None], "the buttons report only when something has changed, and refuse to do it again and again")
    usb.off()


def configuration():
    usb = Usb()
    mic = Microphone(usb, configured=False)
    def status(endpoint): return mic.request(0x82, 0, 0, endpoint, 2)
    say(mic.request(0x01, 11, 1, 2) is None and status(0x87) is None and status(0) == b"\0\0",
        "not configured: nothing is there but endpoint 0")
    mic.configure()
    others = [mic.request(0x00, 9, n) for n in (2, 3, 0x100, 0x101, 0xffff)]
    say(others == [None] * 5 and mic.request(0x80, 8, 0, 0, 1) == mic.request(0x81, 10, 0, 2, 1) == b"\1",
        "it has one configuration. Asked for another one it refuses, and goes on as it was")
    say(mic.request(0x00, 3, 1) is None and mic.request(0x80, 0, 0, 0, 2) == b"\0\0",
        "it cannot wake the computer up, as its descriptors say")
    say(status(0x82) == status(0x87) == b"\0\0" and status(1) is None, "configured: only the endpoints that are switched on have a status")
    sound = frames(0, 960)
    usb.speak(sound), usb.waits(960)
    first = mic.hear(5)
    mic.request(0x01, 11, 0, 2)
    nobody = mic.hear(5)
    mic.request(0x01, 11, 1, 2)
    say(nobody == [None] * 5 and b"".join(first + mic.hear(15)) == sound,
        "switched off and on again in the middle of a sound: nothing of it is lost")
    mic.rate(44100), mic.hear(5), mic.request(0x01, 11, 0, 2), mic.request(0x01, 11, 1, 2)
    say([len(p) // 4 for p in mic.hear(20)] == ([44] * 9 + [45]) * 2, "44100 Hz: from the beginning, each tenth packet has the 45th frame")
    usb.off()


def rate(hz):
    good, sizes = True, set()
    for buffer, step in ((200, 100), (1, 1)):                  # with room for a single millisecond QEMU has to read again after each packet
        usb, mic = plugged(buffer=buffer)
        mic.rate(hz)
        sound, got = frames(0, hz // 4), []
        usb.speak(sound)
        for _ in range(200 // step):
            usb.waits(min(-(-hz * buffer // 1000), (len(sound) - len(b"".join(got))) // 4))
            got += mic.hear(step)
        sizes |= {len(p) / 4 for p in got}
        good &= b"".join(got) == sound[:len(b"".join(got))] and not usb.get("silence") and usb.get("rate") == hz
        usb.off()
    say(good and sizes == {hz // 1000, -(-hz // 1000)}, f"{hz} Hz, with room for 200 ms and for 1 ms: "
        f"{' or '.join(f'{n:g}' for n in sorted(sizes))} frames in a packet, and none is lost, doubled or silent")


def clock():
    usb, mic = plugged()
    nearest = [(mic.rate(n), usb.get("rate"))[1] for n in (0, 9512, 9513, 46049, 46051, 96000, 0xffffff)]
    say(nearest == [8000, 8000, 11025, 44100, 48000, 48000, 48000], "asked for a rate that it does not have, it takes the nearest one")
    mic.rate(8000, 0x01), mic.rate(44100)
    asked = [int.from_bytes(mic.request(0xa2, request, 0x100, endpoint, 3), "little")
             for endpoint in (0x82, 0x01) for request in (0x81, 0x82, 0x83)]
    say(asked == [44100, 8000, 48000, 8000, 8000, 48000], "what it records and what it plays have a rate each")
    noise, at, wrong = random.Random(1).randbytes(44100 * 4 * 60), 0, False
    threading.Thread(target=usb.speak, args=(noise,), daemon=True).start()
    while at < len(noise) and not wrong:
        usb.waits(min(8820, (len(noise) - at) // 4))
        new = b"".join(mic.hear(100))
        wrong, at = noise[at:at + len(new)] != new, at + len(new)
    say(not wrong, f"noise at 44100 Hz: {f'wrong after {at // 176} ms' if wrong else 'every sample is right for a minute'}")
    usb.off()

    usb, mic = plugged(drift=1000)
    heard, sound = [], frames(0, 96000)
    threading.Thread(target=usb.speak, args=(sound,), daemon=True).start()
    for drift in (1000, -1000):
        usb.set("drift", drift)
        for _ in range(9):
            usb.waits(9600)
            heard += mic.hear(100)
    n = [sum(map(len, part)) // 4 for part in (heard[:900], heard[900:])]
    say(n == [43243, 43157] and b"".join(heard) == sound[:sum(n) * 4] and {len(p) for p in heard} == {188, 192, 196},
        f"a clock that is 0.1 % too fast, then too slow: {n[0]} and {n[1]} frames in 0.9 s, and none is lost or doubled")
    usb.off()


def others():
    usb, mic = plugged(channels=1, rates="16000:44100")
    about, i, control, lengths = mic.request(0x80, 6, 0x200, 0, 4096), 0, None, [0]
    while i < len(about):
        if about[i + 1] == 4:                                  # an interface begins
            control = about[i + 2] == 0
        elif control and about[i + 1] == 0x24:
            lengths.append(about[i])
        i += about[i]
    header = about.index(b"\x0a\x24\x01")
    say(i == len(about) == int.from_bytes(about[2:4], "little") and sum(lengths) == int.from_bytes(about[header + 5:header + 7], "little")
        and bytes.fromhex("0e240201010210 02 803e00 44ac00 0905820d620001 0000") in about,
        "another microphone, one channel and two rates: so it says")
    usb.speak(b"\1\2" * 101 + b"\3"), usb.end()               # this one stops in the middle of a sample
    sound = b"".join(struct.pack("<h", i % 32767 + 1) for i in range(4000))
    usb.speak(sound), usb.waits(4101)
    heard = b"".join(mic.hear(50))
    say(usb.get("rate") == 44100 and len(heard) == 2205 * 2 and heard[202:] == sound[:len(heard) - 202], "it is heard, one sample a frame")
    quiet = mic.request(0x21, 1, 0x200, 0x600, struct.pack("<h", -5120)), mic.request(0x21, 1, 0x201, 0x600, b"\0\0")
    some = struct.unpack("<44h", mic.hear(1)[0])
    say(quiet == (b"", None) and all(abs(v - (2105 + i) / 10) < 0.6 for i, v in enumerate(some)),
        "its volume belongs to the whole, not to a channel")
    usb.off()


def speaker():
    usb, mic = plugged()
    say(not usb.get("streaming"), "streaming: nobody listens yet")
    mic.hear(10), usb.wait(400)
    late = usb.get("streaming")
    usb.wait(200)
    say(late and not usb.get("streaming"), "streaming: somebody listens, until half a second after the last packet")
    mic.endpoint(SPEAKER, 1, 196)
    def play():
        mic.order(SPEAKER, [(mic.data, n, ISOCHRONOUS << 10 | 1 << 31 | TELL) for n in (192, 196, 0, 192)]), usb.wait(6)
        return [how for how, _ in mic.came(SPEAKER).values()]
    off, _, on = play(), mic.request(0x01, 11, 1, 1), play()
    say(DONE not in off and on == [DONE] * 4 and usb.get("played") == 145,
        "it takes what the computer plays when that is switched on, and only then")
    usb.off()


def lateness():
    r, whole = random.Random(1), 0
    usb, mic = plugged()
    for i in range(30):
        sound, late = frames(9600 * i, r.choice((9600, 4800, 2000, 1025))), []
        while sum(late) < 240 and len(late) < 12:
            late.append(min(r.randrange(1, 100), 240 - sum(late)))
        mic.want(sum(late))
        usb.speak_while_late(sound, late + [0] * 14)           # by now all of it has been read
        whole += sound in b"".join(mic.got() + mic.hear(250))
    say(whole == 30, f"QEMU is late, up to 100 ms and again and again, while a sound begins: {whole} of 30 come in one piece")
    usb.speak_while_late(sound[:1920], [0] * 14, last=True)
    say(b"".join(mic.hear(10)) == sound[:1920], "a short sound, and the sender hangs up: it begins at once")
    usb.off()

    def begins(late, **options):                               # 200 ms are there, and QEMU reads 21 of them in a round
        usb, mic = plugged(**options)
        mic.want(1000)
        usb.speak_while_late(frames(0, 9600), [late] * 14)
        heard = [i for i, p in enumerate(mic.got()) if any(p)]
        usb.off()
        return heard[0]
    silent = begins(60)
    say(250 <= silent < 500, f"QEMU needs 60 ms for each piece of it: it begins after {silent} ms, not after the last piece")
    silent = begins(10, latency=60)
    say(silent < 50, f"a live source (latency=60) is not held back until all of it is there: heard after {silent} ms")


def latency():
    usb, mic = plugged()
    usb.speak(frames(0, 9600)), usb.waits(9600)
    usb.set("latency", 60)
    usb.waits(2880)
    say(usb.get("dropped") == 6720 and b"".join(mic.hear(60)) == frames(6720, 2880),
        "latency=60: of 200 ms that wait the oldest 140 are dropped")
    for i in range(20):
        usb.speak(frames(9600 + 480 * i, 480))
    usb.waits(2880)
    say(b"".join(mic.hear(60)) == frames(9600 + 6720, 2880), "a sender that is too fast never has to wait, and the newest is heard")
    usb.set("latency", 0)
    usb.speak(frames(0, 19200)), usb.waits(9600)
    say(usb.get("dropped") == 2 * 6720 and b"".join(mic.hear(100)) == frames(0, 4800), "latency=0: nothing is dropped, the sender waits")
    usb.off()
    usb, mic = plugged(buffer=20, latency=60)
    usb.speak(frames(0, 4800)), usb.waits(2880)
    say(usb.get("dropped") == 1920 and b"".join(mic.hear(60)) == frames(1920, 2880), "with less buffer than latency, latency counts")
    usb.off()


def loudness():
    usb, mic = plugged()
    sound = random.Random(2).randbytes(48 * 4 * 10)
    samples = struct.unpack("<960h", sound)

    def heard(mute=0, left=0, right=0):
        mic.request(0x21, 1, 0x100, 0x600, bytes([mute])), mic.request(0x21, 1, 0x2ff, 0x600, struct.pack("<hh", left, right))
        usb.speak(sound), usb.waits(480)
        got = b"".join(mic.hear(10))
        asked = usb.get("mute", "volume-left", "volume-right") == [bool(mute), left, right]
        louder = (0 if v == -32768 else 10 ** (v / 256 / 20) for v in (left, right))
        factor = next(louder), next(louder)
        want = [0 if mute else min(max(s * factor[i % 2], -32768), 32767) for i, s in enumerate(samples)]
        near = all(abs(a - b) <= 0.76 for a, b in zip(want, struct.unpack("<960h", got)))
        return asked and near and (left or right or mute or got == sound)
    say(heard(), "0 dB, as it is after a reset: every sample comes unchanged")
    say(all(heard(0, *v) for v in ((-1536, 0), (0, 2560), (-15360, 5120), (-128, 128), (-32768, 0))),
        "louder and quieter, left and right on their own")
    say(heard(1) and heard(), "muted: silence, and then it is back")
    asked = [mic.request(0xa1, request, 0x2ff, 0x600, 4) for request in (0x82, 0x83, 0x84)]
    say(asked == [struct.pack("<hh", v, v) for v in (-15360, 5120, 128)], "its volume goes from -60 to 20 dB in steps of 0.5")
    say(usb.get("frames", "silence", "cut") == [480 * 8, 0, 0], "it has counted all of that, and no silence")
    say([len(p) for p in mic.hear(4, room=180)] == [180] * 4 and usb.get("cut") == 4, "with too little room for a packet it says so: cut")
    mic.rate(44100)
    usb.speak(frames(0, 2000)), usb.waits(2000)
    got = mic.hear(10, room=176) + mic.hear(10)                # of ten packets one has 45 frames
    say(sorted(map(len, got)) == [176] * 18 + [180] * 2 and b"".join(got) == frames(0, 882) and usb.get("cut") == 5,
        "44100 Hz, with room for 44 frames: the 45th comes with a later packet")
    usb.off()


def senders():
    usb, mic = plugged(buffer=1000)
    good = True
    for n in range(4):
        first, second = frames(0, 480), frames(5000, 480)
        usb.speak(first + b"\x55" * n), usb.end(), usb.speak(second), usb.end()
        usb.waits(960)
        good &= b"".join(mic.hear(20)) == first + second
    say(good, "a sender stops in the middle of a frame: the next one begins on the left all the same")
    good, sound = True, frames(0, 960)
    for n in range(4):
        usb.speak(sound[:1920 + n]), usb.waits(480)
        first = b"".join(mic.hear(15))
        usb.speak(sound[1920 + n:]), usb.waits(480)
        good &= first + b"".join(mic.hear(15)) == sound[:1920] + bytes(960) + sound[1920:] + bytes(960)
    say(good and usb.get("silence") == 8 * 240, "or it only pauses there: silence, which is counted, until the frame is complete")
    noise, r, at = random.Random(3).randbytes(3000000), random.Random(4), 0

    def send():
        i = 0
        while i < len(noise):
            n = r.choice((1, 2, 3, 5, 4095, 4097, r.randrange(1, 60000)))
            usb.speak(noise[i:i + n])
            i += n
    threading.Thread(target=send, daemon=True).start()
    good = True
    while at < len(noise) and good:
        usb.waits(min(48000, (len(noise) - at) // 4))
        new = b"".join(mic.hear(200))
        good, at = noise[at:at + len(new)] == new[:len(noise) - at], at + len(new)
    say(good, "3 MB in pieces of odd sizes, more than its memory holds: every sample is right")
    usb.off()


def unplugged():
    usb, mic = plugged()
    for i in range(30):
        mic.endpoint(BUTTONS, 7, 16), mic.order(BUTTONS, [(mic.data, 16, NORMAL << 10 | TELL)] * 4)
        mic.endpoint(SPEAKER, 1, 196), mic.order(SPEAKER, [(mic.data, 192, ISOCHRONOUS << 10 | 1 << 31 | TELL)] * 30)
        mic.want(50)
        usb.speak(frames(0, 1000))
        usb.wait(5 + i % 3)
        usb.qmp("device_del", id="mic")
        usb.wait(2)
        usb.qmp("device_add", **MIC)
        if i % 2:                                              # every second time the driver has not noticed it yet
            usb.put(usb.bells + 4 * mic.slot, SOUND), usb.wait(2)
        usb.command(DISABLE_SLOT, 0, mic.slot << 24)
        if i % 5 == 4:                                         # and the whole computer starts again
            usb.qmp("system_reset"), usb.start()
        mic = Microphone(usb)
    usb.set("latency", 1), usb.end(), usb.set("latency", 0), mic.hear(2)           # what is left of all that
    usb.speak(frames(7, 4800)), usb.waits(4800)
    say(b"".join(mic.hear(100)) == frames(7, 4800),
        "30 times pulled out and plugged in again while sound, reports and playback are under way: it works")
    bad = ({"buffer": 0}, {"buffer": 10001}, {"buffer": "200"}, {"channels": 3}, {"rates": "1"}, {"latency": 10001}, {"drift": 1.5},
           {"chardev": "no"})
    usb.qmp("device_del", id="mic")
    say(all(refused(usb.qmp, "device_add", **{**MIC, **b}) for b in bad) and not usb.qmp("device_add", **MIC),
        "wrong options are refused, right ones are taken")
    wrong = [("latency", v) for v in (-1, 10001, "60", 6.5, True, None)]
    wrong += [("drift", 10001), ("volume-up", 1), ("rate", 48000), ("buffer", 100)]
    say(all(refused(usb.set, *w) for w in wrong)
        and usb.get("latency", "drift", "volume-up", "rate", "buffer") == [0, 0, False, 48000, 200],
        "so are wrong values while it runs, and they change nothing")
    usb.off()


def restarted():
    usb, mic = plugged()
    usb.speak(frames(0, 4800)), usb.waits(4800)
    mic.rate(8000), mic.request(0x21, 1, 0x100, 0x600, b"\1"), mic.request(0x21, 1, 0x201, 0x600, b"\0\xf0")
    mic.want(50), usb.wait(12)
    heard = 4800 - usb.get("waiting")
    usb.qmp("system_reset"), usb.start()
    mic = Microphone(usb, configured=False)
    new = usb.get("rate", "mute", "volume-left") == [48000, False, 0] and mic.request(0x80, 8, 0, 0, 1) == b"\0"
    say(new and mic.configure() == (b"", b"") and 0 < heard < 200 and b"".join(mic.hear(50)) == frames(heard, 2400),
        "the computer starts again while it listens: nothing is set any more, and the sound goes on where it was")
    usb.off()


def buttons():
    usb, mic = plugged()
    mic.endpoint(BUTTONS, 7, 16)
    place = {}
    def fetch(n):
        new = [mic.data + 1024 + 16 * i for i in range(n)]
        place.update(zip(mic.order(BUTTONS, [(at, 16, NORMAL << 10 | TELL) for at in new]), new))
    def reports(): return [usb.read(place[order], 16) for order in mic.came(BUTTONS)]
    def held(*states): return [bytes([1, state]) + bytes(14) for state in states]

    fetch(8), usb.wait(50)
    quiet, out = not reports(), []
    for name, down in (("volume-up", True), ("volume-down", True), ("volume-up", False), ("volume-up", False), ("volume-down", False)):
        usb.set(name, down), usb.wait(1)
        out += reports()
        quiet &= mic.request(0xa1, 1, 0x101, 3, 16) == out[-1]
    say(quiet and out == held(1, 3, 2, 0), "buttons: one report for each change, within a millisecond")
    for name, down in (("volume-up", True), ("volume-down", True), ("volume-up", False), ("volume-down", False)):
        usb.set(name, down)
    usb.wait(10)
    say(reports() == held(1, 3, 2, 0), "four changes at once: four reports")
    for i in range(19):
        usb.set("volume-up", not i % 2)
    fetch(12), usb.wait(20)
    say(reports() == held(1, 0, 1, 0, 1, 0, 1, 1), "too many changes, and nobody asks: the last report says what is held down now")
    usb.off()


if __name__ == "__main__":
    for test, *what in ((descriptors,), (units,), (configuration,), *((rate, hz) for hz in RATES), (clock,), (others,), (lateness,),
                        (latency,), (loudness,), (senders,), (unplugged,), (restarted,), (buttons,), (speaker,)):
        try:
            test(*what)
        except Exception as e:
            say(False, f"{test.__name__}{(*what,) or ''} broke off: {type(e).__name__}: {e}")
            print("QEMU's last words:", Usb.last.log.read()[-2000:].strip() or "none")
    print("all passed" if not failed else f"{failed} failed")
    sys.exit(bool(failed))
