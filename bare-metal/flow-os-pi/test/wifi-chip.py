#!/usr/bin/env python3
"""The emulated Wi-Fi chip by itself (tools/qemu/new/hw/sd/bcm43455*.c). No guest runs: this file turns the registers of the SD controller,
and it is the driver and the supplicant. So it can do what a good driver never does: lose or spoil a message of the handshake, put a key in
twice, lie about a length, stop in the middle of a packet.

  test/wifi-chip.py [PART ...]     "test/wifi-chip.py list" shows the parts. All of them take about 2 minutes

wifi.py and wifi-linux.py show that two real drivers get along with the chip. What has to come out here was taken from the SDIO and SD host
specifications, from IEEE 802.11-2020 and from hostapd, not from the code of the chip. The emulated clock stands still until the test moves
it. RPI_FLOW_TOOLS=NAME takes another tool box, RPI_FLOW_QEMU=FILE another emulator than the one in it.
"""
import hashlib, hmac, json, os, pathlib, random, shutil, socket, struct, subprocess, sys, tempfile, time

LAB = pathlib.Path(__file__).resolve().parent.parent
PARTS = "handshake times lost damaged keys names credits numbers attention sizes lengths edges middle alone dma".split()
WLAN = "/machine/soc/peripherals/wlan"
SDHCI, DMA = 0xfe300000, 0xfe007000                            # registers of the SD controller that the chip is on, of the DMA
RAM, RAM_SIZE = 0x198000, 0xc8000                              # of the chip
AP, ME, PC, ALL = (bytes.fromhex(x) for x in ("00005e0053a0", "00005e005302", "00005e005399", "ff" * 6))
NAME, PASSWORD = b"flow-lab", b"starry-night"
RSN = bytes.fromhex("30140100000fac040100000fac040100000fac020000")            # WPA2: CCMP for all, PSK
OUT = pathlib.Path("/out" if os.path.isdir("/out") else tempfile.gettempdir())


# ---- on this computer

def outside(parts):
    if parts == ["list"] or set(parts) - set(PARTS):
        sys.exit(f"parts: {' '.join(PARTS)}")
    work = pathlib.Path(os.environ.get("RPI_FLOW_WORK", LAB / ".work")).resolve()
    (work / "wifi").mkdir(parents=True, exist_ok=True)
    if not os.environ.get("RPI_FLOW_TOOLS") and subprocess.run([LAB / "build", "tools"]).returncode:
        sys.exit("there is no tool box with the chip as it is now")
    tools = os.environ.get("RPI_FLOW_TOOLS") or (work / "tools-tag").read_text().strip()
    qemu = os.environ.get("RPI_FLOW_QEMU")
    return subprocess.run(["docker", "run", "--rm", "--init", "--name", "rpi-flow-wifi-chip", "--memory", "1g", "--memory-swap", "1g",
                           "--network", "none", "--user", f"{os.getuid()}:{os.getgid()}", "-v", f"{LAB}:/lab:ro", "-v", f"{work}/wifi:/out",
                           *(["-v", f"{pathlib.Path(qemu).resolve()}:/usr/local/bin/qemu-system-aarch64:ro"] if qemu else []),
                           tools, "/lab/test/wifi-chip.py", "--inside", *parts]).returncode


# ---- in the tool box: the emulator, the SD controller, the SDIO card

failed = 0
part = ""


def check(good, text):
    global failed
    failed += not good
    print(f"{'ok    ' if good else 'FAILED'} {part:9} {text}", flush=True)
    return good


class Chip:
    """An emulated Pi without a program, and the way to its Wi-Fi chip. air: the chip's properties. good: this part does only what a good
    driver does, so the chip must not complain"""

    def __init__(self, wire=True, options=(), good=True, **air):
        self.dir, self.good = tempfile.mkdtemp(), good
        self.log = f"{self.dir}/qemu.log"
        self.lights, self.line, self.window_at, self.happened = 0, False, None, []
        options = list(options)
        if wire:                                               # the network behind the access point is a socket here
            self.wire = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            self.wire.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 22)
            self.wire.setblocking(False)
            self.wire.bind(f"{self.dir}/wire")
            options += ["-netdev", f"dgram,id=air,local.type=unix,local.path={self.dir}/air,remote.type=unix,remote.path={self.dir}/wire",
                        "-net", "nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:02"]
        for k, v in air.items():
            options += ["-global", f"bcm43455.{k.replace('_', '-')}={v}"]
        with open(self.log, "w") as log:
            self.process = subprocess.Popen(
                ["qemu-system-aarch64", "-M", "raspi4b", "-accel", "qtest", "-qtest", f"unix:{self.dir}/qtest,server=on,wait=off",
                 "-qtest-log", "none", "-display", "none", "-qmp", f"unix:{self.dir}/qmp,server=on,wait=off", "-serial", "null",
                 "-d", "guest_errors", *(x for e in "command join key drop event scan".split() for x in ("-trace", f"bcm43455_{e}")),
                 *options], stdout=log, stderr=log,
                env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:quarantine_size_mb=64", "UBSAN_OPTIONS": "print_stacktrace=1"})
        self.qtest = self.connect("qtest").makefile("rwb")
        self.monitor = self.connect("qmp").makefile("rw")
        self.monitor.readline()
        self.qmp("qmp_capabilities")
        self.tell(["irq_intercept_out /machine/soc/peripherals/sdhci sysbus-irq"])

    def __enter__(self): return self

    def __exit__(self, kind, *_):
        alive = self.process.poll() is None
        self.process.terminate()
        self.process.wait()
        wrong = [l for l in self.said().splitlines() if "AddressSanitizer" in l or "runtime error" in l or "ssertion" in l
                 or self.good and l.startswith("bcm43455: ")]
        if wrong or not alive:
            shutil.copy(self.log, OUT / f"chip-{part}.log")
            check(False, f"the emulator {'lives' if alive else 'is dead'}, {wrong[:2]}; see {OUT}/chip-{part}.log, that is .work/wifi")
        shutil.rmtree(self.dir)

    def said(self): return pathlib.Path(self.log).read_text(errors="replace")

    def connect(self, name):
        for _ in range(200):
            s = socket.socket(socket.AF_UNIX)
            try:
                s.connect(f"{self.dir}/{name}")
                s.settimeout(120)
                return s
            except OSError:
                s.close()
                if self.process.poll() is not None:
                    break
                time.sleep(0.05)
        raise EOFError(f"the emulator did not start: {self.said()[-1000:]}")

    def qmp(self, command, **arguments):
        self.monitor.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.monitor.flush()
        while not {"return", "error"} & set(answer := json.loads(self.monitor.readline() or '{"error": "gone"}')):
            self.happened.append(answer.get("event"))
        return answer.get("return", answer)

    def get(self, name): return self.qmp("qom-get", path=WLAN, property=name)

    def set(self, name, value): return self.qmp("qom-set", path=WLAN, property=name, value=value)

    def tell(self, lines):
        """Commands for qtest, and the answers. In between it says when the interrupt line of the SD controller changes"""
        answers = []
        for i in range(0, len(lines), 400):                    # not all at once: the answers would fill the socket
            self.qtest.write("".join(l + "\n" for l in lines[i:i + 400]).encode())
            self.qtest.flush()
            while len(answers) < min(len(lines), i + 400):
                r = self.qtest.readline().split()
                if not r:
                    raise EOFError(f"the emulator is gone: {self.said()[-1000:]}")
                if r[0] == b"IRQ":
                    self.line = r[1] == b"raise"
                    self.lights += self.line
                else:
                    answers.append(r[1].decode() if len(r) > 1 else "")
        return answers

    def wait(self, ms): self.tell([f"clock_step {int(ms * 1e6)}"])

    def write(self, offset, value): self.tell([f"writel {SDHCI + offset:#x} {value & 0xffffffff:#x}"])

    def read(self, offset): return int(self.tell([f"readl {SDHCI + offset:#x}"])[0], 16)

    def turn(self, times=3):                                   # QEMU's main loop has to look at the network
        for _ in range(times):
            self.qmp("query-status")
        self.read(0x30)

    def command(self, number, argument, data=None, size=0, block=0, count=0):
        """A command for the card. data: goes with it; size: so many bytes come back. The response is None if there was none"""
        size = len(data) if data is not None else size
        block = block or size
        count = count or (size // block if size else 0)
        mode = (0x10 if data is None and size else 0) | (0x22 if count > 1 else 0)
        kind = (0x18 if number in (5, 7) else 0x1a) | 2 | (1 if number == 7 else 0) | (0x20 if size else 0)
        said = self.tell([f"writel {SDHCI + 0x30:#x} 0xffffffff", f"writel {SDHCI + 4:#x} {count << 16 | block:#x}",
                          f"writel {SDHCI + 8:#x} {argument & 0xffffffff:#x}",
                          f"writel {SDHCI + 0xc:#x} {(number << 8 | kind) << 16 | mode:#x}",
                          f"readl {SDHCI + 0x30:#x}", f"readl {SDHCI + 0x10:#x}"])
        if int(said[-2], 16) & 0x10000:
            return None, b""
        response, words = int(said[-1], 16), (block + 3) // 4
        if data is not None:
            blocks = [data[i:i + block].ljust(4 * words, b"\0") for i in range(0, size, block)]
            self.tell([f"writel {SDHCI + 0x20:#x} {v:#x}" for b in blocks for v, in struct.iter_unpack("<I", b)])
            return response, b""
        got = b"".join(struct.pack("<I", int(w, 16)) for w in self.tell([f"readl {SDHCI + 0x20:#x}"] * (count * words)))
        return response, b"".join(got[i * 4 * words:][:block] for i in range(count))

    def byte(self, function, address, value=None):             # CMD52
        r, _ = self.command(52, (value is not None) << 31 | function << 28 | address << 9 | (value or 0))
        assert r is not None and not r & 0xcb00, f"function {function}, {address:#x}: {r}"
        return r & 0xff

    def bytes(self, function, address, data=None, size=0, blocks=0, same=False):       # CMD53
        n = len(data) if data is not None else size
        r, got = self.command(53, (data is not None) << 31 | function << 28 | bool(blocks) << 27 | (not same) << 26 | address << 9 |
                              (n // blocks if blocks else n & 0x1ff), data, size, blocks)
        assert r is not None and not r & 0xcb00, f"function {function}, {address:#x}, {n} bytes: {r}"
        return got

    def look_at(self, address):                                # moves the window into the chip
        if self.window_at != address & ~0x7fff:
            self.window_at = address & ~0x7fff
            for i in (1, 2, 3):
                self.byte(1, 0x10009 + i, address >> 8 * i & (0x80 if i == 1 else 0xff))
        return 0x8000 | address & 0x7fff

    def peek(self, address): return struct.unpack("<I", self.bytes(1, self.look_at(address), size=4))[0]

    def poke(self, address, value): self.bytes(1, self.look_at(address), struct.pack("<I", value & 0xffffffff))

    def store(self, address, data):
        for i in range(0, len(data), 64):
            self.bytes(1, self.look_at(address + i), data[i:i + 64])

    def restart_controller(self, card=True):
        self.write(0x2c, 1 << 24)
        self.tell([f"writel {SDHCI + o:#x} {v:#x}" for o, v in ((0x28, 0xf00), (0x2c, 5), (0x34, 0xffffffff), (0x38, 0x100))])
        self.window_at = None
        if card and self.command(52, 1 << 31 | 6 << 9 | 8)[0] is None:                 # between CMD3 and CMD7 it does not hear that
            self.command(7, 1 << 16)
            self.command(52, 1 << 31 | 6 << 9 | 8)

    def start(self):
        """What a driver does until the firmware runs. The chip does not look into the firmware, so anything will do"""
        self.restart_controller()
        assert self.command(5, 0)[0] is not None and self.command(5, 0x300000)[0] >> 31, "CMD5"
        self.command(7, self.command(3, 0)[0])
        self.byte(0, 2, 2)
        self.byte(0, 4, 7)
        for function, size in ((1, 64), (2, 512)):
            self.byte(0, function << 8 | 0x10, size & 0xff)
            self.byte(0, function << 8 | 0x11, size >> 8)
        self.poke(0x18102800, 0)
        self.poke(0x18102408, 0x21)                            # the ARM core: a clock, but halted
        settings = b"boardtype=1\0sromrev=2\0\0\0"
        self.store(RAM, bytes(range(256)))
        self.store(RAM + RAM_SIZE - 28, settings + struct.pack("<HH", 6, 6 ^ 0xffff))
        self.poke(0, 0x03020100)
        self.poke(0x18102408, 1)
        self.byte(0, 2, 6)
        assert self.byte(0, 3) == 6, f"function 2 does not get ready: {self.get('fault')}"
        self.poke(0x18005024, 0xf0)                            # these reasons are an interrupt
        return Station(self)

    def reboot(self):
        self.happened.clear()
        self.qmp("system_reset")
        while "RESET" not in self.happened:
            self.qmp("query-status")
        self.window_at = None

    def from_wire(self):
        """What has come out at the network behind the access point"""
        got, quiet = [], 0
        while quiet < 3:                                       # the socket has room for some hundred, the others still wait in QEMU
            self.qmp("query-status")
            quiet += 1
            try:
                while True:
                    got.append(self.wire.recv(70000))
                    quiet = 0
            except BlockingIOError:
                pass
        return got

    def to_wire(self, frame):
        """False: it did not fit in. Some hundred frames can wait in the emulator and in the socket"""
        try:
            self.wire.sendto(frame, f"{self.dir}/air")
        except BlockingIOError:
            return False
        self.turn()
        return True


# ---- the keys

def _times(a, b):                                              # FIPS 197: in the field of bytes
    r = 0
    while b:
        r ^= a if b & 1 else 0
        a = a << 1 ^ (0x11b if a & 0x80 else 0)
        b >>= 1
    return r


def _box(a):                                                   # the S-box, as it is defined there
    x = next((b for b in range(256) if _times(a, b) == 1), 0)
    return 0x63 ^ x ^ (n := x * 0x101) >> 7 & 0xff ^ n >> 6 & 0xff ^ n >> 5 & 0xff ^ n >> 4 & 0xff


SBOX = [_box(a) for a in range(256)]
BACK = [SBOX.index(a) for a in range(256)]


def aes_decrypt(key, block):
    w, power = [list(key[i:i + 4]) for i in range(0, 16, 4)], 1
    for i in range(4, 44):
        t = list(w[-1])
        if i % 4 == 0:
            t = [SBOX[x] for x in t[1:] + t[:1]]
            t[0] ^= power
            power = _times(power, 2)
        w.append([a ^ b for a, b in zip(w[i - 4], t)])
    keys = [sum(w[i:i + 4], []) for i in range(0, 44, 4)]
    s = [a ^ b for a, b in zip(block, keys[10])]
    for r in range(9, -1, -1):
        s = [BACK[s[(i - 4 * (i % 4)) % 16]] ^ keys[r][i] for i in range(16)]
        if r:
            s = [_times(s[c], 14) ^ _times(s[d], 11) ^ _times(s[e], 13) ^ _times(s[f], 9) for i in range(16)
                 for c, d, e, f in [[i - i % 4 + (i + n) % 4 for n in range(4)]]]
    return bytes(s)


def unwrap(key, data):                                         # RFC 3394
    n, a, r = len(data) // 8 - 1, data[:8], [data[i:i + 8] for i in range(8, len(data), 8)]
    for t in range(6 * n, 0, -1):
        i = (t - 1) % n
        b = aes_decrypt(key, (int.from_bytes(a, "big") ^ t).to_bytes(8, "big") + r[i])
        a, r[i] = b[:8], b[8:]
    return b"".join(r) if a == b"\xa6" * 8 else None


assert unwrap(bytes(range(16)), bytes.fromhex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5")).hex() \
    == "00112233445566778899aabbccddeeff"                      # the example of RFC 3394, 4.1


# ---- the driver and the supplicant

class Message:
    """An EAPOL-Key frame"""
    def __init__(self, frame):
        self.frame, self.raw = frame, frame[14:]
        (self.version, _, self.length, self.kind, self.info, self.key_length, self.replay, self.nonce, self.iv, self.counter, self.id,
         self.mic, n) = struct.unpack(">BBHBHHQ32s16s8s8s16sH", self.raw[:99])
        self.data = self.raw[99:99 + n]


class Station:
    def __init__(self, chip, name=NAME, password=PASSWORD):
        self.chip, self.name, self.password, self.ap = chip, name, password, AP
        self.number = self.expected = self.window = self.gaps = self.id = 0            # a new start of the chip begins at 0, too
        self.frames, self.events, self.answers = [], [], []
        self.kck = self.kek = self.tk = bytes(16)

    # -- packets
    def push(self, packet):
        n = -len(packet) % (512 if len(packet) > 512 else 4)
        self.chip.bytes(2, 0x8000, packet + bytes(n), blocks=512 if len(packet) > 512 else 0, same=True)

    def send(self, channel, body, number=None, length=None, offset=12):
        n = 12 + len(body) if length is None else length
        s = self.number if number is None else number
        self.number = self.number + (number is None) & 0xff
        self.push(struct.pack("<HHBBBBI", n & 0xffff, ~n & 0xffff, s & 0xff, channel, 0, offset, 0) + body)

    def data(self, frame, number=None):
        if number is None and not self.credit():
            self.drain()                                       # the chip takes no more until this host has read how far it may go
        self.send(2, b"\x20\0\0\0" + frame, number)

    def credit(self): return n if (n := self.window - self.number & 0xff) < 128 else 0

    def receive(self):
        """Takes the next packet and sorts it. False: there is none"""
        head = self.chip.bytes(2, 0x8000, size=12, same=True)
        n, check_, number, channel, _, offset, _, window = struct.unpack("<HHBBBBBB", head[:10])
        if not n and not check_:
            return False
        assert n ^ check_ == 0xffff and n >= 12, f"no packet: {head.hex()}"
        body = b""
        if n > 12:
            size, blocks = (n - 12 + 3 & ~3, 0) if n <= 524 else (n - 12 + 511 & ~511, 512)
            body = self.chip.bytes(2, 0x8000, size=size, blocks=blocks, same=True)[:n - 12]
        self.gaps += number != self.expected
        self.expected, self.window = number + 1 & 0xff, window
        body = body[offset - 12:]
        if channel & 15 == 0:
            self.answers.append(body)
        elif channel & 15 == 1:                                # type, status, reason, flags
            self.events.append(tuple(struct.unpack(">HIII", body[4 + 14 + 10 + 2:][:14])[i] for i in (1, 2, 3, 0)))
        elif body:
            self.frames.append(body[4 + 4 * body[3]:])
        return True

    def drain(self):
        while self.receive():
            pass
        self.chip.poke(0x18005020, 0xf0)                       # seen

    # -- commands
    def ask(self, command, data=b"", size=0, change=False):
        """Status and answer of a command"""
        self.id = self.id + 1 & 0xffff
        self.answers.clear()
        self.send(0, struct.pack("<IIII", command, max(size, len(data)), self.id << 16 | 2 * change, 0) + data)
        while self.receive():
            for a in self.answers:
                if struct.unpack("<I", a[8:12])[0] >> 16 == self.id:
                    return struct.unpack("<i", a[12:16])[0], a[16:]
        raise EOFError(f"no answer to command {command}")

    def do(self, command, data=b""): return self.ask(command, data, change=True)[0]

    def set(self, name, data=b""): return self.do(263, name.encode() + b"\0" + data)

    def get(self, name, data=b"", size=64): return self.ask(262, name.encode() + b"\0" + data, size)

    # -- a network
    def ask_for(self, name, length=None, bssid=ALL):
        """Command "join". The length of the name can be a lie"""
        return self.set("join", struct.pack("<I32s20s6s6x", len(name) if length is None else length, name, b"", bssid))

    def prepare(self, wpa=True):
        self.do(2)
        for name, value in (("event_msgs", b"\xff" * 16), ("cur_etheraddr", ME), ("wsec", struct.pack("<I", 4 * wpa)),
                            ("wpa_auth", struct.pack("<I", 0x80 * wpa)), ("wpaie", RSN if wpa else b"")):
            assert self.set(name, value) == 0, name

    def message(self, ms=1500):
        """The next message of the handshake, if one comes in so many ms"""
        for _ in range(ms // 10):
            self.drain()
            got = [f for f in self.frames if f[12:14] == b"\x88\x8e"]
            if got:
                self.frames = [f for f in self.frames if f not in got]
                return Message(got[-1])
            self.chip.wait(10)

    def begin(self):
        """Joins, and has message 1 and the keys that come from it"""
        self.frames.clear()
        self.events.clear()
        self.prepare()
        assert self.ask_for(self.name) == 0
        self.chip.wait(60)
        one = self.message()
        assert one, f"no message 1: {self.chip.get('refused')}"
        self.nonce = os.urandom(32)
        pmk = hashlib.pbkdf2_hmac("sha1", self.password, self.name, 4096, 32)
        text = b"Pairwise key expansion\0" + min(self.ap, ME) + max(self.ap, ME) + min(one.nonce, self.nonce) + max(one.nonce, self.nonce)
        keys = b"".join(hmac.new(pmk, text + bytes([i]), hashlib.sha1).digest() for i in range(3))
        self.kck, self.kek, self.tk = keys[:16], keys[16:32], keys[32:48]
        return one

    def sign(self, raw): return hmac.new(self.kck, raw[:81] + bytes(16) + raw[97:], hashlib.sha1).digest()[:16]

    def reply(self, info, replay, nonce=bytes(32), data=b"", spoil=None):
        raw = struct.pack(">BBHBHHQ32s48sH", 1, 3, 95 + len(data), 2, info, 0, replay, nonce, b"", len(data)) + data
        raw = bytearray(raw[:81] + self.sign(raw) + raw[97:])
        if spoil is not None:
            raw[spoil] ^= 0x10
        self.data(self.ap + ME + b"\x88\x8e" + raw)

    def two(self, message, **how): self.reply(**{"info": 0x010a, "replay": message.replay, "nonce": self.nonce, "data": RSN, **how})

    def four(self, message, **how): self.reply(**{"info": 0x030a, "replay": message.replay, **how})

    def group(self, message):
        """The elements in message 3, or in that with a new group key: their types and bodies, and the padding. Remembers the key"""
        plain, elements = unwrap(self.kek, message.data), []
        assert plain, "the key data are wrapped with another key"
        while len(plain) > 1 and plain[:2] != b"\xdd\0":
            elements.append((plain[0], plain[2:2 + plain[1]]))
            plain = plain[2 + plain[1]:]
        body = next(b for t, b in elements if t == 0xdd and b[:4] == b"\0\x0f\xac\1")
        self.index, self.gtk, self.gtk_counter = body[4] & 3, body[6:], int.from_bytes(message.counter, "little")
        return elements, plain

    def key(self, index, key, to=bytes(6), counter=0, cipher=4):
        body = struct.pack("<II", index, len(key)) + key.ljust(32, b"\0") + bytes(72) + struct.pack("<II", cipher, 2) + bytes(12)
        body += struct.pack("<IIIHH", 1, 0, counter >> 16, counter & 0xffff, 0) + bytes(8) + to + bytes(2)
        return self.set("wsec_key", body)

    def pair_key(self, key=None, **how): return self.key(0, self.tk if key is None else key, self.ap, **how)

    def group_key(self, key=None, index=None, counter=None):
        return self.key(self.index if index is None else index, self.gtk if key is None else key,
                        counter=self.gtk_counter if counter is None else counter)

    def join(self):
        """As a good driver does it, from the beginning to the last key"""
        one = self.begin()
        self.two(one)
        three = self.message()
        assert three and three.info & 0x40, f"no message 3: {self.chip.get('refused')}"
        self.group(three)
        self.four(three)
        self.chip.wait(1)
        self.pair_key()
        self.group_key()
        self.drain()
        return self

    # -- data
    def out(self, frame):
        """How often this frame comes out at the network behind the access point"""
        self.chip.from_wire()
        self.data(frame)
        self.chip.wait(20 if self.chip.get("rate") else 0.01)
        return self.chip.from_wire().count(frame)

    def into(self, frame):
        """How often one from there arrives here. QEMU fills short ones up to 60 bytes"""
        self.drain()
        self.frames.clear()
        self.chip.to_wire(frame)
        self.drain()
        return self.frames.count(frame.ljust(60, b"\0"))

    def ways(self):
        """Do data get through? Up, down to this station alone, down to all"""
        return self.out(ether()), self.into(ether(ME, PC)), self.into(ether(ALL, PC))

    def gone(self): return [e[:3] for e in self.events if e[0] == 6 or e[0] == 16 and not e[3]]      # sent away, or the link is down


def ether(to=PC, sender=ME, size=60, number=None):
    return (to + sender + b"\x08\0" + struct.pack("<I", random.getrandbits(32) if number is None else number)).ljust(size, b"\x5a")


# ---- the parts

def handshake():
    """Every field of the messages against IEEE 802.11-2020, 12.7.2, 12.7.6 and 12.7.7"""
    with Chip(group_rekey=2) as chip:
        st = chip.start()
        one = st.begin()
        check(one.frame[:12] == ME + AP and one.kind == 2 and one.info == 0x008a and one.key_length == 16 and one.nonce != bytes(32)
              and one.iv + one.counter + one.id + one.mic == bytes(48) and one.length == len(one.raw) - 4 == 95 + len(one.data),
              f"message 1: info {one.info:04x}, a nonce, key length 16, all else zero, the lengths fit")
        st.two(one)
        three = st.message()
        check(three.info == 0x13ca and three.nonce == one.nonce and three.replay > one.replay and three.key_length == 16
              and three.mic == st.sign(three.raw) and three.iv + three.id == bytes(24) and len(three.data) % 8 == 0,
              f"message 3: info {three.info:04x}, the same nonce, a higher counter, signed")
        elements, padding = st.group(three)
        key = elements[-1][1]
        check([t for t, _ in elements] == [0x30, 0xdd] and elements[0][1] == RSN[2:] and key[4] & ~3 == key[5] == 0 and st.index
              and len(st.gtk) == 16, f"its data: the RSN element of the beacon, then a group key with index {st.index}")
        check(padding == b"\xdd".ljust(len(padding), b"\0") and len(padding) < 8, f"padding: {padding.hex(' ')}")
        st.four(three)
        chip.wait(1)
        st.pair_key(), st.group_key()
        check(chip.get("state") == "online" and st.ways() == (1, 1, 1), "after message 4, with both keys: online, data in both directions")
        before = st.index, st.gtk
        new = st.message(2500)
        elements, _ = st.group(new)
        check(new.info == 0x1382 and new.key_length == 0 and new.replay > three.replay and new.mic == st.sign(new.raw)
              and len(elements) == 1 and st.index != before[0] and st.gtk != before[1] and st.gtk_counter == 0,
              f"a new group key: info {new.info:04x}, signed, index {st.index} after {before[0]}, its counter at 0")
        check(st.into(ether(ALL, PC)) == 1, "until the station has it, broadcasts come with the old one")
        st.group_key()
        st.reply(0x0302, new.replay)
        chip.wait(1)
        check(st.into(ether(ALL, PC)) == 1 and chip.get("state") == "online", "then with the new one")
        st.key(before[0], b"")
        check(st.into(ether(ALL, PC)) == 1, "and the old one is not needed any more")
        nonces = {(st.join().nonce, st.tk, st.gtk) for _ in range(8)}
        check(len({t for _, t, _ in nonces}) == 8, "8 times joined, 8 other pairwise keys")


def times():
    """Who does not answer, or signs with another key, hears each message four times and is sent away"""
    def patience(st, answer):
        count, ms, st.events[:] = 1, 0, []
        gaps, last = [], 0
        while not st.gone() and ms < 9000:
            st.chip.wait(10)
            ms += 10
            st.drain()
            got = [Message(f) for f in st.frames if f[12:14] == b"\x88\x8e"]
            st.frames.clear()
            for m in got:
                count, gaps, last = count + 1, gaps + [ms - last], ms
                if answer:
                    answer(m)
        return count, gaps, st.gone()[:1]
    with Chip() as chip:
        st = chip.start()
        st.password = b"starry-nigth"
        st.two(st.begin())
        said = patience(st, st.two)
        check(said == (4, [100, 1000, 1000], [(6, 0, 15)]) and "wrong password" in chip.get("refused") and st.ways() == (0, 0, 0),
              f"a wrong password: message 1 comes {said[0]} times, {said[1]} ms apart, then away with reason {said[2][0][2]}, no data")
        st.password = PASSWORD
        st.two(st.begin())
        assert st.message(50)
        said = patience(st, None)
        check(said[0] == 4 and said[2] == [(6, 0, 15)] and st.ways() == (0, 0, 0), f"no message 4: 3 comes {said[0]} times, then reason 15")
        st.join()
        chip.set("group-rekey", 1)
        assert st.message(1200)
        said = patience(st, None)
        check(said[0] == 4 and said[1][0] == 500 and said[2] == [(6, 0, 16)],
              f"a group key that nobody takes comes {said[0]} times, {said[1]} ms apart, then reason 16")
        chip.set("group-rekey", 3600)
        one = st.begin()
        st.events.clear()
        st.two(one, data=RSN[:-2] + b"\x0c\0")
        chip.wait(5)
        st.drain()
        check(st.gone()[:1] == [(6, 0, 17)], "message 2 with another RSN element than the request to join: reason 17")


def lost():
    """Messages that do not arrive"""
    with Chip() as chip:
        for twos, fours in ((1, 0), (3, 0), (0, 1), (2, 2), (0, 3)):
            st = chip.start()
            one = st.begin()
            same = True
            for _ in range(twos):
                again = st.message()
                same, one = same and (again.nonce, again.replay) == (one.nonce, one.replay + 1), again
            st.two(one)
            three = st.message()
            st.group(three)
            for _ in range(fours):
                again, key = st.message(), st.gtk
                st.group(again)
                same = same and (again.info, again.nonce, again.replay, st.gtk) == (0x13ca, three.nonce, three.replay + 1, key)
                same, three = same and again.mic == st.sign(again.raw), again
            st.four(three)
            chip.wait(1)
            st.pair_key(), st.group_key()
            check(same and chip.get("state") == "online" and st.ways() == (1, 1, 1),
                  f"message 2 lost {twos} times, message 4 {fours} times: the same nonce and keys again with the next counter, then online")
        st = chip.start()
        one = st.begin()
        for replay in (0, one.replay - 1, one.replay + 1, 1 << 32, (1 << 64) - 1):
            st.two(one, replay=replay)
        chip.wait(1)
        st.drain()
        early = [f for f in st.frames if f[12:14] == b"\x88\x8e"]
        again = st.message()
        st.two(one)
        three = st.message(50)
        check(not early and again.info == 0x8a and three and three.info == 0x13ca,
              "message 2 with the counter of no message does not count; with that of the first copy of message 1 it does")
        st.group(three)
        again = st.message()                                   # the answer to the first copy is slow
        st.four(three)
        st.pair_key(), st.group_key()
        st.four(again)                                         # and this one is encrypted, as the key is in the chip now
        chip.wait(3000)
        check(chip.get("state") == "online" and not chip.get("refused") and st.ways() == (1, 1, 1),
              "message 4 comes late, and both copies of message 3 get an answer: online")


def damaged():
    """One byte of an answer is wrong, each in turn: it does not count, and the right one after it does"""
    with Chip(rate=0) as chip:                                 # frames take no time then, and the clock can stand still
        st = chip.start()
        one = st.begin()
        for i in range(4, 99 + len(RSN)):
            st.two(one, spoil=i)
        st.drain()
        check(not st.frames, f"message 2: {95 + len(RSN)} damaged ones")
        st.two(one)
        three = st.message(50)
        st.group(three)
        for i in range(4, 99):
            st.four(three, spoil=i)
        st.pair_key(), st.group_key()
        bad = chip.get("state")
        st.pair_key(b"")
        st.four(three)
        st.pair_key()
        check(bad == "joined" and chip.get("state") == "online" and st.ways() == (1, 1, 1), "message 4: 95 damaged ones")
        chip.set("group-rekey", 1)
        new = st.message(1200)
        for i in range(4, 99):
            st.reply(0x0302, new.replay, spoil=i)
        old = st.into(ether(ALL, PC))
        st.group(new)
        st.group_key()
        st.reply(0x0302, new.replay)
        st.key(3 - st.index, b"")
        check(old == 1 and st.into(ether(ALL, PC)) == 1, "that it has the new group key: 95 damaged ones")


def keys():
    """Data only with the right keys, in each direction, and each packet number only once (802.11-2020, 12.5.3.4.4)"""
    with Chip() as chip:
        st = chip.start()
        one = st.begin()
        early = [st.ways()]
        st.two(one)
        three = st.message()
        st.group(three)
        early.append(st.ways())
        st.pair_key(), st.group_key()
        early.append(st.ways())
        st.pair_key(b""), st.key(st.index, b"")
        st.four(three)
        chip.wait(1)
        early.append(st.ways())
        check(early == [(0, 0, 0)] * 4, "no data after message 1, after message 3, before message 4, and without keys")
        wrong = bytes([st.tk[0] ^ 1]) + st.tk[1:]
        for what, change, ways, state in (
                ("a wrong pairwise key", lambda: st.pair_key(wrong), (0, 0, 0), "joined"),
                ("the right one, and no group key", st.pair_key, (1, 1, 0), "joined"),
                ("a wrong group key", lambda: st.group_key(wrong), (1, 1, 0), "joined"),
                ("no group key any more", lambda: st.key(st.index, b""), (1, 1, 0), "joined"),
                ("the right one under a wrong index", lambda: st.group_key(index=3 - st.index), (1, 1, 0), "joined"),
                ("both right", st.group_key, (1, 1, 1), "online"),
                ("a group key that has seen later packets", lambda: st.group_key(counter=1 << 40), (1, 1, 0), "online"),
                ("both right again", st.group_key, (1, 1, 1), "online"),
                ("a pairwise key for another cipher", lambda: st.pair_key(cipher=2), (0, 0, 1), "joined"),
                ("the pairwise key removed", lambda: st.pair_key(b""), (0, 0, 1), "joined")):
            change()
            got = st.ways()
            check(got == ways and chip.get("state") == state, f"{what}: up, down, broadcast {got}, state {state}")
        other = ME[:5] + b"\x44"
        st.join().set("cur_etheraddr", other)
        up = st.out(ether(sender=other))
        st.set("cur_etheraddr", ME)
        check(up == 0 and st.ways() == (1, 1, 1), "the station takes another address: the access point does not know that one")
        before = sum(st.out(ether()) for _ in range(20))
        st.pair_key()                                          # its packet numbers begin at 1 again
        again = [st.out(ether()) for _ in range(25)]
        check(before == 20 and 0 < again.index(1) <= 22 and all(again[again.index(1):]),
              f"the same key put in once more: the access point drops {again.index(1)} frames, until their numbers are new")


def names():
    """The name of a network is 0 to 32 bytes, zeros are bytes too. And what the access point does not take from the person outside"""
    with Chip(neighbours="library:11:-78") as chip:
        st = chip.start()
        def joins(name, length=None):
            st.prepare()
            st.events.clear()
            r = st.ask_for(name, length)
            chip.wait(61)
            st.drain()
            return r, any(e[0] == 16 and e[3] for e in st.events)
        for name in (b"flow-lab", b"flow-la", b"flow-lab ", b"flow-lab\0", NAME.ljust(32, b"\0"), b"flow-lab\0other", b""):
            check(joins(name) == (0, name == NAME), f"{name!r}: {'our network' if name == NAME else chip.get('refused')}")
        check(all(joins(NAME, n) == (-18, False) for n in (33, 40, 255, 256, 1 << 31, 0xffffffff)),
              "names that are said to have 33 to 4294967295 bytes are refused")
        def found(*names):                                     # a scan for networks with these names
            st.frames.clear()
            before = chip.said().count("bcm43455_event 69, status 8")
            st.set("escan", struct.pack("<IHHI32s6sBBiiiiHHHH", 1, 1, 7, 0, b"", ALL, 2, 0, -1, -1, -1, -1, 2, len(names), 6, 11)
                   + b"".join(struct.pack("<I32s", len(n), n) for n in names))
            chip.wait(100)
            st.drain()
            return chip.said().count("bcm43455_event 69, status 8") - before
        counts = [found(), found(b""), found(NAME), found(NAME, b"library"), found(NAME + b"\0"), found(bytes(32))]
        check(counts == [2, 2, 1, 2, 0, 0], f"a scan for all, for '', for one, for two, for two names with zeros in them finds {counts}")
        wrong = {"ssid": ("", "x" * 33), "passphrase": ("1234567", "x" * 64, "\u0e01" * 8), "channel": (0, 15, 166), "signal": (1, -101),
                 "bssid": ("", "5", "-0", "00:00:5e:00:53", "01:00:5e:00:53:00", "00:00:00:00:00:00"),
                 "neighbours": ("a:6", "a:0:-50", "x" * 33 + ":6:-50", ",".join(["a:6:-50"] * 99))}
        before = {k: chip.get(k) for k in wrong}
        taken = [(k, v) for k, values in wrong.items() for v in values if "error" not in chip.set(k, v)]
        check(not taken and before == {k: chip.get(k) for k in wrong}, f"wrong values for the access point are refused: {taken}")


def credits():
    """The host sends as much as it may, thousands of frames: each comes out once, in order, and the credits never end"""
    for rate in (65, 0):
        with Chip(rate=rate) as chip:
            st, sent, out, stuck = chip.start().join(), 0, [], 0
            chip.from_wire()
            while sent < 1500 and stuck < 300:
                n = random.randint(0, st.credit())
                for _ in range(n):
                    st.data(ether(number=sent, size=random.choice((60, 300, 1514))))
                    sent += 1
                chip.wait(random.choice((0.05, 0.3, 2, 20)))
                st.receive()
                stuck = 0 if n else stuck + 1
                out += chip.from_wire()
            chip.wait(100)
            out += chip.from_wire()
            check([struct.unpack("<I", f[14:18])[0] for f in out] == list(range(sent)) and sent >= 1500,
                  f"{sent} frames, {f'{rate} Mbit/s' if rate else 'no limit'}: {len(out)} come out, in order")
    with Chip(good=False) as chip:
        st = chip.start().join()
        chip.from_wire()
        def memory(): return int(pathlib.Path(f"/proc/{chip.process.pid}/statm").read_text().split()[1]) // 256
        number, used = st.window - 1, []
        for n in (2000, 8000):                                 # 16 MB, and the clock stands still. A sanitizer takes memory, too, first
            for _ in range(n):
                st.data(ether(size=2000), number)
            used.append(memory())
        check(used[1] - used[0] < 4, f"8000 frames with one and the same number: {used[1] - used[0]} MB more memory")
        chip.wait(1000)
        check(len(chip.from_wire()) == 0, "and none of them, too long for the wire, comes out")
        st.number = number + 1 & 0xff
        st.drain()
        check(st.ways() == (1, 1, 1), "then all goes on")


def numbers():
    """The packets to the host: numbered without a gap, in order, also if it reads them in a strange way"""
    with Chip() as chip:
        st, sent, got = chip.start().join(), 0, []
        st.frames.clear()
        st.gaps = 0
        while len(got) < 700:
            for _ in range(random.randrange(20)):
                if sent < 700:
                    sent += chip.to_wire(ether(ME, PC, random.choice((60, 1514)), sent))
            for _ in range(random.randrange(25)):
                if random.random() < 0.2:                      # a read whose data nobody takes
                    chip.tell([f"writel {SDHCI + o:#x} {v:#x}" for o, v in ((4, 0), (8, 2 << 28 | 0x8000 << 9 | 12), (0xc, 0x351a0000))])
                if not st.receive():
                    break
            got += [struct.unpack("<I", f[14:18])[0] for f in st.frames]
            st.frames.clear()
        check(got == list(range(700)) and st.gaps == 0, f"{len(got)} frames, in order, {st.gaps} gaps in the packet numbers")
        before = st.ask(9, size=4)
        st.do(10, struct.pack("<I", 1))
        asked, short = st.ask(10, size=4), st.do(10, b"\0")
        check(before == (0, bytes(4)) and asked == st.ask(9, size=4) == (0, b"\1\0\0\0") and short == -14,
              "a question, or a value that is too short, does not change a setting")


def attention():
    """The interrupt line, after each of 3000 random steps, against the registers behind it"""
    with Chip(good=False) as chip:
        st, mask, enable, wrong = chip.start().join(), 0xf0, 7, 0
        for _ in range(3000):
            what = random.randrange(8)
            if what == 0:
                chip.to_wire(ether(ME, PC))
            elif what == 1:
                chip.poke(0x18005020, random.choice((0xf0, 0x40, 0x80, 0)))
            elif what == 2:
                mask = random.choice((0xf0, 0xf0, 0x40, 0x80, 0))
                chip.poke(0x18005024, mask)
            elif what == 3:
                enable = random.choice((7, 7, 3, 1, 2, 0))
                chip.byte(0, 4, enable)
            elif what == 4:
                st.receive()
            elif what == 5:
                st.send(0, struct.pack("<IIII", 1, 4, 0, 0))
            elif what == 6:                                    # does the controller show it, and is it an interrupt? (0x100 is the card)
                chip.write(0x34, random.choice((0xffffffff, 0xfffffeff)))
            else:
                chip.write(0x38, random.choice((0x100, 0)))
            wants = chip.peek(0x18005020) & mask and enable & 3 == 3
            shown, passed, lines = chip.read(0x34) & 0x100, chip.read(0x38) & 0x100, chip.read(0x24)
            wrong += (bool(lines >> 21 & 1) == bool(wants) or bool(chip.read(0x30) & 0x100) != bool(wants and shown)
                      or chip.line != bool(wants and shown and passed))
        check(not wrong, f"DAT1, the status of the controller and its line: {wrong} times wrong")
        chip.write(0x34, 0xffffffff), chip.write(0x38, 0x100), chip.poke(0x18005024, 0xf0), chip.byte(0, 4, 7)
        came = 0
        for _ in range(200):
            st.drain()
            assert not chip.line, "the line stays up although nothing is there"
            chip.to_wire(ether(ME, PC))
            came += chip.line
        st.drain()
        lights = chip.lights
        chip.wait(5000)
        check(came == 200 and chip.lights == lights, f"200 packets, {came} interrupts, and none when nothing happens")


def sizes():
    """The longest frames: 1514 bytes, 1518 with a VLAN tag. A bridge does not take longer ones"""
    with Chip() as chip:
        st = chip.start().join()
        for size in (14, 42, 60, 1514, 1518, 1519, 1600, 2000, 2310):
            up, down = st.out(ether(size=size)[:size]), st.into(ether(ME, PC, size)[:size])
            check((up, down) == ((1, 1) if size <= 1518 else (0, 0)), f"{size} bytes: up {up}, down {down}")
        chip.to_wire(ME), chip.to_wire(ether(ME, PC, 60000))
        check(st.ways() == (1, 1, 1), "and it goes on")


GOOD = {                                                       # one that is right, for each variable that is more than a number
    "escan": struct.pack("<IHHI32s6sBBiiiiHH", 1, 1, 7, 0, b"", ALL, 2, 0, -1, -1, -1, -1, 2, 1) + struct.pack("<HHI32s", 1, 6, 8, NAME),
    "join": struct.pack("<I32s20s6s2xIHH", 8, NAME, b"", ALL, 2, 1, 6), "country": b"TH\0\0\xff\xff\xff\xffTH\0\0", "wpaie": RSN,
    "clmload": struct.pack("<HHII", 0x1006, 2, 20, 0) + bytes(20), "mcast_list": struct.pack("<I", 2) + bytes(12), "sta_info": AP,
    "wsec_key": struct.pack("<II32s72xII12xIIIHH8x6x2x", 1, 16, b"k" * 16, 4, 2, 1, 0, 0, 1, 0), "event_msgs": b"\xff" * 20,
    "per_chan_info": struct.pack("<I", 6), "chanspecs": b"\0\0", "cur_etheraddr": ME,
}
NUMBERS = ("assoc_info assoc_req_ies assoc_resp_ies bw_cap cap chanspec clmload_status clmver ver wpa_auth wsec allmulti bcn_timeout "
           "nothing").split()


def lengths():
    """Commands and variables that end too early, at each byte. What the buffer held before must not matter"""
    seen = []
    for rest in (b"\0", b"\xff"):
        with Chip(good=False, rate=0) as chip:
            st, said = chip.start().join(), []
            def ask(command, data, change):
                st.send(14, rest * 400)                        # a channel that nobody knows: it only fills the buffer
                try:
                    said.append((command, data[:20], len(data), change, st.ask(command, data, 300, change)))
                except EOFError as e:
                    said.append(str(e))
            for name in (*GOOD, *NUMBERS):
                whole = GOOD.get(name, struct.pack("<I", 1))
                for n in range(len(whole) + 1):
                    ask(263, name.encode() + b"\0" + whole[:n], True)
                    ask(262, name.encode() + b"\0" + whole[:n], False)
                chip.wait(150)
                st.drain()
                st.prepare()
            for command in range(300):
                for n in (0, 1, 3, 4, 8, 35, 36, 41, 43, 44, 47, 48, 50) if command == 26 else (0, 1, 3, 4, 5, 6, 8):
                    if command not in (262, 263):
                        ask(command, (GOOD["join"][:36] + ALL + struct.pack("<2xIHH", 2, 1, 6))[:n], True)
                        ask(command, (AP + bytes(2))[:n], False)
                chip.wait(1)
                st.drain()
            for n in range(0, 22):
                st.send(0, (struct.pack("<IIII", 262, 40, 0, 0) + b"ver\0\0\0")[:n])
            st.drain()
            log = [l for l in chip.said().splitlines() if l.startswith(tuple(f"bcm43455_{e}" for e in ("command", "join", "key", "scan")))]
            seen.append((said, log))
            check(st.join().ways() == (1, 1, 1), f"{len(said)} commands, the buffer full of {rest.hex()} before each: then it joins")
    (a, x), (b, y) = seen
    other = [p for p, q in zip(a, b) if p != q] + [p for p, q in zip(x, y) if p != q]
    check(not other and len(a) == len(b) and len(x) == len(y), f"the same answers and effects both times: {other[:3]}")


def edges():
    """Lengths that lie, transfers of all sizes at the ends of the memory, a reset in the middle of a write"""
    with Chip(good=False, rate=0) as chip:
        st = chip.start().join()
        for length in (0, 1, 3, 4, 11, 12, 13, 28, 100, 511, 513, 8399, 8400, 8401, 0x7fff, 0xffff):
            for offset in (0, 11, 12, 13, 255):
                for size in (0, 4, 52, 500, 9204):
                    st.send(random.randrange(4), b"\x20".ljust(size, b"\0"), length=length, offset=offset)
                    chip.byte(1, 0x1000d, 2)                   # this packet is over
            st.drain()
        whole = struct.pack("<HHBBBBIIIII", 48, 48 ^ 0xffff, st.number, 0, 0, 12, 0, 262, 40, 0, 0) + b"ver\0".ljust(20, b"\0")
        for cut in (1, 3, 4, 5, 12, 20, 47):
            st.answers.clear()
            for piece in (whole[:cut], whole[cut:]):
                chip.bytes(2, 0x8000, piece, same=True)
            st.drain()
            check(len(st.answers) == 1 and st.answers[0][16:19] == b"wl0", f"a packet in two pieces, the first with {cut} bytes")
        end, wrong = RAM + RAM_SIZE, 0
        pattern = random.randbytes(1024)
        chip.store(end - 1024, pattern)
        for start in (1024, 512, 65, 64, 63, 5, 4, 3, 1):      # over the end of the memory
            for size in (1, 2, 3, 4, 5, 63, 64, 65, 511, 512):
                at = chip.look_at(end - start)
                wrong += chip.bytes(1, at, size=size)[:start] != pattern[1024 - start:][:size][:start]
                chip.bytes(1, at, pattern[1024 - start:][:size].ljust(size, b"\0"))
        check(not wrong, f"reads and writes of 1 to 512 bytes over the end of the memory: {wrong} wrong")
        chip.store(RAM + 0x9000, bytes(192))                   # SDIO: "OP code 0" is many bytes to one address, and from it
        for size, blocks in ((32, 0), (128, 64)):
            chip.bytes(1, chip.look_at(RAM + 0x9000), pattern[:size], blocks=blocks, same=True)
        there, last = chip.bytes(1, chip.look_at(RAM + 0x9000), size=64), pattern[124:128]
        again = [chip.bytes(1, chip.look_at(a), size=12, same=True) for a in (RAM + 0x9000, 0x18000000)]
        again += [chip.bytes(0, 8, size=4, same=True)]
        check(there == last + bytes(60) and again == [last * 3, b"\x45\x43\x26\x15" * 3, bytes([chip.byte(0, 8)]) * 4],
              f"many bytes to one address: there is the last word, and nothing behind it: {there[:12].hex(' ', 4)}")
        for address in (RAM - 4, 0xffffffff, 0xfffffff0, 0x18109000 + 76, 0x18000ffc, 0x18105ff0, 0x18005000):
            for size in (1, 4, 6, 64, 512):
                chip.bytes(1, chip.look_at(address), size=size)
                chip.bytes(1, chip.look_at(address), size=size, same=True)
        for start in range(0, 0x20):                           # function 0: bit 3 of register 6 is the reset
            for size in (1, 7, 64, 512):
                for value in (0, 8, 0xff):
                    for change in (True, False):
                        chip.command(53, change << 31 | 1 << 26 | start << 9 | size & 511, bytes([value]) * size if change else None, size)
            chip.restart_controller()
            chip.command(3, 0), chip.command(7, 1 << 16)
        chip.start().send(0, struct.pack("<IIII", 1, 4, 0, 0))
        chip.bytes(2, 0x8000, size=8, same=True), chip.bytes(2, 0x8000, whole[:20], same=True)
        st = chip.start().join()
        check(st.ways() == (1, 1, 1) and st.gaps == 0, "it takes all that, and a new start in the middle of two packets")


class Cut(Exception):
    pass


def middle():
    """Something happens in the middle of a driver's life, at each third of its commands: afterwards all works, and the state is true"""
    class Counted(Chip):
        count, at, action = 0, 0, None

        def command(self, *args, **more):
            self.count += 1
            if self.count == self.at:
                self.action()
            return super().command(*args, **more)

    def life(chip):
        st = chip.start()
        name, password, ap = network
        st.name, st.password, st.ap = name, password, ap
        st.join() if password else (st.prepare(False), st.ask_for(name), chip.wait(65), st.drain())
        st.ways()
        return st

    def off(): raise Cut
    def set_(*pairs): return lambda: [chip.set(n, v) for n, v in pairs]
    def renew(): chip.set("group-rekey", 1), chip.wait(1050)
    def cut(first): return lambda: (first(), off())
    here, other = (NAME, PASSWORD, AP), bytes.fromhex("00005e0053a7")
    with Counted(good=False) as chip:
        network = here
        life(chip)
        total = chip.count
        for what, action, there in (
                ("the machine starts again", cut(lambda: chip.reboot()), here),
                ("only its SD controller does", cut(lambda: chip.write(0x2c, 1 << 24)), here),
                ("the card is reset", cut(lambda: Chip.restart_controller(chip)), here),
                ("the chip falls silent", cut(set_(("noise", 1000))), here),
                ("the access point goes off and on", set_(("up", False), ("up", True)), here),
                ("it goes off", set_(("up", False),), here),
                ("it gets another name", set_(("ssid", "another")), (b"another", PASSWORD, AP)),
                ("another password", set_(("passphrase", "sunny-morning")), (NAME, b"sunny-morning", AP)),
                ("no password", set_(("passphrase", "")), (NAME, b"", AP)),
                ("another address", set_(("bssid", "00:00:5e:00:53:a7")), (NAME, PASSWORD, other)),
                ("another channel", set_(("channel", 11)), here),
                ("the group key is renewed", renew, here)):
            good = 0
            places = range(1, total + 1, 3)
            for place in places:
                for n, v in (("noise", 0), ("up", True), ("ssid", "flow-lab"), ("passphrase", "starry-night"),
                             ("bssid", "00:00:5e:00:53:a0"), ("channel", 6), ("group-rekey", 3600)):
                    chip.set(n, v)
                chip.reboot()
                chip.count, chip.at, chip.action, network, true = 0, place, action, here, True
                try:
                    st = life(chip)
                    true = (st.ways() == (1, 1, 1)) == (chip.get("state") == "online")
                except (Cut, AssertionError, AttributeError):  # the driver gives up here
                    pass
                chip.at, network = 0, there
                chip.set("noise", 0), chip.set("up", True)
                st = life(chip)
                good += true and chip.get("state") == "online" and st.ways() == (1, 1, 1) and st.gaps == 0 and not chip.get("refused")
            check(good == len(places), f"{what}: {good} of {len(places)} times all is well afterwards")
        chip.reboot()
        chip.set("passphrase", "")
        network = NAME, b"", AP                                # without a password the name alone tells that it is another one
        st = life(chip)
        before = chip.get("state"), st.ways()
        chip.set("ssid", "another")
        st.drain()
        check(before == ("online", (1, 1, 1)) and chip.get("state") == "idle" and st.ways() == (0, 0, 0) and st.gone(),
              "an open network gets another name: its station is out")


def alone():
    """Without a network behind the access point, and with other ways to give it one"""
    with tempfile.TemporaryDirectory() as d:
        socket_ = f"local.type=unix,local.path={d}/a,remote.type=unix,remote.path={d}/b"
        for what, options in (("no option for it", ()), ("-nic none", ("-nic", "none")),
                              ("nothing behind it", ("-net", "nic,model=bcm43455")),
                              ("a netdev for the Ethernet port", ("-netdev", f"dgram,id=e,{socket_}", "-net", "nic,netdev=e")),
                              ("in one option", ("-nic", "socket,model=bcm43455,udp=127.0.0.1:9,localaddr=127.0.0.1:9000"))):
            with Chip(wire=False, options=options) as chip:
                st = chip.start().join()
                for _ in range(40):
                    st.data(ether())
                    chip.wait(1)
                    st.drain()
                check(chip.get("state") == "online" and chip.get("tx-frames") == 40, f"{what}: it joins, and 40 frames go nowhere")
                chip.reboot()
                chip.start().join()


def dma():
    """The DMA controller moves the data to the chip and back, as Linux lets it do that. Its bits for 128 bits change no byte"""
    with Chip() as chip:
        chip.start()
        data, at = random.randbytes(4096), 0x100000
        wide = 1 << 5 | 1 << 9                                 # both sides 128 bits
        def put(address, bytes_): chip.tell([f"write {address:#x} {len(bytes_)} 0x{bytes_.hex()}"])
        def fetch(address, size): return bytes.fromhex(chip.tell([f"read {address:#x} {size}"])[0][2:])
        def run(info, source, to, size, stride=0):             # one control block. The status: 2 is "finished"
            put(at + 0x7000, struct.pack("<8I", info, source, to, size, stride, 0, 0, 0))
            chip.tell([f"writel {DMA + 4:#x} {at + 0x7000:#x}", f"writel {DMA:#x} 1"])
            return int(chip.tell([f"readl {DMA:#x}"])[0], 16) & 0x107
        put(at, data)
        for bits in (0, wide):
            for change in (True, False):                       # 64 blocks of 64 bytes, function 1, port and line 11 of the controller
                window = chip.look_at(RAM + 0x8000)
                for o, v in ((0x30, 0xffffffff), (4, 64 << 16 | 64), (8, change << 31 | 1 << 28 | 3 << 26 | window << 9 | 64),
                             (0xc, 0x353a0022 | (not change) << 4)):
                    chip.write(o, v)
                port, line = SDHCI - 0x80000000 + 0x20, 11 << 16
                end = (run(bits | line | 1 << 8 | 1 << 6, at, port, 4096) if change else
                       run(bits | line | 1 << 10 | 1 << 4, port, at + 0x2000, 4096))
                assert end == 2 and chip.read(0x30) & 0xffff8002 == 2, f"DMA {end:#x}, controller {chip.read(0x30):#x}"
            check(fetch(at + 0x2000, 4096) == data, f"4096 bytes into the chip and back, {128 if bits else 32} bits at a time")
            put(at + 0x2000, bytes(4096))
            chip.store(RAM + 0x8000, bytes(4096))
        def copy(*how):
            put(at + 0x8000, bytes(0x3000))
            return run(how[0], at, at + 0x8000, *how[1:]), fetch(at + 0x8000, 0x3000)
        same = [copy(info, size, stride) == copy(info | wide, size, stride) for info, size, stride in
                ((0x110, 4096, 0), (0x110, 4, 0), (0x110, 36, 0), (0x100, 64, 0), (0x010, 64, 0),
                 (0x112, 15 << 16 | 32, 32 << 16 | 0xfff0))]
        check(all(same) and copy(0x110 | wide, 4096)[1][:4096] == data, f"from memory to memory, 6 ways: with them and without {same}")


def inside(parts):
    global part
    for part in parts or PARTS:
        random.seed(43455)
        try:
            globals()[part]()
        except (EOFError, OSError, ValueError, AssertionError, AttributeError, LookupError, TypeError, struct.error, StopIteration) as e:
            check(False, f"{type(e).__name__}: {e}")
    print("all is well" if not failed else f"{failed} FAILED", flush=True)
    return failed != 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if {"-h", "--help"} & set(a):
        sys.exit(__doc__)
    sys.exit(inside(a[1:]) if a[:1] == ["--inside"] else outside(a))
