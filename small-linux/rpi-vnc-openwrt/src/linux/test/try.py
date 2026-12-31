"""try.py PROGRAMS EMPTY_FOLDER: the Linux side of the viewer, compiled with checks for memory errors (src/linux/build here), with played
hardware (fake.c). In the tool box, without a network:
  docker run --rm --network none --memory 2g -v $PWD:/r:ro -v AN_EMPTY_DIRECTORY:/t $(cat .work/tools-tag) python3 -I /r/src/linux/test/try.py /r/.work/viewer-here /t"""
import hashlib, os, pathlib, random, signal, socket, struct, subprocess, sys, threading, time

PROGRAMS, HERE = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
os.chdir(HERE)
EV_SYN, EV_KEY, EV_REL, EV_ABS, SHIFT, A, LEFT, MIDDLE, TOUCH = 0, 1, 2, 3, 42, 30, 0x110, 0x112, 0x14a
failed = 0


def check(good, what, more=""):
    global failed
    failed += not good
    print(f"{'ok    ' if good else 'FAILED'} {what}" + ("" if good else f": {more}"), flush=True)


def wait(found, seconds=8):
    end = time.time() + seconds
    while time.time() < end:
        if r := found():
            return r
        time.sleep(0.02)
    return found()


class Server(threading.Thread):                                # just enough of VNC: one picture, and it writes down keys and pointer
    def __init__(self, w, h, port=5900):
        super().__init__(daemon=True)
        self.w, self.h, self.heard, self.logins = w, h, [], 0
        self.pixels = random.Random(7).randbytes(w * h * 4)
        self.pixels = bytes(b if i % 4 < 3 else 0 for i, b in enumerate(self.pixels))
        self.listen = socket.create_server(("127.0.0.1", port), reuse_port=True)
        self.line = None
        self.start()

    def run(self):
        while True:
            try:
                self.line, _ = self.listen.accept()
            except OSError:
                return
            try:
                self.talk(self.line)
            except (OSError, EOFError):
                pass

    def talk(self, s):
        def get(n):
            data = b""
            while len(data) < n:
                if not (more := s.recv(n - len(data))):
                    raise EOFError
                data += more
            return data
        s.sendall(b"RFB 003.008\n"); get(12); s.sendall(b"\1\1"); get(1); s.sendall(bytes(4)); get(1)
        s.sendall(struct.pack(">HH", self.w, self.h) + struct.pack(">BBBBHHHBBB3x", 32, 24, 0, 1, 255, 255, 255, 16, 8, 0) + struct.pack(">I", 4) + b"fake")
        self.logins += 1
        sent = False
        while True:
            kind = get(1)[0]
            if kind == 0: get(19)
            elif kind == 2: get(1), get(4 * struct.unpack(">H", get(2))[0])
            elif kind == 3:
                changes, x, y, w, h = struct.unpack(">BHHHH", get(9))
                if not changes and w * h > 1 or not sent:
                    s.sendall(struct.pack(">BxHHHHHi", 0, 1, 0, 0, self.w, self.h, 0) + self.pixels)
                    sent = True
            elif kind == 4:
                down, key = struct.unpack(">BxxI", get(7))
                self.heard.append((key, bool(down)))
            elif kind == 5:
                buttons, x, y = struct.unpack(">BHH", get(5))
                self.heard.append((buttons, x, y))

    def stop(self):
        self.listen.shutdown(socket.SHUT_RDWR)
        self.listen.close()
        if self.line: self.line.close()


class Pi:
    def __init__(self, program="cable", card="server = 127.0.0.1\n", monitor="640x400x32 16", port="127.0.0.1", late=False):
        for f in HERE.iterdir():
            if f.name.startswith(("event", "down", "port")): f.unlink()
        pathlib.Path("vnc.txt").write_text(card)
        pathlib.Path("monitor").write_text(monitor)
        size = monitor.split()[0].split("x")
        self.w, self.h, self.bits = map(int, size)
        self.row = self.w * self.bits // 8 + 64
        pathlib.Path("later" if late else "screen").write_bytes(bytes(1920 * 1080 * 4 + 64 * 1080))
        self.port(port)
        self.log_file = open("log", "w+")
        env = {"PATH": os.environ["PATH"], "CATLAB_SCREEN": str(HERE / "screen"), "CATLAB_CARD": str(HERE / "vnc.txt"),
               "ASAN_OPTIONS": "detect_stack_use_after_return=0", "UBSAN_OPTIONS": "print_stacktrace=1"}
        self.process = subprocess.Popen([PROGRAMS / program, "view"], stdout=self.log_file, stderr=self.log_file, stdin=subprocess.DEVNULL, env=env)
        self.lines, self.red = {}, 16

    def port(self, how):
        pathlib.Path("port.new").write_text(how)
        os.rename("port.new", "port")

    def log(self): return pathlib.Path("log").read_text()

    def plug(self, n):
        name = f"event{n}"
        os.mkfifo(name)
        self.lines[n] = os.open(name, os.O_RDWR)
        return wait(lambda: self.log().count(["input: Keys (keyboard)", "input: Tablet (points", "input: Mouse (mouse)", "input: Glass (touch screen)"][n]) > 0)

    def unplug(self, n):
        os.unlink(f"event{n}")
        os.close(self.lines.pop(n))

    def send(self, n, *events):
        os.write(self.lines[n], b"".join(struct.pack("qqHHi", 0, 0, *e) for e in (*events, (EV_SYN, 0, 0))))

    def row_at(self, y):
        with open("screen", "rb") as f:
            f.seek(y * self.row)
            return f.read(self.w * self.bits // 8)

    def viewer(self):                                          # the process that draws
        return int(pathlib.Path(f"/proc/{self.process.pid}/task/{self.process.pid}/children").read_text().split()[0])

    def off(self):
        self.process.terminate()
        self.process.wait()
        text = self.log()
        check("ERROR: AddressSanitizer" not in text and "runtime error" not in text, "   no memory error", text[-3000:])


def shown(pi, server, turn=0):                                 # every pixel, in the format of the monitor
    p = server.pixels
    rows = [[(p[i + 2], p[i + 1], p[i]) for i in range(y * server.w * 4, (y + 1) * server.w * 4, 4)] for y in range(server.h)]
    for _ in range(turn // 90): rows = list(zip(*rows[::-1]))  # a quarter to the right
    for y, px in enumerate(rows):
        got = pi.row_at(y)
        if pi.bits == 16: row = b"".join(struct.pack("<H", (r >> 3) << 11 | (g >> 2) << 5 | b >> 3) for r, g, b in px)
        elif pi.red == 0: row = b"".join(bytes((r, g, b, 255)) for r, g, b in px)
        else: row = b"".join(bytes((b, g, r, 255)) for r, g, b in px)
        if row != got: return False
    return True


for monitor, rotate, turn in (("640x400x32 16", "", 0), ("640x400x32 0", "", 0), ("640x400x16 11 fixed", "", 0),       # fixed: it has no other mode
                              ("400x640x32 16", "", 90), ("400x640x16 11 fixed", 90, 90), ("400x640x32 0", 270, 270), ("640x400x32 16", 180, 180)):
    server, pi = Server(640, 400), Pi(monitor=monitor, card=f"server = 127.0.0.1\nrotate = {rotate}\n")
    pi.red = int(monitor.split()[1])
    wait(lambda: "PICTURE" in pi.log())
    check(wait(lambda: "PICTURE" in pi.log() and shown(pi, server, turn), 3), f"picture on a monitor with {monitor}, rotate = {rotate}: turned by {turn}", pi.log())
    if turn % 180:                                             # and the finger on this pixel of the monitor is at that one of the picture
        pi.plug(3)
        time.sleep(0.6)                                        # before that it counts for nobody, see below
        for (x, y), (to_x, to_y) in {90: {(399, 0): (0, 0), (0, 639): (639, 399), (390, 20): (20, 9)}, 270: {(0, 639): (0, 0), (399, 0): (639, 399), (9, 619): (20, 9)}}[turn].items():
            server.heard.clear()
            pi.send(3, (EV_ABS, 0, x), (EV_ABS, 1, y), (EV_KEY, TOUCH, 1)); pi.send(3, (EV_KEY, TOUCH, 0))
            check(wait(lambda: server.heard[-2:] == [(1, to_x, to_y), (0, to_x, to_y)], 3), f"   a finger at {x},{y}: {to_x},{to_y} of the picture", server.heard)
    pi.off(); server.stop()

os.rename("screen", "later")                                   # a Touch Display 2: Linux has it after some seconds only
server, pi = Server(640, 400), Pi(late=True)
time.sleep(1.5)
early = "PICTURE" in pi.log()
os.rename("later", "screen")
check(wait(lambda: "PICTURE" in pi.log()) and not early and shown(pi, server), "a screen that comes after the program has started", pi.log())
pi.off(); server.stop()

server, pi = Server(640, 400), Pi()                            # what is pressed just before the picture comes was meant for the screen before
pi.plug(0), pi.plug(1)
wait(lambda: "PICTURE" in pi.log())
server.heard.clear()
pi.send(1, (EV_ABS, 0, 100 + 16384), (EV_ABS, 1, 100), (EV_KEY, LEFT, 1)); pi.send(0, (EV_KEY, A, 1)); pi.send(0, (EV_KEY, A, 0))
time.sleep(0.7)
pi.send(1, (EV_KEY, LEFT, 0)); time.sleep(0.3)
check(not [e for e in server.heard if e[0] == 1 or e[0] == 0x61], "a click and a key in the first half second of the picture: for nobody", server.heard)
server.heard.clear()
pi.send(1, (EV_KEY, LEFT, 1)); pi.send(1, (EV_KEY, LEFT, 0)); pi.send(0, (EV_KEY, A, 1)); pi.send(0, (EV_KEY, A, 0))
check(wait(lambda: (0x61, False) in server.heard and [e[0] for e in server.heard if len(e) == 3] == [1, 0]), "... and after it they count", server.heard)
pi.off(); server.stop()

server, pi = Server(640, 400), Pi()
wait(lambda: "PICTURE" in pi.log())
check(pi.plug(0) and pi.plug(1) and pi.plug(2), "keyboard, tablet and mouse plugged in while it runs", pi.log())
server.heard.clear()
pi.send(0, (EV_KEY, A, 1)); pi.send(0, (EV_KEY, A, 2)); pi.send(0, (EV_KEY, A, 0))
check(wait(lambda: server.heard == [(0x61, True), (0x61, False)]), "a", server.heard)
server.heard.clear()
pi.send(0, (EV_KEY, SHIFT, 1)); pi.send(0, (EV_KEY, A, 1)); pi.send(0, (EV_KEY, A, 0)); pi.send(0, (EV_KEY, SHIFT, 0))
check(wait(lambda: server.heard == [(0xffe1, True), (0x41, True), (0x41, False), (0xffe1, False)]), "Shift and a", server.heard)
want = {59: 0xffbe, 88: 0xffc9, 28: 0xff0d, 1: 0xff1b, 14: 0xff08, 15: 0xff09, 57: 0x20, 103: 0xff52, 108: 0xff54, 105: 0xff51, 106: 0xff53,
        102: 0xff50, 107: 0xff57, 104: 0xff55, 109: 0xff56, 111: 0xffff, 29: 0xffe3, 97: 0xffe4, 56: 0xffe9, 125: 0xffeb, 2: 0x31, 11: 0x30, 53: 0x2f, 12: 0x2d}
for code, key in want.items():
    server.heard.clear()
    pi.send(0, (EV_KEY, code, 1)); pi.send(0, (EV_KEY, code, 0))
    if not wait(lambda: server.heard == [(key, True), (key, False)], 3): check(False, f"key {code}", server.heard)
check(True, f"{len(want)} other keys")
server.heard.clear()
seven = [30, 48, 46, 32, 18, 33, 34]
for code in seven: pi.send(0, (EV_KEY, code, 1))
for code in seven: pi.send(0, (EV_KEY, code, 0))
time.sleep(0.5)
check(len(server.heard) == 12 and {k for k, d in server.heard if d} == {k for k, d in server.heard if not d}, "seven keys at once: six of them, and all go up", server.heard)

server.heard.clear()
pathlib.Path("down").write_text("48")                          # Linux had to drop some events: "b" is down now
pi.send(0, (EV_SYN, 3, 0)); pi.send(0)
check(wait(lambda: (0x62, True) in server.heard), "after lost events it looks which keys are down", server.heard)
os.unlink("down"); pi.send(0, (EV_KEY, 48, 0))
check(wait(lambda: (0x62, False) in server.heard), "... and that one goes up", server.heard)

server.heard.clear()
pi.send(1, (EV_ABS, 0, 100 + 16384), (EV_ABS, 1, 100))
check(wait(lambda: server.heard and server.heard[-1] == (0, 320, 0)), "tablet: a place", server.heard)
pi.send(1, (EV_ABS, 0, 100), (EV_ABS, 1, 32867), (EV_KEY, LEFT, 1))
check(wait(lambda: server.heard[-1] == (1, 0, 399)), "tablet: a click at another place", server.heard)
pi.send(1, (EV_KEY, LEFT, 0))
check(wait(lambda: server.heard[-1] == (0, 0, 399)), "tablet: button up", server.heard)
pi.send(2, (EV_REL, 0, 15), (EV_REL, 1, -9))
check(wait(lambda: server.heard[-1] == (0, 15, 390)), "mouse: moves from there", server.heard)
server.heard.clear()
pi.send(2, (EV_REL, 8, 1)); pi.send(2, (EV_REL, 8, -1))
check(wait(lambda: [b for b, *_ in server.heard if b] == [8, 16]), "mouse: wheel away and back", server.heard)
server.heard.clear()
pi.send(2, (EV_KEY, MIDDLE, 1)); time.sleep(0.2); pi.send(0, (EV_KEY, A, 1)); time.sleep(0.2)
pi.unplug(2); pi.unplug(0)
check(wait(lambda: (0x61, False) in server.heard and server.heard[-1] and any(e == (0, 15, 390) for e in server.heard)), "unplugged while something is down: it goes up",
      server.heard)
check(wait(lambda: "input: Keys is gone" in pi.log() and "input: Mouse is gone" in pi.log()), "both are gone", pi.log())
check(pi.plug(0), "the keyboard is back")

n = server.logins
server.line.shutdown(socket.SHUT_RDWR)
check(wait(lambda: server.logins == n + 1 and pi.log().count("PICTURE") >= 2), "the server hangs up: connected again", pi.log())
pi.port("out")
check(wait(lambda: "the network cable is out" in pi.log(), 10), "cable out", pi.log())
pi.port("127.0.0.1")
check(wait(lambda: server.logins == n + 2, 10), "cable in: connected again", pi.log())

viewer = pi.viewer()
os.kill(viewer, signal.SIGKILL)
check(wait(lambda: "it has ended (signal 9), and starts again" in pi.log() and server.logins == n + 3, 12), "the viewer dies: a new one", pi.log())
os.kill(pi.viewer(), signal.SIGSTOP)
check(wait(lambda: "viewer: it hangs" in pi.log() and server.logins == n + 4, 40), "the viewer hangs: a new one", pi.log())
pi.off(); server.stop()

pi = Pi(card="server = not-there.example\n")                   # there is no DNS server at all here
check(wait(lambda: "There is no computer with this name" in pi.log(), 20), "a name that nobody knows", pi.log())
pi.off()
pi = Pi(card="server = 127.0.0.1:5999\n")
check(wait(lambda: "The computer is there, but no VNC server runs on it" in pi.log(), 10), "nobody listens at that port", pi.log())
pi.off()


class Supplicant(threading.Thread):                            # wpa_supplicant's answers
    def __init__(self):
        super().__init__(daemon=True)
        os.makedirs("/var/run/wpa_supplicant", exist_ok=True)
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.s.bind("/var/run/wpa_supplicant/wlan0")
        self.state, self.air, self.friend = "SCANNING", "", None
        self.start()

    def run(self):
        while True:
            question, who = self.s.recvfrom(1000)
            self.friend = who
            if question == b"ATTACH": answer = "OK\n"
            elif question == b"STATUS": answer = f"bssid=02:00:00:00:00:01\nfreq=5180\nwpa_state={self.state}\naddress=02:00:00:00:00:02\n"
            else: answer = "bssid / frequency / signal level / flags / ssid\n" + self.air
            self.s.sendto(answer.encode(), who)


CARD = 'server = 127.0.0.1\nwifi = Caf\u00e9 "9" \\ here\nwifi_password = secret words\nwifi_country = TH\n'
NAME = r'Caf\xc3\xa9 \"9\" \\ here'
server, air, pi = Server(640, 400), Supplicant(), Pi("wifi", card=CARD, port="off")
check(wait(lambda: "Looking for the Wi-Fi network" in pi.log()), "Wi-Fi: looks for the network", pi.log())
air.air = f"02:00:00:00:00:09\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\tOther\n02:00:00:00:00:01\t5180\t-50\t[ESS]\t{NAME}\n"
check(wait(lambda: "This Wi-Fi network has no WPA2" in pi.log(), 20), "Wi-Fi: it is open", pi.log())
air.air = "02:00:00:00:00:09\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\tOther\n"
check(wait(lambda: "The Wi-Fi network is not there" in pi.log(), 20), "Wi-Fi: it is not there", pi.log())
air.air += f"02:00:00:00:00:01\t5180\t-50\t[WPA2-PSK-CCMP][ESS]\t{NAME}\n"
air.state = "4WAY_HANDSHAKE"
check(wait(lambda: "Joining the Wi-Fi network" in pi.log()), "Wi-Fi: joins", pi.log())
air.state = "DISCONNECTED"
air.s.sendto(b'<3>CTRL-EVENT-SSID-TEMP-DISABLED id=0 ssid="x" auth_failures=1 duration=10 reason=WRONG_KEY', air.friend)
check(wait(lambda: "The Wi-Fi network refuses this Pi" in pi.log()), "Wi-Fi: wrong password", pi.log())
air.state = "COMPLETED"
check(wait(lambda: "Wi-Fi: joined, 5180 MHz" in pi.log()), "Wi-Fi: joined", pi.log())
refusals = pi.log().count("refuses this Pi")
air.state = "SCANNING"
air.s.sendto(b'<3>CTRL-EVENT-SSID-TEMP-DISABLED id=0 ssid="x" auth_failures=1 duration=10 reason=CONN_FAILED', air.friend)
time.sleep(3)
missing = pi.log().count("The Wi-Fi network is not there")
air.air = "02:00:00:00:00:09\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\tOther\n"
check(wait(lambda: pi.log().count("The Wi-Fi network is not there") > missing, 20) and pi.log().count("refuses this Pi") == refusals, "Wi-Fi: switched off: not there, and nobody has refused us", pi.log())
air.air += f"02:00:00:00:00:01\t5180\t-50\t[WPA2-PSK-CCMP][ESS]\t{NAME}\n"
air.s.sendto(b'<3>CTRL-EVENT-SSID-TEMP-DISABLED id=0 ssid="x" auth_failures=3 duration=60 reason=CONN_FAILED', air.friend)
check(wait(lambda: pi.log().count("refuses this Pi") > refusals), "Wi-Fi: there, and does not take us three times: refused", pi.log())
air.state = "COMPLETED"
check(wait(lambda: pi.log().count("Wi-Fi: joined, 5180 MHz") == 2), "Wi-Fi: joined again", pi.log())
pi.port("127.0.0.1")
check(wait(lambda: "PICTURE" in pi.log()), "Wi-Fi: picture", pi.log())
pi.off()

def key(password, name): return hashlib.pbkdf2_hmac("sha1", password.encode(), name.encode(), 4096, 32).hex()


for name, card, want in (
    ("cable", "address = 192.0.2.10/24\ngateway = 192.0.2.1\ndns = 192.0.2.53\n",
     ["cable", "option device 'eth0'", "proto 'static'", "ipaddr '192.0.2.10'", "netmask '255.255.255.0'", "gateway '192.0.2.1'", "dns '192.0.2.53'"]),
    ("cable", "", ["cable", "option device 'eth0'", "proto 'dhcp'"]),
    ("cable", CARD, ["wifi", "option device 'wlan0'", "proto 'dhcp'", "country=TH", "psk=" + key("secret words", 'Café "9" \\ here'), "ssid=" + 'Café "9" \\ here'.encode().hex()]),
    ("cable", 'wifi = n\nwifi_password = 19" radio #1\nwifi_country = TH\n', ["wifi", "psk=" + key('19" radio #1', "n")]),
    ("cable", f"wifi = {'n' * 32}\nwifi_password = {'p' * 63}\nwifi_country = TH\n", ["wifi", "psk=" + key("p" * 63, "n" * 32)]),
    ("cable", f"wifi = n\nwifi_password = {'0f' * 32}\nwifi_country = TH\n", ["wifi", "psk=" + "0f" * 32]),
    ("cable", "wifi = x\n", ["wifi", "option device 'wlan0'"]),
):
    for f in "network", "wpa.conf":
        if os.path.exists(f): os.unlink(f)
    pathlib.Path("vnc.txt").write_text(card)
    r = subprocess.run([PROGRAMS / name, "config", str(HERE)], capture_output=True, text=True, env={"CATLAB_CARD": str(HERE / "vnc.txt")})
    all = r.stdout + "".join(pathlib.Path(f).read_text() for f in ("network", "wpa.conf") if os.path.exists(f))
    check(all.startswith(want[0]) and all.count("wifi" if want[0] == "cable" else "cable") == 0 and not [w for w in want if w not in all], f"config: {card.splitlines()[:1]}", all + r.stderr)
print("all passed" if not failed else f"{failed} failed")
sys.exit(failed != 0)
