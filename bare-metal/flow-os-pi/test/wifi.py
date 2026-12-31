#!/usr/bin/env python3
"""The emulated Wi-Fi chip with its access point (tools/qemu/new/hw/sd/bcm43455*.c), and Circle's driver for it, against each other.

  test/wifi.py [PART ...]            with a small system that is nothing but Wi-Fi: wifi-kernel/. "test/wifi.py list" shows the parts
  test/wifi.py --system [PART ...]   with our finished system, from the image that ./build makes. Not all parts can do that

It ends with 0 only if every line says ok. One emulator at a time, in a container of its own with a limit of 1.5 GB; .work/wifi/ keeps the
logs. RPI_FLOW_TOOLS=NAME takes another tool box, RPI_FLOW_QEMU=FILE another emulator than the one in it.
"""
import hashlib, json, os, pathlib, random, re, runpy, shutil, socket, struct, subprocess, sys, threading, time

LAB = pathlib.Path(__file__).resolve().parent.parent
PARTS = "chip damaged start look join names hidden country traffic rekey keys many wrong change off channel restart noise dead open".split()
WITH_SYSTEM = "chip damaged start join names hidden country rekey wrong change off channel restart noise dead open".split()
PI, HOST = "10.0.3.15", "10.0.3.2"
WLAN = "/machine/soc/peripherals/wlan"
NEIGHBOURS = {"cafe:1st floor": (1, -61, "WPA2"), "library": (11, -78, "WPA2"), "five": (36, -70, "WPA2")}
CHANNELS = range(1, 15)                                        # Circle's driver looks at 2.4 GHz only
FILES, as_sent, digests = map(runpy.run_path(str(LAB / "tools/wifi-files.py")).get, ("FILES", "as_sent", "digests"))       # what the chip gets to see


# ---- on this computer: makes the small system, and starts this file again in the tool box

def outside(args):
    work = pathlib.Path(os.environ.get("RPI_FLOW_WORK", LAB / ".work")).resolve()
    system = "--system" in args
    parts = [a for a in args if a != "--system"]
    if parts == ["list"] or set(parts) - set(PARTS):
        sys.exit(f"parts: {' '.join(PARTS)}\nwith --system: {' '.join(WITH_SYSTEM)}")
    (work / "wifi").mkdir(parents=True, exist_ok=True)
    if system and not (work / "out/rpi-flow-baremetal.img").exists():
        sys.exit("there is no image yet; run ./build first")
    if not system:
        make = ("cd /work/wifi && rm -f *.o *.d && make -s -f /lab/test/wifi-kernel/Makefile CIRCLEHOME=\"$CIRCLE\" > make.log 2>&1 "
                "|| { cat make.log; exit 1; }")                # afresh: what was compiled with another Circle asks for files of that one
        if any(subprocess.run([LAB / "build", *step]).returncode for step in (["circle"], ["shell", "bash", "-c", make])):
            sys.exit("the small system does not compile")
    if not os.environ.get("RPI_FLOW_TOOLS") and subprocess.run([LAB / "build", "tools"]).returncode:
        sys.exit("there is no tool box with the chip as it is now")
    tools = os.environ.get("RPI_FLOW_TOOLS") or (work / "tools-tag").read_text().strip()
    qemu = os.environ.get("RPI_FLOW_QEMU")
    return subprocess.run(["docker", "run", "--rm", "--init", "--name", "rpi-flow-wifi-test", "--memory", "1500m", "--memory-swap", "1500m",
                           "--cap-add", "NET_ADMIN", "--device", "/dev/net/tun", "-v", f"{LAB}:/lab:ro", "-v", f"{work}:/work",
                           *(["-v", f"{pathlib.Path(qemu).resolve()}:/usr/local/bin/qemu-system-aarch64:ro"] if qemu else []),
                           tools, "/lab/test/wifi.py", "--inside", str(os.getuid()), *args]).returncode


# ---- in the tool box

failed = 0
part = ""


def check(good, text):
    global failed
    failed += not good
    print(f"{'ok    ' if good else 'FAILED'} {part:8} {text}", flush=True)
    return good


def sh(*cmd, **kw):
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)


def within(seconds, found):                                    # what found() says as soon as it says something, and after how long
    start = time.time()
    while not (r := found()) and time.time() - start < seconds:
        time.sleep(0.05)
    return r, round(time.time() - start, 1)


class Pi:
    """An emulated Pi with a card that holds the settings for its Wi-Fi; at: the access point's properties from the start on."""

    def __init__(self, name="flow-lab", password="starry-night", country="TH", change=None, options="", **at):
        shutil.rmtree(RUN, ignore_errors=True)
        RUN.mkdir()
        self.card(name, password, country, change, "\tscan_ssid=1\n" if at.get("hidden") else "")
        self.mark = os.path.getsize(DNSMASQ)
        at = {k.replace("_", "-"): ("off", "on")[v] if isinstance(v, bool) else str(v) for k, v in at.items()}
        air = [x for k, v in at.items() for x in ("-global", f"bcm43455.{k}={v}")]
        os.chown(RUN, USER, USER)
        for f in RUN.iterdir():
            os.chown(f, USER, USER)
        with open(RUN / "qemu.log", "w") as log:
            self.process = subprocess.Popen(
                ["qemu-system-aarch64", "-M", "raspi4b", "-kernel", "kernel.img", "-dtb", "/opt/firmware/bcm2711-rpi-4-b.dtb",
                 "-append", "keymap=US" if SYSTEM else f"logdev=ttyS1 {options}" + ("" if password else f" open={name.replace(' ', '+')}"),
                 "-drive", "if=sd,format=raw,file=card.img", "-netdev", "tap,id=air,ifname=tap1,script=no,downscript=no",
                 "-net", "nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:02", *air,
                 "-chardev", "socket,id=serial,path=serial.sock,server=on,wait=off,logfile=serial.log", "-serial", "chardev:serial",
                 "-qmp", "unix:qmp.sock,server=on,wait=off", "-display", "none", "-d", "guest_errors,unimp",
                 *(x for e in "arrived fault scan join event key drop network handshake deauth refused".split()
                   for x in ("-trace", f"bcm43455_{e}"))],
                cwd=RUN, user=USER, group=USER, extra_groups=[], stdout=log, stderr=log)
        self.qmp_file = self.connect("qmp.sock").makefile("rw")
        self.qmp_file.readline()
        self.qmp("qmp_capabilities")

    def __enter__(self): return self

    def __exit__(self, kind, *_):
        self.process.terminate()
        self.process.wait()
        for f in ("serial.log", "qemu.log"):
            shutil.copy(RUN / f, OUT / f"{part}-{f}")
        wrong = [l for l in self.log().splitlines() if l.startswith("bcm43455: ") or "assertion" in l or "Invalid" in l]
        if kind is None and wrong:
            check(False, f"the driver did what a real chip does not take: {len(wrong)} times, first: {wrong[0]}")

    def card(self, name, password, country, change, more):
        image, part_ = RUN / "card.img", f"{RUN}/card.img@@4M"
        if SYSTEM:
            sh("cp", "--sparse=always", SYSTEM, image)
            sh("mcopy", "-n", "-o", "-i", part_, "::kernel8-rpi4.img", RUN / "kernel.img", check=True)
            text = sh("mtype", "-i", part_, "::flow.txt", check=True).stdout
            for k, v in (("wifi_name", name), ("wifi_password", password), ("wifi_country", country)):
                text = re.sub(rf"(?m)^{k} *=[^\r\n]*", lambda _: f"{k} = {v}", text)
            (RUN / "flow.txt").write_text(text, newline="")
            sh("mcopy", "-o", "-i", part_, RUN / "flow.txt", "::flow.txt", check=True)
        else:
            shutil.copy("/work/wifi/kernel8-rpi4.img", RUN / "kernel.img")
            with open(image, "wb") as f:
                f.truncate(64 << 20)
            sh("sfdisk", "-q", image, input="label: dos\n8192, 122880, c\n", check=True)
            sh("mformat", "-i", part_, "-F", "-c", "1", "-T", "122880", "-h", "16", "-s", "63", "-H", "8192", "::", check=True)
            sh("mmd", "-i", part_, "::firmware", check=True)
            sh("mcopy", "-i", part_, *pathlib.Path("/opt/wifi").iterdir(), "::firmware", check=True)
            (RUN / "wpa_supplicant.conf").write_text(
                f'country={country}\nnetwork={{\n\tssid="{name}"\n\tpsk="{password}"\n\tproto=WPA2\n\tkey_mgmt=WPA-PSK\n{more}}}\n')
            sh("mcopy", "-i", part_, RUN / "wpa_supplicant.conf", "::", check=True)
        for file, how in (change or {}).items():
            data = bytearray(pathlib.Path("/opt/wifi", file).read_bytes())
            (RUN / "changed").write_bytes(data if (other := how(data)) is None else other)
            sh("mcopy", "-o", "-i", part_, RUN / "changed", f"::firmware/{file}", check=True)
        sh("mcopy", "-s", "-n", "-o", "-i", part_, "::firmware", RUN, check=True)

    def connect(self, name):
        os.chdir(RUN)                                          # a socket's path has at most 107 characters
        end = time.time() + 10
        while True:
            s = socket.socket(socket.AF_UNIX)
            try:
                s.connect(name)
                return s
            except (FileNotFoundError, ConnectionRefusedError):
                s.close()
                if time.time() > end or self.process.poll() is not None:
                    sys.exit(f"the emulator did not start:\n{self.log()}")
                time.sleep(0.05)

    def qmp(self, command, **arguments):
        self.qmp_file.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.qmp_file.flush()
        while not {"return", "error"} & set(answer := json.loads(self.qmp_file.readline())):
            pass
        if "error" in answer:
            raise RuntimeError(answer["error"]["desc"])
        return answer["return"]

    def get(self, name): return self.qmp("qom-get", path=WLAN, property=name)

    def set(self, name, value): self.qmp("qom-set", path=WLAN, property=name, value=value)

    def serial(self):
        log = RUN / "serial.log"
        return log.read_bytes().decode(errors="replace").replace("\r", "") if log.exists() else ""

    def log(self): return (RUN / "qemu.log").read_text(errors="replace")

    def dhcp(self):                                            # what the DHCP server has written since this Pi has power
        with open(DNSMASQ) as f:
            f.seek(self.mark)
            return f.read()

    def online(self, seconds=60):                              # joined, with an address, and it answers
        return within(seconds, lambda: self.get("state") == "online" and ping(1))

    def link(self):                                            # what the computer itself says of it, for the last time
        said = re.findall(r"wifi: (not )?connected|test: address [^,]*, (link 0)?", self.serial())
        return bool(said) and not any(said[-1])

    def back(self):
        """Online, and the computer has noticed it too. One ping is not enough: after a new link it asks for its address once more."""
        return within(120, lambda: self.link() and self.get("state") == "online" and ping(20) == 20)

    def free(self):                                            # KB of memory, of the small system
        return int(re.findall(r"(\d+) KB free", self.serial())[-1])

    def tell(self, line, seconds=10):                          # the driver, through the serial port of the small system
        with self.connect("serial.sock") as s:
            s.sendall(line.encode() + b"\n")
            s.setblocking(False)
            def answer():
                try:
                    while s.recv(65536):                       # if nobody reads it, QEMU stands still after some 200 characters
                        pass
                except BlockingIOError:
                    pass
                return re.search(re.escape(line) + ": (yes|no)", self.serial())
            r = within(seconds, answer)[0]
            return r[1] if r else "nothing"


def pings(count, size=56):
    """How many of our questions the Pi answers, and how long the slowest answer took, in ms. The program "ping" does not wait for the
    last ones, but this computer may be busy, or the Pi: if there are answers at all, each of them has 5 s."""
    me, data, sent, took = os.urandom(2), os.urandom(size), {}, {}
    def answers(until):
        while len(took) < count and (left := until - time.time()) > 0:
            s.settimeout(left)
            try:
                got = s.recv(65536)[20:]                       # behind the IP header
            except OSError:                                    # none came, or the Pi is not there at all
                continue
            if got[:2] == b"\0\0" and got[4:6] == me and got[8:] == data:
                took.setdefault(got[6:8], time.time() - sent[got[6:8]])
    with socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_ICMP) as s:
        for n in range(count):
            number = struct.pack("!H", n)
            words = struct.unpack(f"!{4 + (size + 1) // 2}H", b"\x08\0\0\0" + me + number + data + bytes(size % 2))
            total = sum(words)
            total = (total & 0xffff) + (total >> 16)
            sent[number] = time.time()
            try:
                s.sendto(struct.pack("!BBH", 8, 0, ~(total + (total >> 16)) & 0xffff) + me + number + data, (PI, 0))
            except OSError:
                pass
            answers(time.time() + 0.02)
        answers(time.time() + 1)
        if took:
            answers(time.time() + 4)
    return len(took), max(took.values(), default=0) * 1000


def ping(count, size=56): return pings(count, size)[0]


def forget():                                                  # the Pi's Ethernet address: the next question for it is a broadcast
    sh("ip", "neigh", "flush", "dev", "tap1")


def echo(megabytes, seed=1):
    """Sends random bytes to the Pi and reads what comes back. Seconds, and whether both checksums are equal."""
    data = random.Random(seed).randbytes(megabytes << 20)
    got = hashlib.sha256()
    n, start = 0, time.time()
    def send():
        try:
            s.sendall(data)
            s.shutdown(socket.SHUT_WR)
        except OSError:                                        # who reads notices it too
            pass
    with socket.create_connection((PI, 7), 10) as s:
        s.settimeout(30)
        threading.Thread(target=send, daemon=True).start()
        while piece := s.recv(65536):
            got.update(piece)
            n += len(piece)
    return time.time() - start, n, got.hexdigest() == hashlib.sha256(data).hexdigest()


# ---- the parts

def chip():
    with Pi(up=False) as pi:
        r, took = within(30, lambda: pi.get("firmware") == "running")
        check(bool(r), f"the firmware runs {took} s after power on")
        within(20, lambda: "clm:" in pi.get("arrived"))
        arrived = dict(zip(FILES, pi.get("arrived").split(",")))
        for kind, file in FILES.items():
            got = arrived.get(kind, "nothing")
            check(got == as_sent(kind, (RUN / "firmware" / file).read_bytes()), f"{file} arrived as it is on the card: {got}")
        check(pi.get("state") == "idle" and pi.get("fault") == "", "and the chip waits for a network")


def damaged():
    def flip(at):
        def f(data): data[at] ^= 1
        return f
    def empty(data): return b""
    good = {f"{k}_sha256": d for k, d in digests().items()}
    for what, kind, change, fault in (                         # the chip is told which files it has to expect
            ("one bit of the firmware is wrong", "firmware", flip(300000), "another one was expected"),
            ("the last kilobyte of the firmware is missing", "firmware", lambda d: d[:-1024], "another one was expected"),
            ("the file of the firmware is empty", "firmware", empty, "no firmware"),
            ("one bit of the settings (NVRAM) is wrong", "settings", flip(1000), "another one was expected"),
            ("the file of the settings is empty", "settings", empty, "no settings"),
            ("one bit of the table of channels is wrong", "clm", flip(500), "another one was expected")):
        with Pi(change={FILES[kind]: change}, **good) as pi:
            r, took = within(30, lambda: pi.get("fault"))
            said, took = within(60, lambda: "does not start" in pi.serial())
            check(fault in r and pi.get("state") == ("idle" if kind == "clm" else "off") and not ping(1), f"{what}: nothing works. {r}")
            check(said, f"and the driver says so, {took} s later")


def start():
    """Commands get lost from the first moment on. More than a megabyte has to go to the chip before it runs, and then some thirty settings"""
    for lost in (2, 5, 5):
        with Pi(noise=lost) as pi:
            r, took = pi.online(120)
            check(bool(r), f"{lost} of 1000 commands for the chip get lost, from its start on: online after {took} s")


def look():
    with Pi(options="look=4", neighbours=",".join(f"{n}:{c}:{s}" for n, (c, s, _) in NEIGHBOURS.items())) as pi:
        within(40, lambda: "address none" in pi.serial())
        line = r'on the air: "(.*)", channel (\d+), (-?\d+) dBm, (\w+)'
        found = {m[1]: (int(m[2]), int(m[3]), m[4]) for m in re.finditer(line, pi.serial())}
        wanted = {n: x for n, x in {**NEIGHBOURS, "flow-lab": (6, -48, "WPA2")}.items() if x[0] in CHANNELS}
        check(found == wanted, f"a scan finds our network and the neighbours: {found}")
        check(bool(pi.online()[0]), "and among them all it joins the right one")
    with Pi(options="look=4", passphrase="") as pi:
        r, _ = within(40, lambda: re.search(r'on the air: "flow-lab".*', pi.serial()))
        check(bool(r) and "open" in r[0], f"without a password: {r and r[0]}")
    with Pi(options="look=4", up=False) as pi:
        within(40, lambda: "address none" in pi.serial())
        check("on the air" not in pi.serial(), "while the access point is off, nothing is on the air")


def join():
    with Pi() as pi:
        r, took = pi.online()
        check(bool(r), f"joined with WPA2 and with an address {took} s after power on: {pi.get('state')}, refused: \"{pi.get('refused')}\"")
        check(f"DHCPACK(tap1) {PI} 00:00:5e:00:53:02" in pi.dhcp(), f"DHCP gave it {PI}")
        for size in (0, 56, 1000, 1472):
            n, slowest = pings(50, size)
            check(n == 50, f"{n} of 50 pings with {size} bytes come back, the slowest after {slowest:.0f} ms")
        tx, rx = pi.get("tx-frames"), pi.get("rx-frames")
        ping(10)
        check(pi.get("tx-frames") - tx >= 10 and pi.get("rx-frames") - rx >= 10, "the counters of the chip go up with them")


def names():
    for name in ("cafe 1st floor", "\u0e1a\u0e49\u0e32\u0e19 \"7\" \\ %s", "a" * 32):
        with Pi(name=name, ssid=name) as pi:
            r, took = pi.online()
            check(bool(r), f"a network called '{name}': online after {took} s")


def hidden():
    with Pi(options="look=4", hidden=True, neighbours="library:11:-78") as pi:
        if not SYSTEM:
            within(40, lambda: "address none" in pi.serial())
            found = set(re.findall(r'on the air: (".*", channel \d+)', pi.serial()))
            check(found == {'"", channel 6', '"library", channel 11'}, f"a network that hides its name, and one that does not: {found}")
        r, took = pi.online()
        check(bool(r), f"it answers to who asks for it by name: online {took} s later")
        pi.set("channel", 11)
        within(5, lambda: pi.get("state") != "online")
        r, took = pi.online(120)
        check(bool(r), f"on another channel: online again after {took} s")
    with Pi(password="", passphrase="", hidden=True) as pi:
        check(bool(pi.online()[0]), "an open network that hides its name")


def country():
    with Pi(country="VN", unknown_countries="VN") as pi:       # an example: which ones the real chip does not know is not known here
        r, took = pi.online()
        check(bool(r) and "not know the country" in pi.serial(),
              f"a country that the chip does not know: the driver says so and takes the rules for everywhere, online after {took} s")


def many():
    with Pi() as pi:
        pi.online()
        start = time.time()
        said = pi.tell("40000*country TH", 120)
        check(said == "yes", f"40000 commands for the driver in {time.time() - start:.0f} s")
        check(ping(20) == 20, "and it is still online")


def traffic():
    with Pi() as pi:
        pi.online()
        for i, mb in enumerate((1, 8)):
            took, n, same = echo(mb, i)
            check(same, f"{mb} MB there and back in {took:.1f} s ({mb * 16 / took:.0f} Mbit/s): {n} bytes, "
                        f"SHA-256 {'equal' if same else 'NOT equal'}")
        results = []
        threads = [threading.Thread(target=lambda i=i: results.append(echo(2, 10 + i)[2])) for i in range(3)]
        [t.start() for t in threads], [t.join() for t in threads]
        check(results == [True] * 3, f"three connections at once, 2 MB each: {results}")
        check(pi.get("state") == "online" and ping(20) == 20, "and it is still there")


def rekey():
    with Pi(group_rekey=2) as pi:
        pi.online()
        before, tries, good, start = pi.log().count("2 of 2 is right"), 0, 0, time.time()
        while time.time() - start < 21:                        # the question who has the address is a broadcast: it needs the group key
            forget()
            tries, good = tries + 1, good + ping(1)
            time.sleep(0.2)
        n, wrong = pi.log().count("2 of 2 is right") - before, pi.log().count("encrypted with another key")
        used = re.findall(r"installed: pairwise 0, index (\d)", pi.log())
        check(n >= 9 and all(a != b for a, b in zip(used, used[1:])),
              f"the group key was renewed {n} times in 21 s, numbers {''.join(used)}")
        check(good > tries * 0.9 and tries > 10 and not wrong,
              f"{good} of {tries} broadcasts in this time were heard within a second; frames with an unknown key: {wrong}")
        check(pi.get("state") == "online", "and the chip has the newest key")
        if not SYSTEM:
            took, n, same = echo(8, 3)
            check(same, f"8 MB while the key changes: SHA-256 {'equal' if same else 'NOT equal'}")


def keys():
    """That the emulated chip is strict: whoever puts a wrong key into it is cut off."""
    with Pi() as pi:
        pi.online()
        check(pi.tell("rxkey1 000000000000 ccmp:000102030405060708090A0B0C0D0E0F@000000000000") == "yes",
              "a wrong group key goes into the chip")
        ping(1)
        unicast = ping(5)
        forget()
        check(pi.get("state") == "joined" and unicast == 5 and not ping(3),
              f"state \"joined\", not \"online\": frames for it alone get through ({unicast} of 5), broadcasts do not")
    with Pi() as pi:
        pi.online()
        def talk():                                            # a transfer, so that the Pi has something to say too
            try:
                echo(40)
            except OSError:
                pass
        threading.Thread(target=talk, daemon=True).start()
        time.sleep(1)
        pi.tell("txkey 00005E0053A0 ccmp:000102030405060708090A0B0C0D0E0F@000000000000")
        time.sleep(0.2)                                        # what had the right key already still goes out
        tx, silent = pi.get("tx-frames"), not ping(5)
        r, _ = within(15, lambda: "to the AP: encrypted with another key" in pi.log())
        check(pi.get("state") == "joined" and silent and bool(r) and pi.get("tx-frames") == tx,
              "with a wrong pairwise key nothing gets through, in no direction")


def refused_for_password(pi, seconds=60):
    r, took = within(seconds, lambda: "wrong password" in pi.get("refused"))
    return check(bool(r), f"refused after {took} s: \"{pi.get('refused')}\"")


def wrong():
    with Pi(password="starry-nigth") as pi:
        refused_for_password(pi)
        time.sleep(8)
        check(pi.get("state") != "online" and pi.get("tx-frames") == pi.get("rx-frames") == 0 and "DHCP" not in pi.dhcp() and not ping(3),
              f"no frame got through, no address; state \"{pi.get('state')}\"")
    with Pi(name="nobody-has-this") as pi:
        within(30, lambda: "bcm43455_scan" in pi.log())
        time.sleep(12)
        check(pi.get("state") == "idle" and pi.get("tx-frames") == 0, "a network that is not there: it goes on looking")


def change():
    with Pi() as pi:
        pi.online()
        pi.set("passphrase", "another-one")
        r, took = within(5, lambda: pi.get("state") != "online")
        check(bool(r) and not ping(2), f"the access point gets another password: the Pi is out after {took} s")
        refused_for_password(pi)
        pi.set("passphrase", "starry-night")
        r, took = pi.online(120)
        check(bool(r) and pi.get("refused") == "", f"and the old one again: online after {took} s")


def off():
    with Pi() as pi:
        pi.online()
        pi.set("up", False)
        check(not ping(2), "the access point goes off: silence at once")
        r, took = within(60, lambda: pi.get("state") == "idle")
        check(bool(r), f"the chip notices after {took} s")
        time.sleep(5)
        pi.set("up", True)
        r, took = pi.online(120)
        check(bool(r), f"on again: online after {took} s")
        for n in range(3):                                     # shorter than the station needs to notice it
            pi.set("up", False)
            time.sleep(1)
            pi.set("up", True)
        r, took = pi.back()
        check(bool(r), f"three short interruptions: online after {took} s")


def channel():
    with Pi() as pi:
        pi.online()
        for n in (11, 1):
            pi.set("channel", n)
            within(5, lambda: pi.get("state") != "online")
            r, took = pi.online(120)
            check(bool(r), f"the access point moves to channel {n}: online again after {took} s")
        pi.set("ssid", "another-name")
        r, _ = within(5, lambda: pi.get("state") != "online")
        time.sleep(10)
        check(bool(r) and pi.get("state") == "idle", "it gets another name: the Pi does not follow")


def restart():
    for keeps, how in ((False, "and its chip is as new"), (True, "but its chip runs on, and keeps its address on the bus")):
        with Pi(keeps_power=keeps) as pi:
            pi.online()
            pi.qmp("system_reset")
            r, took = within(30, lambda: pi.log().count("bcm43455_arrived firmware") == 2)
            check(bool(r), f"the computer starts again, {how}: it gets its firmware a second time, {took} s later")
            r, took = pi.online()
            check(bool(r) and ping(20) == 20, f"online again after {took} s more, though the access point heard no goodbye")


def noise():
    """Electric noise on the lines to the chip: some commands do not reach it."""
    with Pi() as pi:
        pi.online()
        pi.set("noise", 5)
        n = ping(500, 1000)
        check(n >= 400, f"5 of 1000 commands for the chip get lost: {n} of 500 pings come back")
        if SYSTEM:
            came = []
            while len(came) < 60 and came.count(False) < 4:
                came.append("</html>" in sh("curl", "-s", "-m", "15", f"http://{PI}/").stdout)
            check(came.count(True) >= 57, f"its page arrives {came.count(True)} of {len(came)} times")
        else:
            took, _, same = echo(1, 6)
            check(same, f"1 MB there and back in {took:.1f} s: SHA-256 {'equal' if same else 'NOT equal'}")
        pi.set("noise", 0)
        r, took = pi.back()
        check(bool(r) and ping(50) == 50, f"without noise all is as before, {took} s later")
        if not SYSTEM:                                         # each packet that breaks off has 2 KB of memory
            time.sleep(4)
            errors, free = pi.serial().count("wlan: I/O error"), pi.free()
            pi.set("noise", 30)
            ping(500, 1000)
            pi.set("noise", 0)
            pi.back()
            time.sleep(4)
            errors, lost = pi.serial().count("wlan: I/O error") - errors, free - pi.free()
            check(errors > 50 and lost < errors, f"{errors} errors on the bus cost {lost} KB of memory")


def dead():
    with Pi(noise=1000) as pi:
        r, _ = within(20, lambda: "did not start" in pi.serial())
        pi.set("noise", 0)
        check(bool(r) and bool(pi.online()[0]), "the chip answers only when the driver tries to start it for the second time: online")
    with Pi() as pi:
        check(bool(pi.back()[0]), "connected, and the computer says so too")
        pi.set("noise", 1000)
        r, took = within(60, lambda: not pi.link())
        check(r, f"then the chip says nothing any more: the computer knows after {took} s that it is not connected")
        time.sleep(10)
        if not SYSTEM:
            free, said = pi.free(), pi.tell("300*country TH", 90)          # each one gives up after about 0.1 s
            time.sleep(3)
            lost = free - pi.free()
            check(said == "no" and lost < 20, f"and it lives on: 300 commands for the chip: \"{said}\", and {lost} KB of memory less")
        pi.set("noise", 0)
        r, took = pi.back()
        check(bool(r), f"the chip is back: online after {took} s")


def open_():
    with Pi(password="", passphrase="") as pi:
        r, took = pi.online()
        check(bool(r), f"an open network: online after {took} s")
        check(f"DHCPACK(tap1) {PI} 00:00:5e:00:53:02" in pi.dhcp() and ping(50, 1400) == 50, "address and pings as with WPA2")
        if not SYSTEM:
            took, n, same = echo(4, 5)
            check(same, f"4 MB there and back: SHA-256 {'equal' if same else 'NOT equal'}")
        pi.set("up", False)
        r, took = within(60, lambda: pi.get("state") == "idle")
        pi.set("up", True)
        check(bool(r) and bool((r := pi.online(60))[0]), f"off, which it notices after {took} s, and on again: online after {r[1]} s")
    with Pi(name="cafe 1st floor", password="", ssid="cafe 1st floor", passphrase="") as pi:
        check(bool(pi.online(30)[0]), "an open network with spaces in its name")
    with Pi(password="") as pi:
        r, _ = within(40, lambda: pi.get("refused"))
        check(bool(r) and pi.get("state") == "idle" and pi.get("tx-frames") == 0, f"without a password into a network that has one: {r}")
    with Pi(passphrase="") as pi:
        within(40, lambda: "bcm43455_scan" in pi.log())
        time.sleep(10)
        check(pi.get("state") != "online" and pi.get("tx-frames") == 0,
              f"with a password into an open network: not joined. {pi.get('refused')}")


def room():
    """Behind the access point: tap1, and a DHCP server that has this one address."""
    for c in (f"ip tuntap add dev tap1 mode tap user {USER}", f"ip addr add {HOST}/24 dev tap1", "ip link set tap1 up"):
        subprocess.run(c.split(), check=True)
    DNSMASQ.touch()
    subprocess.Popen(["dnsmasq", "--keep-in-foreground", "--interface=tap1", "--bind-interfaces", "--except-interface=lo", "--user=root",
                      "--no-resolv", "--no-hosts", "--port=0", "--dhcp-leasefile=/tmp/leases", f"--dhcp-range={PI},{PI},1h",
                      "--dhcp-authoritative", "--log-dhcp", f"--log-facility={DNSMASQ}"])


def inside(args):
    global USER, SYSTEM, OUT, RUN, DNSMASQ, part
    USER, SYSTEM = int(args[0]), "/work/out/rpi-flow-baremetal.img" if "--system" in args else None
    OUT, DNSMASQ = pathlib.Path("/work/wifi"), pathlib.Path("/tmp/dnsmasq.log")
    RUN = OUT / "run"
    room()
    for part in [a for a in args[1:] if a != "--system"] or (WITH_SYSTEM if SYSTEM else PARTS):
        try:
            globals()[{"open": "open_"}.get(part, part)]()
        except (RuntimeError, OSError, ValueError, TypeError, subprocess.CalledProcessError) as e:
            check(False, f"{type(e).__name__}: {e}")
    print("all is well" if not failed else f"{failed} FAILED", flush=True)
    return failed != 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if {"-h", "--help"} & set(a):
        sys.exit(__doc__)
    sys.exit(inside(a[1:]) if a[:1] == ["--inside"] else outside(a))
