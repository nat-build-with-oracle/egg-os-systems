#!/usr/bin/env python3
"""The page of tools/live in a real browser (Chrome, without a window), with a tone in place of a microphone.

  test/live.py               all parts, against a room without an emulator: live-room.py in the tool box. About 7 minutes
  test/live.py PART...       only these; "test/live.py list" shows them
  test/live.py --url http://127.0.0.1:6400/ [--qmp FOLDER/qmp.sock]
                             the page of a Pi that runs: its picture, its state, keyboard and mouse, and that the Pi itself hears the tone.
                             With --qmp also through ./run: it records the tone on its card, and that must be whole. And if it has a HAT
                             (run up --hat 2), the Go Mic gets pulled out: then it must hear the tone there

Pictures of the page land in .work/live/. It ends with 0 only if every line says ok. Needs docker, Python and Chrome, and about 1 GB of
memory: Chrome runs under a limit of 1.5 GB without swap.
"""
import base64, itertools, json, math, os, pathlib, queue, random, re, shutil, signal, socket, struct, subprocess, sys, tempfile, threading
import time, types, urllib.request, wave

LAB = pathlib.Path(__file__).resolve().parent.parent
WORK = pathlib.Path(os.environ.get("RPI_FLOW_WORK", LAB / ".work")).resolve()
OUT = WORK / "live"
CHROME = os.environ.get("CHROME", "/usr/bin/google-chrome")
# Those with a mouse first: a page that was a phone once never gets the mouse back
SIZES = {"desktop": (1440, 900, 1), "large": (1920, 1080, 1), "huge": (2560, 1440, 1), "laptop": (1280, 640, 2),
         "window": (820, 700, 1), "window-high": (768, 1024, 1),
         "phone": (390, 844, 3), "phone-bars": (390, 664, 3), "phone-small": (360, 640, 2), "phone-side": (844, 390, 3)}
# The tone, another one in each ear: Hz, and how loud (1: as loud as it gets). Not 1000 Hz: 10 ms of that are ten whole waves, and nobody
# would see it when a packet gets lost
LEFT, RIGHT = (1007, 0.5), (1511, 0.25)
failed = []


def say(good, what, more=""):
    print(f"{'ok    ' if good else 'FAILED'} {what}{f': {more}' if more != '' else ''}", flush=True)
    if not good:
        failed.append(what)
    return good


def until(found, seconds=10, step=0.05):
    """What found() says as soon as it is something, or the last nothing."""
    end = time.monotonic() + seconds
    while not (r := found()) and time.monotonic() < end:
        time.sleep(step)
    return r


def steady(listen):
    """For what a computer that is too busy can spoil: it stops browser, server and stub for a moment. listen() gives lines for say(), and
    gets asked until all of them are good, five times at most. It tells each time; a real fault is there each time."""
    for left in range(4, -1, -1):
        lines = listen()
        if not left or all(good for good, *_ in lines):
            break
        print("       not good yet:", *(f"{what}: {more}" for good, what, more in lines if not good), sep="\n         ", flush=True)
    for line in lines:
        say(*line)


# ---- Chrome. Its orders go through a pipe: a port could be used by anybody on this computer

class Chrome:
    def __init__(self, url, allowed=True):
        self.url, self.folder = url, tempfile.mkdtemp(prefix="chrome-", dir=OUT)
        (read, self.to), (self.back, write) = os.pipe(), os.pipe()
        self.process = subprocess.Popen([
            "systemd-run", "--user", "--scope", "--quiet", "--collect", "-p", "MemoryMax=1500M", "-p", "MemorySwapMax=0",
            "bash", "-c", f'exec "$@" 3<&{read} 4>&{write}', "bash", CHROME, "--headless=new", "--remote-debugging-pipe",
            f"--user-data-dir={self.folder}", "--no-first-run", "--no-default-browser-check", "--disable-background-networking",
            "--disable-component-update", "--disable-sync", "--disable-extensions", "--hide-scrollbars", "--use-angle=swiftshader",
            "--enable-unsafe-swiftshader", "--use-fake-device-for-media-stream", f"--use-file-for-fake-audio-capture={tone_file()}",
            "--blink-settings=primaryHoverType=2,availableHoverTypes=2,primaryPointerType=4,availablePointerTypes=4",           # a mouse
            *(["--use-fake-ui-for-media-stream"] if allowed else []), "about:blank"],                   # says yes to each question
            pass_fds=(read, write), stdin=subprocess.DEVNULL, stdout=open(OUT / "chrome.log", "ab"), stderr=subprocess.STDOUT)
        os.close(read), os.close(write)
        self.count, self.answers, self.pages, self.lock = 0, {}, {}, threading.Lock()
        threading.Thread(target=self.listen, daemon=True).start()

    def listen(self):
        rest = b""
        while data := os.read(self.back, 1 << 20):
            *whole, rest = (rest + data).split(b"\0")
            for m in map(json.loads, whole):
                if "id" in m:
                    self.answers.pop(m["id"]).put(m)
                elif page := self.pages.get(m.get("sessionId")):
                    page.event(m["method"], m["params"])

    def call(self, method, session=None, **params):
        with self.lock:
            self.count += 1
            box = self.answers[self.count] = queue.Queue()
            m = {"id": self.count, "method": method, "params": params, **({"sessionId": session} if session else {})}
            data = json.dumps(m).encode() + b"\0"
            while data:
                data = data[os.write(self.to, data):]
        try:
            m = box.get(timeout=30)
        except queue.Empty:
            raise RuntimeError(f"Chrome does not answer: {method}; see {OUT}/chrome.log") from None
        if "error" in m:
            raise RuntimeError(f"{method}: {m['error']['message']}")
        return m["result"]

    def quit(self):
        try:
            self.call("Browser.close")
            self.process.wait(10)
        except (RuntimeError, OSError, subprocess.TimeoutExpired):
            self.process.kill()
        shutil.rmtree(self.folder, ignore_errors=True)


class Page:
    """before: JavaScript that runs before that of the page, in place of hardware that is not here"""
    shift = False

    def __init__(self, chrome, size="desktop", before="", url=None):
        self.chrome, self.wrong, self.thrown, self.asked, self.changed = chrome, [], [], [], False
        self.target = chrome.call("Target.createTarget", url="about:blank")["targetId"]
        self.session = chrome.call("Target.attachToTarget", targetId=self.target, flatten=True)["sessionId"]
        chrome.pages[self.session] = self
        for part in ("Page", "Runtime", "Network", "Log"):
            self.call(f"{part}.enable")
        self.size(size)
        for script in filter(None, (COUNT, HOLES, before)):
            self.call("Page.addScriptToEvaluateOnNewDocument", source=script)
        for _ in range(3):                                     # Chrome stops loading when a network comes or goes: some container's, too
            self.wrong, self.asked, self.changed = [], [], False
            self.call("Page.navigate", url=url or chrome.url)
            if until(lambda: self.js("document.readyState === 'complete' && document.getElementById('rest')?.hidden")):
                break
            if not self.changed:
                raise RuntimeError(f"the page shows no screen: {self.js('document.body.innerText')!r} {self.wrong}")

    def call(self, method, **params):
        return self.chrome.call(method, self.session, **params)

    def event(self, method, p):
        if method in ("Network.requestWillBeSent", "Network.webSocketCreated"):
            self.asked.append(p["request"]["url"] if "request" in p else p["url"])
        elif method == "Runtime.exceptionThrown":
            self.thrown.append(p["exceptionDetails"].get("exception", {}).get("description") or p["exceptionDetails"]["text"])
            self.wrong.append(self.thrown[-1])
        elif method == "Log.entryAdded" and p["entry"]["level"] == "error":
            self.wrong.append(f"{p['entry']['text']} {p['entry'].get('url', '')}")
        elif method == "Runtime.consoleAPICalled" and p["type"] in ("error", "assert"):
            self.wrong.append(" ".join(str(a.get("value", a.get("description"))) for a in p["args"]))
        self.changed |= any("NETWORK_CHANGED" in w for w in self.wrong)        # not our fault, and the page asks again
        # noVNC tries out H.264, and forgets the picture
        self.wrong = [w for w in self.wrong if "NETWORK_CHANGED" not in w and "VideoFrame was garbage" not in w]

    def js(self, code):
        r = self.call("Runtime.evaluate", expression=code, awaitPromise=True, returnByValue=True)
        if "exceptionDetails" in r:
            raise RuntimeError(f"{code}: {r['exceptionDetails'].get('exception', {}).get('description')}")
        return r["result"].get("value")

    def size(self, name):
        w, h, dots = SIZES[name]
        self.call("Emulation.setDeviceMetricsOverride", width=w, height=h, deviceScaleFactor=dots, mobile="phone" in name)
        if "phone" in name:                                    # with False, too, the page would lose its mouse
            self.call("Emulation.setTouchEmulationEnabled", enabled=True)

    def mouse(self, kind, x, y, buttons=0):
        self.call("Input.dispatchMouseEvent", type=kind, x=x, y=y, button="none" if kind == "mouseMoved" else "left", buttons=buttons,
                  clickCount=1)

    def click(self, what, x=.5, y=.5):                         # x, y: where on it, from 0 to 1
        r = self.js(f"(r => [r.x, r.y, r.width, r.height])(document.querySelector({what!r}).getBoundingClientRect())")
        at = r[0] + r[2] * x, r[1] + r[3] * y
        self.mouse("mouseMoved", *at), self.mouse("mousePressed", *at, 1), self.mouse("mouseReleased", *at)

    def key(self, down, key, code, number, text=""):
        self.shift = down if key == "Shift" else self.shift
        self.call("Input.dispatchKeyEvent", type="keyDown" if down else "keyUp", key=key, code=code, windowsVirtualKeyCode=number,
                  text=text if down else "", modifiers=8 * self.shift)

    def press(self, *key):
        self.key(True, *key), self.key(False, *key)

    def shot(self, name):
        data = self.call("Page.captureScreenshot", format="png")["data"]
        (OUT / f"{name}.png").write_bytes(base64.b64decode(data))
        return data

    def text(self, name):
        return self.js(f"document.getElementById({name!r}).innerText.replaceAll('\\n', ' ')")

    def mode(self, wanted, words="", seconds=10):              # until the microphone is in this state, and the page says these words
        def now():
            return self.js("document.body.dataset.mic") == wanted and words in self.text("how")
        return until(now, seconds) or print(f"       the page says: {self.js('document.body.dataset.mic')}: {self.text('how')}")

    def speak(self):
        self.click("#speak")
        if not self.mode("live", "The Pi hears you", 30):      # "with gaps" for some seconds, if this computer is busy
            raise RuntimeError("the microphone does not get through")

    def close(self):
        time.sleep(.1)                                         # for what comes last
        if self.thrown:
            say(False, "the page's own code failed", self.thrown)
        self.chrome.call("Target.closeTarget", targetId=self.target)


# ---- the tone

def tone_file():
    file = OUT / f"tone-{LEFT[0]}-{RIGHT[0]}.wav"
    if not file.exists():
        def at(i): return (round(32767 * loud * math.sin(2 * math.pi * hz * i / 48000)) for hz, loud in (LEFT, RIGHT))
        with wave.open(str(file), "wb") as w:                  # a second holds whole waves of both: it can be repeated
            w.setnchannels(2), w.setsampwidth(2), w.setframerate(48000)
            w.writeframes(b"".join(struct.pack("<hh", *at(i)) for i in range(48000)) * 60)
    return file


COUNT = """{
    window.pictures = 0;                                       // noVNC asks for the next one when it has one
    const send = WebSocket.prototype.send;
    WebSocket.prototype.send = function (data) {
        window.pictures += data.length === 10 && data[0] === 3;
        return send.call(this, data);
    };
}"""

HOLES = """{
    window.holes = [];                                         // when the tone broke off before our page got it: as look_at() finds it
    const source = AudioContext.prototype.createMediaStreamSource;
    const ear = URL.createObjectURL(new Blob([`registerProcessor('ear', class extends AudioWorkletProcessor {
        follows = 2 * Math.cos(2 * Math.PI * HZ / sampleRate);
        a = 0; b = 0; good = 0;
        process([[left = []]]) {
            for (const c of left) {
                const wrong = Math.abs(this.a + c - this.follows * this.b) > .003;
                if (wrong && this.good > 1000) this.port.postMessage(0);
                this.good = wrong ? 0 : this.good + 1;
                this.a = this.b;
                this.b = c;
            }
            return true;
        }
    })`], {type: 'text/javascript'}));
    AudioContext.prototype.createMediaStreamSource = function (stream) {
        window.behind = () => performance.now() - this.currentTime * 1000;     // more each time that Chrome's sound stands still
        const node = source.call(this, stream), connect = to => AudioNode.prototype.connect.call(node, to);
        node.connect = to => {
            this.audioWorklet.addModule(ear).then(() => {
                const e = new AudioWorkletNode(this, 'ear');
                e.port.onmessage = () => window.holes.push(performance.now());
                connect(e).connect(this.destination);
            }, () => { /* the page has stopped before this ear was ready */ });
            return connect(to);
        };
        return node;
    };
}""".replace("HZ", str(LEFT[0]))


def look_at(x, hz):
    """In a tone each sample follows from the two before it. So: where it is broken, and how many samples in that place are silence; and of
    the longest piece without such a place its frequency, and how loud it is"""
    follows = 2 * math.cos(2 * math.pi * hz / 48000)
    wrong = [i for i, (a, b, c) in enumerate(zip(x, x[1:], x[2:])) if abs(a + c - follows * b) > 100]
    places = [i for i, j in zip(wrong, [-1001, *wrong]) if i - j > 1000]
    places = [(i, max(len(z) for z in "".join("0" if v == 0 else "x" for v in x[i:i + 2000]).split("x"))) for i in places]
    start, end = max(zip([0, *(i + 3 for i in wrong)], [*wrong, len(x)]), key=lambda piece: piece[1] - piece[0])
    x = x[start:end] if end - start > 4800 else x              # else it is another tone altogether
    power = sum(v * v for v in x[1:-1]) or 1
    turn = sum(b * (a + c) for a, b, c in zip(x, x[1:], x[2:])) / 2 / power
    return math.acos(max(-1, min(1, turn))) * 48000 / 2 / math.pi, 20 * math.log10(math.sqrt(2 * power / len(x)) / 32768), places


def tone(room, page, what, seconds=2, ears=(LEFT, RIGHT)):
    """The tone, as the Pi hears it: lines for say(), and the numbers behind them. When the computer is busy, Chrome itself loses some sound
    between microphone and page: an ear of the test right there counts that (HOLES), and its clock says how much. And what comes too late
    gets dropped on purpose. That must be little, and there may be no other gaps."""
    (begin, behind), lines = page.js("[performance.now() - 400, behind()]"), []                # what was there before may be on its way yet
    raw, about = room.record(seconds)
    holes, now = page.js(f"[holes.filter(t => t > {begin}).length, behind()]")
    about["own"] = own = max(0, now - behind) * 48             # what Chrome never had, in samples
    both = struct.unpack(f"<{len(raw) // 2}h", raw)
    for ear, (name, (want, loud)) in enumerate(zip(("left", "right"), ears)):
        (hz, db, gaps), want_db = look_at(both[ear::2] or [0] * 9, want), 20 * math.log10(loud)
        right = abs(hz - want) < .5 and abs(db - want_db) < .2
        good = len(gaps) <= holes + about["cuts"]
        whole = len(raw) / 4 > seconds * .9 * 48000 - own and about["lost"] + about["silence"] < seconds * .05 * 48000 + own
        lines.append((
            right and good and whole, f"{what}, {name}",
            f"{hz:.2f} Hz ({want}), {db:.2f} dB ({want_db:.2f}), {len(gaps)} gaps in {len(raw) / 192000:.2f} s"
            + f"; Chrome itself had {holes}, and lost {own / 48:.0f} ms" * bool(holes or own)
            + f"; {about['lost'] / 48:.1f} ms came too late" * bool(about["lost"])
            + f"; {about['silence'] / 48:.1f} ms of silence" * bool(about["silence"])
            + f"; where, and silent samples there: {gaps}" * (not good)))
    return lines, about


def good_tone(*what, **more):
    steady(lambda: tone(*what, **more)[0])


# ---- the room, in a container, and the network between it and the browser

class Room:
    def __init__(self, picture=None):
        self.name, self.pi = f"rpi-flow-live-test-{os.getpid()}", pathlib.Path(tempfile.mkdtemp(prefix="room-", dir=OUT))
        self.ear = "mic"                                       # sound() and record() are about this microphone; the other: "hat"
        tag = os.environ.get("TOOLS") or (WORK / "tools-tag").read_text().strip()
        if picture:
            shutil.copy(picture, self.pi / "picture.png")
        subprocess.run(["docker", "run", "-d", "--rm", "--init", "--name", self.name, "--memory", "512m", "--memory-swap", "512m",
                        "--cpus", "2", "--user", f"{os.getuid()}:{os.getgid()}", "-p", "127.0.0.1::6080", "-v", f"{LAB}:/lab:ro",
                        "-v", f"{self.pi}:/pi", tag, "/usr/bin/python3", "-I", "/lab/test/live-room.py",
                        *(["/pi/picture.png"] if picture else [])], check=True, stdout=subprocess.DEVNULL)
        self.port = int(self.docker("port", self.name, "6080").split(":")[-1])
        self.inside = self.docker("inspect", "-f", "{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}", self.name), 6080
        self.url = f"http://127.0.0.1:{self.port}/"
        if not until(lambda: self.http("GET / HTTP/1.1") == 200):
            why = self.docker("logs", self.name) + self.log()
            self.stop()
            raise RuntimeError(f"no page: {why}")

    @staticmethod
    def docker(*what):
        r = subprocess.run(["docker", *what], text=True, capture_output=True)
        return (r.stdout + r.stderr).strip()

    def tell(self, do, **more):
        os.chdir(self.pi)                                      # the path of a socket has at most 107 characters
        with socket.socket(socket.AF_UNIX) as s:
            s.connect("room.sock")
            s.sendall(json.dumps({"do": do, **more}).encode() + b"\n")
            return json.loads(s.makefile().readline())

    def http(self, *lines, all=False):
        """Sends these lines, and gives the status, or everything that comes within a second"""
        with socket.socket() as s:
            s.settimeout(1)
            answer = b""
            try:
                s.connect(("127.0.0.1", self.port))
                lines += () if any(l.startswith("Host:") for l in lines) else (f"Host: 127.0.0.1:{self.port}",)
                s.sendall("\r\n".join(lines).encode("latin-1") + b"\r\n\r\n")
                while (all or b"\r\n" not in answer) and (data := s.recv(65536)):
                    answer += data
            except OSError:
                pass
        return answer if all else int((answer.split() + [0, 0])[1])

    def sound(self):
        """What has come out at the Go Mic since "record", and when each piece came"""
        about = self.tell("sound", ear=self.ear)
        return (self.pi / f"{self.ear}.raw").read_bytes(), about

    def record(self, seconds):
        self.tell("record")
        time.sleep(seconds)
        return self.sound()

    def log(self):
        f = self.pi / "server.log"
        return f.read_text() if f.exists() else ""

    def stop(self):
        self.docker("stop", "-t", "2", self.name)
        shutil.rmtree(self.pi, ignore_errors=True)


class Wire:
    """A way to the page that can be cut, stand still, or die without a word"""

    def __init__(self, port):
        self.to, self.door, self.whole, self.open = port, socket.create_server(("127.0.0.1", 0)), True, threading.Event()
        self.open.set()                                        # clear(): nothing gets through, but nothing breaks either
        self.dead = threading.Event()                          # one for all connections that are open now
        self.url, self.ends = f"http://127.0.0.1:{self.door.getsockname()[1]}/", []
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            one = self.door.accept()[0]
            if not self.whole:
                one.close()
                continue
            other = socket.create_connection(("127.0.0.1", self.to))
            self.ends += [one, other]
            for a, b in ((one, other), (other, one)):
                threading.Thread(target=self.carry, args=(a, b, self.dead), daemon=True).start()

    def carry(self, a, b, dead):
        try:
            while data := a.recv(65536):
                self.open.wait()
                if not dead.is_set():
                    b.sendall(data)
        except OSError:
            pass
        if not dead.is_set():
            self.end(a, b)

    @staticmethod
    def end(*sockets):
        for s in sockets:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def cut(self, for_good=False):
        self.whole = not for_good
        self.end(*self.ends)
        self.ends = []

    def die(self):
        """As when a computer has slept, or a phone was out of reach: nothing comes any more, and nobody says so. New connections work"""
        self.dead.set()
        self.dead, self.ends = threading.Event(), []


class Socket:
    """A WebSocket by hand: it also sends what no browser would"""

    def __init__(self, room, path):
        self.s = socket.create_connection(("127.0.0.1", room.port), 5)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)           # as Chrome does. Without it packets go in pairs, 40 ms late
        self.s.sendall(f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{room.port}\r\nOrigin: {room.url[:-1]}\r\nConnection: Upgrade\r\n"
                       "Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n".encode())
        self.f, self.head = self.s.makefile("rb"), ""
        while (line := self.f.readline().decode()).strip():
            self.head += line

    def send(self, data, first=0x82, masked=True):             # first: the byte that says what this is; 0x82: a whole message, not text
        n, mask = len(data), b"\x5a\0\xff\x81" * masked
        size = [n] if n < 126 else [126, *n.to_bytes(2, "big")] if n < 65536 else [127, *n.to_bytes(8, "big")]
        size[0] |= 128 * masked
        self.s.sendall(bytes([first, *size]) + mask + (bytes(v ^ mask[i % 4] for i, v in enumerate(data)) if masked else data))

    def next(self, kinds=(8, 10)):
        """The next message of these kinds: its data, or the code with which the other side closes. None: it is gone"""
        while head := self.f.read(2):
            n = head[1] if head[1] < 126 else int.from_bytes(self.f.read(2 if head[1] == 126 else 8), "big")
            data, kind = self.f.read(n), head[0] & 15
            if kind in kinds:
                return int.from_bytes(data[:2], "big") if kind == 8 else data

    def close(self):
        self.f.close(), self.s.close()


# ---- the parts

# What the Pi says of itself. Chrome drops what it just asks for when a network of this computer comes or goes: so it asks again
PI = "fetch('state').catch(() => fetch('state')).then(r => r.json()).then(r => r.pi)"


def part_page(room, chrome):
    """it loads, shows the screen dot by dot, says how the Pi is, and asks nobody but its own server"""
    page = Page(chrome)
    look = """(async () => {
        const c = document.querySelector('#screen canvas'), d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
        for (let y = 690; y < 706; y++) d.fill(0, (y * 1280 + 600) * 4, (y * 1280 + 616) * 4);         // a square that changes all the time
        const hash = new Uint8Array(await crypto.subtle.digest('SHA-256', d));
        return [c.width, c.height, [...hash].map(v => v.toString(16).padStart(2, '0')).join('')];
    })()"""
    say(until(lambda: page.js(look) == [1280, 720, room.tell("picture")]), "the screen: every dot of 1280 x 720 is right")
    square = "[...document.querySelector('#screen canvas').getContext('2d').getImageData(608, 698, 1, 1).data]"

    def moving(r, g, b, _): return abs(r + g - 255) < 9 and abs(b - 128) < 9
    until(lambda: moving(*page.js(square)))
    before, colours = room.tell("jpegs"), page.js(f"""(async () => {{
        const all = [];
        for (let i = 0; i < 20; i++) {{
            all.push({square});
            await new Promise(f => setTimeout(f, 50));
        }}
        return all;
    }})()""")
    different = len({c[0] for c in colours})
    say(all(moving(*c) for c in colours) and different > 3 and room.tell("jpegs") > before, "what moves comes as JPEG, as QEMU sends it",
        f"{different} colours in a second")
    say(-250 in room.tell("wishes"), "the viewer wants large pieces, not many small ones: compression 6")
    say(until(lambda: page.text("cable") == "10.0.2.15") and page.text("wifi") == "flow-lab 10.0.3.15" and page.text("fps") == "30 fps"
        and page.text("ear") == "Samson GoMic", "what the Pi says of itself", page.text("pi"))
    cable = "document.querySelector('#cable').parentElement.offsetHeight > 0"
    had = page.js(cable)
    room.tell("state", to={**page.js(PI), "ethernet": {"there": False}})
    say(had and until(lambda: not page.js(cable)), "a Pi without a socket for a cable, a 3 A+: the page does not speak of one")
    room.tell("state", to=None)
    say(page.text("who").endswith("Your voice goes only to it; only its command “record” stores it."), "who gets the voice: the Pi",
        page.text("who"))
    room.tell("state", to={**page.js(PI), "speech": {"on": True, "by": [{"name": "Pi"}, {"name": "gpu"}, {"name": "ane"}]}})
    say(until(lambda: page.text("who").endswith("your voice to computers that write it down: gpu, ane.")),
        "it sends the voice on: the page says to whom", page.text("who"))
    log = "fetch(document.querySelector('#note a').href).then(async r => [r.status, r.headers.get('content-type'), await r.text()])"
    room.tell("state", to=None)
    code, kind, text = page.js(log)
    say(code == 200 and kind == "text/plain; charset=utf-8" and text == "[   0.0] a log with a <b>name</b> in it: ลูกแก้ว\n[   0.1] its second line\n",
        "the log of the Pi, as it is and as plain text", (code, kind, text))
    room.tell("state", to="HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n")
    code, kind, text = page.js(log)
    say(code == 502 and text == "The Pi does not answer\n", "a Pi that has none", (code, text))
    page.wrong[:] = [w for w in page.wrong if not w.endswith("/log")]                         # Chrome counts that answer as an error, too
    room.tell("state", to=None)
    room.tell("asked")
    begin, others = time.time(), [Page(chrome) for _ in range(2)]
    time.sleep(4)
    n, took = room.tell("asked"), time.time() - begin
    say(took / 2 < n < took / .9 + 2, "three pages are open, and the Pi is asked once in a second", f"{n} times in {took:.1f} s")
    for p in others:
        p.close()
    ours = [u for u in page.asked if re.match(rf"(http|ws)://127\.0\.0\.1:{room.port}/|data:|blob:", u)]
    say(len(ours) == len(page.asked) > 40, "nothing comes from anywhere else", f"{len(page.asked)} requests")
    say(not page.wrong, "no errors in the browser", page.wrong or "")
    page.close()


def part_hands(room, chrome):
    """keyboard and mouse go to the Pi while the screen has the focus, and only then"""
    page = Page(chrome)
    middle = page.js("(r => [r.x + r.width / 2, r.y + r.height / 2])(document.querySelector('#screen canvas').getBoundingClientRect())")
    room.tell("seen")
    page.mouse("mouseMoved", *middle), page.mouse("mouseMoved", middle[0] + 30, middle[1])
    page.press("x", "KeyX", 88, "x")
    time.sleep(.3)
    say(room.tell("seen") == [], "without a click on the screen the Pi gets nothing")
    page.click("#screen canvas", .25, .75)
    time.sleep(.3)
    got = room.tell("seen")
    say([e[:2] for e in got[-2:]] == [["mouse", 1], ["mouse", 0]] and all(abs(x - 320) < 2 and abs(y - 540) < 2 for _, _, x, y in got[-2:]),
        "a click lands where it was made: 320, 540", got)
    say("go to the Pi now" in page.text("hint"), "the page says who has the keyboard", page.text("hint"))
    page.press("a", "KeyA", 65, "a"), page.press("F1", "F1", 112), page.press("Tab", "Tab", 9)
    time.sleep(.3)
    got = room.tell("seen")
    say(got == [["key", down, k] for k in (0x61, 0xffbe, 0xff09) for down in (True, False)], "a, F1 and Tab arrive", got)
    page.key(True, "Shift", "ShiftLeft", 16), page.press("Escape", "Escape", 27)
    page.key(False, "Shift", "ShiftLeft", 16), page.press("b", "KeyB", 66, "b")
    time.sleep(.3)
    got = room.tell("seen")
    say(got == [["key", True, 0xffe1], ["key", False, 0xffe1]], "Shift+Esc gives them back, and no key stays down on the Pi", got)
    page.js("document.getElementById('speak').focus()")
    page.press(" ", "Space", 32, " ")
    speaks = page.mode("live", "The Pi hears you")
    page.press("Enter", "Enter", 13, "\r")
    say(speaks and page.mode("idle"), "the microphone without a mouse: space starts it, enter stops it", page.text("how"))
    say(not page.wrong, "no errors in the browser", page.wrong or "")
    page.close()
    page = Page(chrome, size="phone")
    x, y = page.js("(r => [r.x + r.width / 4, r.y + r.height * .75])(document.querySelector('#screen canvas').getBoundingClientRect())")
    room.tell("seen")
    page.call("Input.dispatchTouchEvent", type="touchStart", touchPoints=[{"x": x, "y": y}])
    page.call("Input.dispatchTouchEvent", type="touchEnd", touchPoints=[])
    time.sleep(1)
    got = room.tell("seen")
    say([e[1] for e in got] == [0, 1, 0] and all(abs(x - 320) < 3 and abs(y - 540) < 3 for _, _, x, y in got),
        "a finger on a phone clicks where it taps", got)
    page.close()


def part_voice(room, chrome):
    """what the browser's microphone hears comes out at the Go Mic: the same tones, as loud, in the right ears, without gaps"""
    page = Page(chrome)
    page.speak()
    time.sleep(1)

    def listen():
        lines, about = tone(room, page, "the tone", 5)
        n, late = 0, []
        for t, frames in about["arrived"]:
            late.append(t * 1000 - n / 48)
            n += frames
        return [*lines, (about["silence"] < 2400 + about["own"], "the Pi finds something to fetch",
                         f"{about['silence'] / 48:.1f} ms of silence in 5 s; "
                         f"the packets come within {max(late, default=0) - min(late, default=0):.1f} ms, {len(late) / 5:.0f} in a second")]
    steady(listen)
    loud = page.js("document.getElementById('meter').getAttribute('aria-valuenow')")
    say(loud == "-6", "the page shows how loud it is", f"{loud} dB")
    page.click("#speak")
    say(page.mode("idle") and until(lambda: not room.tell("sound")["connected"]), "Stop: nothing more comes, the socket is free for others")
    say(not page.wrong, "no errors in the browser", page.wrong or "")
    page.close()


OTHER_RATE = """
const Real = AudioContext;                                     // like Firefox: only the rate at which the computer plays
AudioContext = class extends Real {
    constructor(o) { super({...o, sampleRate: 44100}); this.wish = o.sampleRate; }
    createMediaStreamSource(s) {
        if (this.wish) throw new DOMException('Connecting AudioNodes with different sample rates is not supported', 'NotSupportedError');
        return super.createMediaStreamSource(s);
    }
};"""
ONE_CHANNEL = """
const real = AudioContext.prototype.createMediaStreamSource;
AudioContext.prototype.createMediaStreamSource = function (s) {
    const split = new ChannelSplitterNode(this, {numberOfOutputs: 2});
    split.connect = to => { real.call(this, s).connect(split); AudioNode.prototype.connect.call(split, to, 0, 0); };
    return split;
};"""


SUSPENDED = """
window.sounds = [];
AudioContext = class extends AudioContext { constructor(o) { super(o); sounds.push(this); } };"""
NO_CHANNEL = """
AudioWorkletNode = class extends AudioWorkletNode {            // what the page gives to the worklet never gets there
    constructor(...o) { super(...o); this.port.postMessage = () => {}; }
};"""
NO_WAY = """
AudioWorkletNode = class extends AudioWorkletNode {            // nor back
    constructor(...o) { super(...o); Object.defineProperty(this, 'port', {value: {postMessage() {}}}); }
};"""
BLOCKED = """
AudioContext = class extends AudioContext {                    // it needs another click before it runs
    constructor(o) { super(o); super.suspend(); }
    resume() { return window.event?.type === 'click' ? super.resume() : new Promise(() => {}); }
};"""
MUTED = """
AudioContext.prototype.createMediaStreamSource = function () { return new ConstantSourceNode(this, {offset: 0}); };"""


def part_kinds(room, chrome):
    """a browser with another sample rate, a microphone with one channel, and what can go wrong without an error"""
    page = Page(chrome, before=OTHER_RATE)
    page.speak()
    time.sleep(1)
    good_tone(room, page, "44100 Hz in the browser", 5)
    page.close()
    page = Page(chrome, before=ONE_CHANNEL)
    page.speak()
    time.sleep(1)
    good_tone(room, page, "one channel", ears=(LEFT, LEFT))
    page.close()
    page = Page(chrome, before=SUSPENDED)
    page.speak()
    page.js("sounds.at(-1).suspend()")                         # as a phone call does
    say(until(lambda: page.js("sounds.at(-1).state") == "running"), "the browser stops all sound: the page starts it again")
    page.js("sounds.at(-1).onstatechange()")                   # a busy browser tells it late, when all is well already
    time.sleep(.5)
    good_tone(room, page, "the tone")
    page.close()
    page = Page(chrome, before=NO_CHANNEL)
    page.speak()
    time.sleep(1)
    good_tone(room, page, "a browser that cannot give the worklet its own way to the worker")
    page.close()
    page = Page(chrome, before=NO_WAY)
    page.click("#speak")
    say(page.mode("live", "no sound leaves"), "no sound gets out of the browser", page.text("how"))
    page.close()
    page = Page(chrome, before=BLOCKED)
    page.click("#speak")
    say(page.mode("live", "Click the page once"), "the browser wants another click first", page.text("how"))
    page.click("#who")
    say(page.mode("live", "The Pi hears you"), "and gets it")
    good_tone(room, page, "the tone")
    page.close()
    page = Page(chrome, before=MUTED)
    page.click("#speak")
    say(page.mode("live", "Is it muted?"), "nothing but silence", page.text("how"))
    page.close()


NAMES = """
const list = MediaDevices.prototype.enumerateDevices, get = MediaDevices.prototype.getUserMedia;
window.opened = [];
MediaDevices.prototype.enumerateDevices = async function () {                  // the second one is a Go Mic; "pulled" is not plugged in
    return (await list.call(this)).filter(d => d.deviceId !== window.pulled).map(d => /Input 2/.test(d.label)
        ? {deviceId: d.deviceId, groupId: d.groupId, kind: d.kind, label: 'Samson GoMic (17a0:0304)'} : d);
};
MediaDevices.prototype.getUserMedia = async function (wish) {
    const s = await get.call(this, wish);
    window.opened.push(s.getAudioTracks()[0]);
    return s;
};"""
OTHER = """{                                                   // the person chooses another microphone
    const w = document.getElementById('which');
    w.value = [...w.options].find(o => o.text === %r).value;
    w.dispatchEvent(new Event('change'));
}"""
# Three microphones as a real computer has them: the entry "default" is one of them once more, "usual" says which. late: a promise that
# the next one waits for before it opens
THREE = """
const get = MediaDevices.prototype.getUserMedia, news = () => navigator.mediaDevices.dispatchEvent(new Event('devicechange'));
const wait = ms => new Promise(f => setTimeout(f, ms));
window.there = ['Built-in', 'Headset', 'Samson GoMic'], window.usual = 'Headset', window.opened = [], window.late = null;
MediaDevices.prototype.enumerateDevices = async () => (there.length ? ['default', ...there] : []).map(id => (
    {deviceId: id, groupId: id === 'default' ? usual : id, kind: 'audioinput', label: id}));
MediaDevices.prototype.getUserMedia = async function ({audio: {deviceId: {exact: deviceId} = {exact: 'default'}, ...audio}}) {
    const groupId = deviceId === 'default' ? usual : deviceId, first = late;
    late = null;
    await (first || wait(20));
    const s = await get.call(this, {audio}), track = s.getAudioTracks()[0];
    opened.push(Object.assign(track, {groupId, getSettings: () => ({deviceId, groupId})}));
    return s;
};
window.pull = name => {
    there = there.filter(n => n !== name);
    for (const t of opened) if (t.groupId === name && t.readyState === 'live') t.stop(), t.dispatchEvent(new Event('ended'));
    news();
};
window.plug = name => { there = [...there, name]; news(); };"""
SLOW = """
const add = Worklet.prototype.addModule;
Worklet.prototype.addModule = async function (url) { await wait(900); return add.call(this, url); };"""
FAILS = """
const add = Worklet.prototype.addModule;
Worklet.prototype.addModule = function () {                    // only the first time, and only when the test calls fail()
    Worklet.prototype.addModule = add;
    return new Promise((_, no) => { window.fail = () => no(new DOMException("Unable to load a worklet's module.", 'AbortError')); });
};"""
FORGETS = "Object.defineProperty(window, 'localStorage', {get() { throw new DOMException('Access is denied', 'SecurityError'); }});"


def part_choice(room, chrome):
    """it takes the Samson Go Mic by itself, remembers another choice, and finds the microphone again after it was unplugged"""
    page = Page(chrome, before=NAMES)
    chosen = "document.getElementById('which').selectedOptions[0].text"
    in_use = "opened.filter(t => t.readyState === 'live').map(t => t.label).join()"
    page.speak()
    say(page.js(chosen) == "Samson GoMic (17a0:0304)" and page.js(in_use) == "Fake Audio Input 2", "it takes the Go Mic, and only that",
        f"{page.js(chosen)}; open: {page.js(in_use)}")
    plain = page.js("(s => [s.echoCancellation, s.noiseSuppression, s.autoGainControl, s.channelCount])(opened.at(-1).getSettings())")
    say(plain == [False, False, False, 2], "the browser does nothing to the sound: no echo, noise or gain control; two channels", plain)
    names = page.js("[...document.getElementById('which').options].map(o => o.text)")
    say(names == ["Fake Audio Input 1", "Samson GoMic (17a0:0304)"], "each microphone is in the list once", names)
    before = room.log().count("a page speaks")
    page.js(OTHER % "Fake Audio Input 1")
    say(until(lambda: page.js(in_use) == "Fake Audio Input 1") and page.mode("live", "The Pi hears you"), "another choice", page.js(in_use))
    time.sleep(.5)
    good_tone(room, page, "its tone")
    for name in ("Samson GoMic (17a0:0304)", "Fake Audio Input 1") * 3:
        page.js(OTHER % name)                                  # faster than a microphone can be opened
    time.sleep(1.5)
    say(page.js(in_use) == "Fake Audio Input 1", "many choices in a row: the last one counts, and no other stays open", page.js(in_use))
    say(room.log().count("a page speaks") == before, "all this over one connection to the Pi")
    page.close()
    page = Page(chrome, before=NAMES)
    page.speak()
    say(page.js(in_use) == "Fake Audio Input 1", "the choice is remembered", page.js(in_use))
    page.js("window.pulled = document.getElementById('which').value, opened.at(-1).stop(), opened.at(-1).dispatchEvent(new Event('ended'))")
    say(page.mode("gone", "Plug it in again"), "unplugged, and the page says so", page.text("how"))
    page.shot("gone-desktop")
    page.js("window.pulled = null, navigator.mediaDevices.dispatchEvent(new Event('devicechange'))")
    say(page.mode("live", "The Pi hears you") and page.js(in_use) == "Fake Audio Input 1", "plugged in, and it goes on by itself")
    time.sleep(.5)
    good_tone(room, page, "the tone")
    page.js("localStorage.clear()")
    say(not page.wrong, "no errors in the browser", page.wrong or "")
    page.close()


def part_several(room, chrome):
    """several microphones: the list always shows the one that is in use, or the one that the button would take"""
    shown = "document.getElementById('which').selectedOptions[0].text"
    in_use = "opened.filter(t => t.readyState === 'live').map(t => t.groupId).join()"

    def both(): return page.js(f"[{shown}, {in_use}]")
    page = Page(chrome, before=THREE + "there = ['Built-in', 'Headset'];")
    say(until(lambda: page.js(shown) == "Headset"), "before the start the list shows the one that this computer uses", page.js(shown))
    page.speak()
    say(both() == ["Headset"] * 2, "and that is the one that gets used", both())
    page.close()
    page = Page(chrome, before=THREE)
    page.speak()
    page.js("pull('Samson GoMic'), document.getElementById('which').focus()")
    say(page.mode("gone", "choose another one") and until(lambda: page.js(shown) == "Choose another one"),
        "pulled out: the list shows no other one as if it was in use", both())
    page.press("ArrowDown", "ArrowDown", 40)
    say(page.mode("live", "The Pi hears you") and both() == ["Headset"] * 2, "so each other one can be chosen", both())
    page.js("localStorage.clear()")
    page.close()
    page = Page(chrome, before=THREE)
    page.speak()
    page.js("pull('Samson GoMic')")
    page.mode("gone")                                          # the first try comes too early, and it takes long until that is clear
    page.js("""late = wait(500).then(() => { throw new DOMException('Could not start audio source', 'NotReadableError'); });
               plug('Samson GoMic'), news()""")
    time.sleep(1.5)
    say(page.mode("live", "The Pi hears you") and both() == ["Samson GoMic"] * 2, "plugged in again: it starts at the second try",
        page.text("how"))
    page.close()
    choose = "(w => { w.value = 'Headset'; w.dispatchEvent(new Event('change')); })(document.getElementById('which'))"
    for what, before in (("while the sound is being prepared", SLOW), ("in a browser that may not store anything", FORGETS)):
        page = Page(chrome, before=THREE + before)
        page.click("#speak")
        until(lambda: page.js(in_use) == "Samson GoMic")
        page.js(choose)
        say(page.mode("live", "The Pi hears you") and until(lambda: both() == ["Headset"] * 2), f"another choice {what}", both())
        page.close()
    page = Page(chrome, before=THREE + SLOW + """
        localStorage.clear(), window.sounds = [];
        window.AudioContext = class extends AudioContext { constructor(...a) { super(...a), sounds.push(this); } };""")
    page.click("#speak")
    until(lambda: page.js(in_use) == "Samson GoMic")
    page.js("pull('Samson GoMic')")
    page.mode("gone")
    time.sleep(1.5)
    good = page.mode("gone") and both() == ["Choose another one", ""]
    say(good, "pulled out while the sound is being prepared: the page takes no other one by itself", both())
    page.click("#speak")
    page.click("#speak")
    until(lambda: page.js(in_use) == "Headset")
    page.js("pull('Headset'), wait(200).then(() => plug('Headset'))")          # a loose contact
    say(page.mode("live", "The Pi hears you") and both() == ["Headset"] * 2, "and in again: it gets used", both())
    time.sleep(.5)
    good_tone(room, page, "the tone")
    page.click("#speak")
    page.click("#speak")
    until(lambda: page.js(in_use) == "Headset")
    page.js("pull('Headset')")
    page.mode("gone")
    page.click("#speak")
    time.sleep(1.5)
    states, used = page.js("sounds.map(s => s.state).join()"), room.tell("sound")["connected"]
    say(page.mode("idle") and not used and "running" not in states, "stopped before it was ready: nothing of it goes on", (states, used))
    page.close()
    page = Page(chrome, before=THREE + FAILS)
    page.click("#speak")
    until(lambda: page.js("window.fail && true"))
    page.js("window.said = [], new MutationObserver(() => said.push(how.innerText)).observe(how, {childList: true})")
    page.js("pull('Samson GoMic'), plug('Samson GoMic')")
    until(lambda: page.js(in_use) == "Samson GoMic")
    page.click("#speak"), page.click("#speak"), page.js("fail()")
    time.sleep(1.5)
    good, said = page.mode("live", "The Pi hears you"), page.js("said")
    say(good and not any("did not work" in words for words in said), "it fails, but after a stop: that does not touch the next try", said)
    page.close()


def part_takeover(room, chrome):
    """one page at a time: a new one gets the microphone, the old one says so and can take it back"""
    wire = Wire(room.port)
    one, two = Page(chrome, url=wire.url), Page(chrome)
    one.speak()
    two.speak()
    say(one.mode("taken", "Another page"), "the first page knows that the second one has it now", one.text("how"))
    good_tone(room, two, "the tone from the second page")
    say(one.text("speak") == "Take it back", "and it offers", one.text("speak"))
    one.shot("taken-desktop")
    one.click("#speak")
    say(one.mode("live", "The Pi hears you") and two.mode("taken"), "back to the first page")
    good_tone(room, one, "the tone from the first page")
    wire.cut()
    say(one.mode("lost") and one.mode("live", "The Pi hears you"), "its connection breaks, and it comes back by itself")
    good_tone(room, one, "the tone")
    wire.cut(for_good=True)
    say(one.mode("lost"), "it breaks for longer", one.text("how"))
    two.speak()
    wire.whole = True
    say(one.mode("taken") and two.mode("live", "The Pi hears you"), "meanwhile the second page speaks: the first one does not take it back")
    one.close(), two.close()


def part_power(room, chrome):
    """the Pi goes off and comes back while the page stays open"""
    page = Page(chrome)
    page.speak()
    room.tell("switch", name="gomic", on=False)
    say(page.mode("live", "the Pi is off"), "the Go Mic's socket is gone", page.text("how"))
    time.sleep(1.5)
    room.tell("switch", name="gomic", on=True)
    say(page.mode("live", "The Pi hears you"), "it is back, and so is the sound")
    good_tone(room, page, "the tone")
    room.tell("gomic", fetches=False)
    say(page.mode("live", "nothing on the Pi listens"), "the Pi is on, but does not fetch what the Go Mic hears", page.text("how"))
    room.tell("gomic", fetches=True)
    say(page.mode("live", "The Pi hears you", 15), "now it does")
    room.tell("switch", name="screen", on=False)
    say(until(lambda: "The Pi is off" in page.text("rest")), "the screen is gone", page.text("rest"))
    room.tell("switch", name="screen", on=True)
    say(until(lambda: page.js("document.getElementById('rest').hidden")), "it is back by itself")
    room.tell("state", to="HTTP/1.1 500 Internal Server Error\r\n\r\n")
    say(until(lambda: "500" in page.text("silent"), 15), "its web server is in trouble", page.text("silent"))
    room.tell("state", to="")
    say(until(lambda: "no answer" in page.text("silent"), 15), "it does not answer", page.text("silent"))
    room.tell("state", to={"screen": {"fps": None}, "wifi": {"wanted": True, "name": "flow-lab"}})
    good = until(lambda: page.text("wifi") == "flow-lab" and page.text("fps") == "none", 15)
    odd = page.text("pi")
    room.tell("state", to=None)
    say(good and until(lambda: page.text("fps") == "30 fps"), "something is missing in its answer: the page goes on asking", odd)
    page.close()


def hat(room, seconds):
    room.ear = "hat"
    try:
        return room.record(seconds)
    finally:
        room.ear = "mic"


def part_hat(room, chrome):
    """the microphones of the ReSpeaker HAT: the sound goes to the one that the Pi listens to"""
    quiet = [(hz, loud * .0398) for hz, loud in (LEFT, RIGHT)]                 # its chip makes up for that: 28 dB in version 2
    room.tell("switch", name="hat", on=True)
    page = Page(chrome)
    page.speak()
    good_tone(room, page, "a HAT is there too, but the Pi listens to the Go Mic: the tone")
    page.js("window.said = [], new MutationObserver(() => said.push(how.innerText)).observe(how, {childList: true})")
    room.tell("gomic", there=False, fetches=False)
    time.sleep(1)
    room.tell("hat", fetches=True)
    say(until(lambda: "the Pi listens to /machine/peripheral/hat" in room.log()), "the Go Mic is pulled out: now the sound goes to the HAT")
    say(page.mode("live", "The Pi hears you", 15), "and the page is content", page.text("how"))
    at_the_hat = types.SimpleNamespace(record=lambda seconds: hat(room, seconds))
    good_tone(at_the_hat, page, "the tone, as quiet as it is at these microphones", ears=quiet)
    limit = room.tell("sound", ear="hat")["latency"]
    say(0 < limit <= 160, "only some ms may wait in the HAT", limit)
    room.tell("hat", fetches=False)
    say(page.mode("live", "nothing on the Pi listens", 15), "the Pi listens to none of them", page.text("how"))
    room.tell("gomic", there=True, fetches=True, latency=0)
    say(page.mode("live", "The Pi hears you", 15), "the Go Mic is plugged in again")
    good_tone(room, page, "the tone")
    say(room.tell("sound", ear="hat")["latency"] == 0, "and the HAT is as it was, for a file")
    room.tell("gomic", fetches=False), room.tell("hat", fetches=True)
    say(until(lambda: room.log().count("the Pi listens to /machine/peripheral/hat") == 2),
        "flow.txt can say that the Pi listens to the HAT anyway")
    say(until(lambda: room.tell("sound", ear="mic")["latency"] == 0), "and the Go Mic is as it was")
    good_tone(at_the_hat, page, "the tone at the HAT", ears=quiet)
    said = page.js("said")
    wrong = [words for words in said if "Pi is off" in words or "another program" in words]
    say(not wrong, "and in between the page never said that the Pi is off, or that somebody else speaks to it", wrong or len(said))
    page.close()

    def left(latency, connected, **_): return latency == 0 and not connected
    say(until(lambda: left(**room.tell("sound", ear="hat"))), "the page has gone, and the HAT is as it was")
    room.tell("gomic", fetches=True)
    room.tell("switch", name="hat", on=False)


def part_late(room, chrome):
    """what comes too late is dropped, and the sound does not stay late: numbers in place of sound, to know each one again"""
    sent, spoken = 0, []

    def speak(ws, packets, late=False):                        # late: all at once, but it was spoken in the time before
        nonlocal sent
        start = time.time() - late * packets / 100
        for i in range(packets):
            time.sleep(max(0, start + i / 100 - time.time()))
            spoken.append(start + i / 100)
            ws.send(struct.pack("<480I", *range(sent + 1, sent + 481)))
            sent += 480

    def heard():                                               # and in ms: how late the last of it was fetched, how late it may be
        time.sleep(.2)
        raw, about = room.sound()
        got = [*struct.unpack(f"<{len(raw) // 4}I", raw)]
        return got, (about["fetched"][-1][0] - spoken[(got[-1] - 1) // 480]) * 1000, about["latency"]

    def report():
        return json.loads(urllib.request.urlopen(room.url + "state", timeout=5).read())["mic"]

    ws = None

    def listen():                                              # each time as a new page: the server forgets the hiccups of the last one
        nonlocal ws
        if ws:
            ws.close()
            time.sleep(1)
        ws = Socket(room, "/mic?page=numbers")
        time.sleep(1)
        room.tell("record")
        first = sent
        speak(ws, 200)
        got, late, limit = heard()
        lines = [(got == [*range(first + 1, sent + 1)] and late < 100, "each packet comes through at once, and whole",
                  f"{late:.0f} ms from the browser to the Pi, {(sent - first - len(got)) / 48:.0f} ms are missing")]
        time.sleep(.8)
        speak(ws, 100, late=True), speak(ws, 200)
        got, late, limit = heard()
        missing = sent - first - len(got)
        lines += [(all(a < b for a, b in zip(got, got[1:])) and got[-1] == sent,
                   "a second comes at once, too late: the oldest is dropped, the order stays", f"{missing / 48:.0f} ms are missing"),
                  (late < 150 and 60 <= limit <= 100, "and what comes after it is not late for good",      # one hiccup raises no limit
                   f"{late:.0f} ms, two seconds later; {limit} may wait")]
        time.sleep(.6)
        said = report()
        lines.append((0 <= said["dropped"] - missing < 4800, "the server knows how much is missing", said))
        room.tell("gomic", fetches=False)
        speak(ws, 200)
        asked = time.monotonic()
        said, limit = report(), room.sound()[1]["latency"]     # this computer may have more hiccups: then the limit follows
        lines.append((said["waiting"] < limit + 40 and said["listens"] is False and time.monotonic() - asked < 1,
                      "the Pi does not listen: little waits for it", f"{said}; {limit} ms may"))
        room.tell("gomic", fetches=True)
        speak(ws, 100)
        got, late, limit = heard()
        return [*lines, (late < limit + 60 and got[-1] == sent, "it listens again, and hears what is said now",
                         f"{late:.0f} ms late; {limit} may wait")]
    steady(listen)
    # Somebody else speaks with QEMU all the time: the Go Mic lets its sender wait then, as it does for a file
    os.chdir(room.pi)
    with socket.socket(socket.AF_UNIX) as other:
        other.connect("qmp.sock")

        def alone():
            room.tell("gomic", latency=0, fetches=False)
            speak(ws, 200)
            said = report()
            room.tell("record")
            room.tell("gomic", fetches=True)
            until_now = sent
            speak(ws, 100)
            old = sum(v <= until_now for v in heard()[0]) / 48                 # 200 ms in the Go Mic, 20 on the way, 80 in the server
            return [(said["listens"] is None and 60 <= said["waiting"] <= 100,
                     "without QEMU's help: 80 ms wait in the server, the rest is dropped", said),
                    (old < 400, "and when the Pi listens again, it hears no more of the past than that", f"{old:.0f} ms")]
        steady(alone)
        ws.close()
        room.tell("gomic", latency=60, fetches=True)
        time.sleep(1.5)
    say(until(lambda: room.sound()[1]["latency"] == 0), "when the page has gone, the Go Mic is as it was: ready for a file")


def part_network(room, chrome):
    """the network stands still for a moment, and the clocks of browser and Pi do not agree"""
    wire = Wire(room.port)
    page = Page(chrome, url=wire.url)
    page.speak()
    time.sleep(2)
    wire.open.clear()
    time.sleep(1.3)                                            # so one of the server's reports says that nothing came at all
    wire.open.set()

    def lost(): return int((re.findall(r"gaps: (\d+) ms", page.text("how")) or [0])[0])
    much = until(lambda: lost() > 900 and lost())
    say(much, "it stands still for 1.3 seconds: the page says how much was lost", much or page.text("how"))
    say(until(lambda: lost() < much / 2, 15), "and forgets it", page.text("how"))
    good_tone(room, page, "the tone")
    page.close()
    # From here on a program speaks, and it sends numbers in place of sound: so each cut shows
    sent = 0

    def speak(ws, seconds, lump=1):                            # lump: so many packets come at once
        nonlocal sent
        start = time.time() - sent / 48000
        for i in range(round(seconds * 100)):
            if i % lump == 0:                                  # up to 8 ms later than it should be, as in Chrome
                time.sleep(max(0, start + sent / 48000 + random.random() * .008 - time.time()))
            ws.send(struct.pack("<480I", *range(sent + 1, sent + 481)))
            sent += 480

    def heard():                                               # cuts, ms that are missing, is the order right, limits that the server set
        raw, about = room.sound()
        got = struct.unpack(f"<{len(raw) // 4}I", raw)
        return (sum(b != a + 1 for a, b in zip(got, got[1:])), (about["lost"] + about["silence"]) // 48,
                all(a < b for a, b in zip(got, got[1:])), about["limits"])

    def hears(what, seconds, good, lump=1, **gomic):
        room.tell("gomic", **gomic)
        ws = Socket(room, "/mic?page=numbers")
        speak(ws, 4, lump)
        room.tell("record")
        speak(ws, seconds, lump)
        cuts, missing, order, limits = heard()
        ws.close()
        room.tell("gomic", speed=1, jerk=0)
        time.sleep(1)
        return [(order and good(missing, limits), what,
                 f"{missing} ms are missing in {seconds} s, {cuts} cuts; the limits: {sorted(set(limits))}")]

    # Far more than real ones: this shows in seconds what else takes an hour
    def little(missing, limits): return missing < 220 and max(limits) <= 100
    steady(lambda: hears("the clock of the Pi is 1 % faster: not much more than that is lost", 10, little, speed=1.01))
    # Too much waits: half of it goes away at once, not a bit with each packet
    steady(lambda: hears("the clock of the Pi is 1 % slower: not much more than that is lost", 10,
                         lambda missing, limits: little(missing, limits) and min(limits) < 50, speed=.99))

    def more(missing, limits): return missing < 250 and 100 < limits[-1] <= 160
    steady(lambda: hears("the sound comes in lumps of 100 ms: more may wait, and it stays whole", 5, more, lump=10))       # as from WebKit
    steady(lambda: hears("the Pi is so busy that it fetches in jerks of 100 ms: again more may wait, and it stays whole", 3, more, jerk=.1))
    ws = Socket(room, "/mic?page=after")
    speak(ws, 1.5)
    limit = heard()[-1][-1]
    say(limit <= 100, "the next page begins as usual", f"{limit} ms may wait")
    ws.close()


def part_files(room, chrome):
    """somebody plays a file at the same time (run say): one after the other, and the file stays whole"""
    def play(seconds=3):                                       # numbers in place of sound. As ./run does it: all at once
        os.chdir(room.pi)
        until(lambda: os.path.exists("mic.sock"), step=.001)
        with socket.socket(socket.AF_UNIX) as s:
            s.connect("mic.sock")
            began.set()
            s.sendall(struct.pack(f"<{seconds * 48000}I", *range(seconds * 48000)))
            s.shutdown(socket.SHUT_WR)
            s.settimeout(9)
            s.recv(1)

    def missing():
        raw, about = room.sound()
        got = set(struct.unpack(f"<{len(raw) // 4}I", raw))
        return sum(n not in got for n in range(144000)), about["dropped"]

    page, began, file = Page(chrome), threading.Event(), threading.Thread(target=play, daemon=True)
    room.tell("record")
    file.start(), began.wait(5), time.sleep(.2)
    note = "window.said = [], new MutationObserver(() => said.push(how.innerText)).observe(how, {childList: true})"
    page.js(note), page.click("#speak")
    good, said = page.mode("live", "another program"), page.js("said")
    say(good and not any("The Pi hears you" in words for words in said), "a file plays, then the page begins: it waits, and says so", said)
    say(page.mode("live", "The Pi hears you"), "and comes next")
    time.sleep(.5)                                             # the end of the file still waits in the Go Mic
    gone, _ = missing()
    say(gone == 0, "the file was whole", f"{gone} of 144000 samples are missing")
    time.sleep(.5)                                             # our own sound had to wait for the file: that much gets dropped now
    good_tone(room, page, "the tone")
    room.tell("record")
    began.clear()
    file = threading.Thread(target=play, daemon=True)
    file.start(), began.wait(5), time.sleep(.5)
    dropped = missing()[1]
    page.click("#speak")
    file.join(9), time.sleep(.5)
    gone, now = missing()
    say(gone == 0 and now == dropped, "the page speaks, and a file waits until it stops: that is whole, too",
        f"{gone} of 144000 samples are missing")
    page.speak()
    room.tell("switch", name="gomic", on=False), room.tell("record")
    page.mode("live", "the Pi is off")
    file = threading.Thread(target=play, daemon=True)
    file.start()
    room.tell("switch", name="gomic", on=True)
    file.join(9)
    say(page.mode("live", "The Pi hears you"), "the page speaks, the Pi goes off and on, and a file is faster than the page")
    time.sleep(.5)
    gone, _ = missing()
    say(gone == 0, "it was whole", f"{gone} of 144000 samples are missing")
    page.click("#speak"), page.mode("idle")
    until(lambda: not room.tell("sound")["connected"])
    page.js(note)
    files = [threading.Thread(target=play, args=(1,), daemon=True) for _ in range(3)]
    for file in files:
        file.start()
    page.click("#speak")
    for file in files:
        file.join(9)
    good, said = page.mode("live", "The Pi hears you"), " ".join(page.js("said"))
    say(good and "another program" in said and "Pi is off" not in said, "three files are there first: then it is our turn", said)
    page.close()


def part_dead(room, chrome):
    """connections that die without a word, and those who ask for something and take it slowly, or never"""
    def ask():
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2048)
        s.connect(room.inside)                                 # not through docker's door: that takes it all for us
        s.sendall(b"GET /letters HTTP/1.1\r\nHost: %s:%d\r\n\r\n" % (room.inside[0].encode(), room.inside[1]))
        s.settimeout(5)
        return s

    def take(s, seconds=0):                                    # how much comes. In so many seconds at the beginning only 3 kB in each
        n, end = 0, time.monotonic() + seconds
        try:
            while data := s.recv(3000):
                n += len(data)
                time.sleep(time.monotonic() < end)
        except OSError:
            pass
        return n
    whole, began, deaf, slow = len(room.http("GET /letters HTTP/1.1", all=True)), time.monotonic(), [ask() for _ in range(9)], []
    patient = threading.Thread(target=lambda: slow.append(take(ask(), 62)), daemon=True)
    patient.start()
    wire = Wire(room.port)
    page = Page(chrome, before=NAMES, url=wire.url)
    page.speak()
    wire.die()
    good = page.mode("lost", seconds=15) and until(lambda: "No connection" in page.text("rest"))
    say(good, "the page notices it by itself, and says so", f"{time.monotonic() - began:.0f} s; {page.text('how')} {page.text('rest')}")
    good = page.mode("live", "The Pi hears you", 15) and until(lambda: page.js("document.getElementById('rest').hidden"))
    say(good, "and begins anew: microphone and screen are back", page.text("how"))
    good_tone(room, page, "the tone")
    room.tell("still", on=True), page.asked.clear()
    time.sleep(13)
    say(page.asked.count(wire.url.replace("http", "ws") + "screen") == 0 and page.js("document.getElementById('rest').hidden"),
        "nothing on the screen changes for 13 s: that is not a dead connection")
    room.tell("still", on=False)
    wire.open.clear(), wire.die()                              # and now the network is away for longer
    page.mode("lost", seconds=15)
    page.js(OTHER % "Fake Audio Input 1")
    time.sleep(1.5)
    how = page.text("how")
    wire.open.set()
    say("You are live" not in how and page.mode("live", "The Pi hears you", 15),
        "another microphone while there is no connection: it does not say that you are live, before you are", how)
    page.close()
    ws, pings, at, end = Socket(room, "/screen"), (b"\x89\xfdmask" + bytes(125)) * 1000, 0, time.monotonic() + 15

    def more(seconds):                                         # pings, and nobody reads the answers: how many bytes of them get taken
        nonlocal at
        before, till = at, time.monotonic() + seconds
        while time.monotonic() < till:
            try:
                at += ws.s.send(pings[at % len(pings):])
            except BlockingIOError:
                time.sleep(.01)
        return at - before
    ws.s.setblocking(False)
    while more(1.5) and time.monotonic() < end:
        pass
    late = more(5)
    ws.close()
    say(not late, "who asks all the time and never listens has to wait", f"{at} bytes, and {late} more in 5 s")
    ws, pieces = Socket(room, "/screen"), []
    for data in (b"RFB 003.008\n", b"\1", b"\1", b"\3\0" + bytes(4) + struct.pack(">2H", 1280, 720)):    # all of the screen, please
        ws.send(data)
    while sum(pieces) < 1280 * 720 * 4:
        pieces.append(len(ws.next([2])))
    ws.close()
    say(max(pieces) < 20000, "the screen comes in small pieces: with 2 kB in a second, too, the page hears something in time",
        f"{len(pieces)} pieces, the longest has {max(pieces)} bytes")
    time.sleep(max(0, began + 64 - time.monotonic())), patient.join(20)
    got = [take(s) for s in deaf]
    say(max(got) < whole / 2, "who takes nothing for a minute gets nothing more", f"{max(got)} of {whole} bytes")
    say(slow == [whole], "who takes it slowly gets all of it", f"{slow} of {whole} bytes")


def part_guard(room, chrome):
    """who may do what: other sites, other names, other files, and bytes that no browser sends"""
    own, port = room.url[:-1], room.port
    upgrade = ("Connection: Upgrade", "Upgrade: websocket", "Sec-WebSocket-Version: 13", "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==")
    sites = (own, "", "null", "https://evil.example", f"http://127.0.0.1:{port + 1}", f"{own}.evil.example", f"http://localhost:{port}")
    for path in ("/screen", "/mic"):
        got = {o: room.http(f"GET {path} HTTP/1.1", *upgrade, *([f"Origin: {o}"] if o else [])) for o in sites}
        say([*got.values()] == [101] + [403] * 6, f"{path} is only for our own page", got)
    say("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=" in Socket(room, "/mic").head, "the handshake is that of RFC 6455")
    say(room.http("GET /mic HTTP/1.1") == 426, "a WebSocket is no page")
    names = (f"localhost:{port}", "flow.example.ts.net:6401", "[::1]:6080", "my-pi.local:6400",
             "evil.example", "ts.net.evil.example", "127.0.0.1.evil.example", "", "a b")
    got = {h: room.http("GET / HTTP/1.1", f"Host: {h}") for h in names}
    say([*got.values()] == [200] * 4 + [403] * 5, "under a foreign name there is no page", got)
    up = "../" * 9 + "etc/passwd"
    paths = ["/novnc/" + up, "/novnc/core/" + up, "/novnc/core/" + up.replace(".", "%2e"), "/novnc/core/" + up.replace("/", "%2f"),
             "/novnc//etc/passwd", "/letters/" + up, "/" + up, "/server.py", "/index.html", "/novnc/vnc.html", "/novnc/core/",
             "/novnc/core", "/novnc/core/%00", "/novnc/core/%ff.js", "/novnc/core/" + "a" * 5000 + ".js", "/x", "//"]
    got = {p[:60]: room.http(f"GET {p} HTTP/1.1") for p in paths}
    say([*got.values()] == [404] * len(paths), f"{len(paths)} paths to other files lead to nothing",
        {p: s for p, s in got.items() if s != 404} or "")
    lines = ("POST / HTTP/1.1", "HEAD / HTTP/1.1", "GET / HTTP/1.0", "GET http://evil.example/ HTTP/1.1", "GET / x HTTP/1.1", "\0\1\2")
    got = [room.http(l) for l in lines]
    say(got == [405] * 6, "only GET", got)
    head = room.http("GET /novnc/core/rfb.js HTTP/1.1", all=True).split(b"\r\n\r\n")[0].decode()
    again = room.http("GET /novnc/core/rfb.js HTTP/1.1", f"If-None-Match: {re.search('ETag: (.*)', head)[1].strip()}")
    say("text/javascript" in head and again == 304, "what the browser has is not sent again")

    def answer(*frames):
        ws = Socket(room, "/mic")
        for f in frames:
            ws.send(*f)
        got = ws.next()
        ws.close()
        return got
    got = {"text": answer((b"hello", 0x81)), "half a sample": answer((bytes(6),)), "no mask": answer((bytes(4), 0x82, False)),
           "reserved bits": answer((bytes(4), 0xc2)), "goes on, never began": answer((bytes(4), 0x80)),
           "begins twice": answer((bytes(4), 0x02), (bytes(4),)), "a long ping": answer((bytes(126), 0x89)),
           "no such kind": answer((b"", 0x83)), "too long": answer((bytes(70000),)),
           "too long in pieces": answer((bytes(40000), 0x02), (bytes(40000), 0x80)), "goodbye": answer((b"\3\xe8bye", 0x88))}
    say([*got.values()] == [1003, 1003] + [1002] * 6 + [1009, 1009, 1000], "bytes against the rules end the connection, with a reason", got)
    say(answer((b"are you there", 0x89)) == b"are you there", "a ping gets its answer")
    ws = Socket(room, "/mic?page=pieces")
    time.sleep(.3)
    room.tell("record")
    ws.send(b"\1\2\3\4\5\6", 0x02), ws.send(b"x", 0x89), ws.send(b"\7", 0x00), ws.send(b"\10", 0x80)
    time.sleep(.2)
    got = room.sound()[0]
    say(got == bytes(range(1, 9)), "a message in pieces, with a ping in between, is one message", got)
    ws.close()
    def flood():                                               # tiny messages, as fast as a program can send them
        ws, many, end = Socket(room, "/screen"), b"\x82\x80abcd" * 9999, time.monotonic() + 3
        while time.monotonic() < end:
            ws.s.sendall(many)
        ws.close()

    def spoken():
        ws, disturb = Socket(room, "/mic?page=steady"), threading.Thread(target=flood, daemon=True)
        start = time.monotonic()
        for i in range(400):                                   # packets of 10 ms: one second without the flood, then three with it
            time.sleep(max(0, start + i / 100 - time.monotonic()))
            ws.send(b"\1" * 1920)
            if i == 100:
                room.tell("record"), disturb.start()
        about = room.sound()[1]
        ws.close(), disturb.join(9), time.sleep(.5)
        missing = (about["lost"] + about["silence"]) / 48
        return [(missing < 400, "somebody floods the server, and the voice of a page still gets through",
                 f"{missing:.0f} of 3000 ms are missing")]
    steady(spoken)
    trouble = [l[:200] for l in room.log().splitlines() if re.match(r"\w*(Error|Exception)", l)]
    say(room.http("GET / HTTP/1.1") == 200 and not trouble, "nothing of this surprised the server", trouble or "")


def no_microphone(name, message):
    return f"MediaDevices.prototype.getUserMedia = async () => {{ throw new DOMException({message!r}, {name!r}); }};"


def part_refused(room, chrome):
    """no microphone: the page says why, and what to do"""
    for name, message, words in (
            ("NotAllowedError", "Permission denied by system", "On a Mac"), ("NotAllowedError", "Permission dismissed", "Try again"),
            ("NotFoundError", "Requested device not found", "Plug one in"),
            ("NotReadableError", "Could not start audio source", "another program"), ("OverconstrainedError", "", "not there any more")):
        page = Page(chrome, before=no_microphone(name, message))
        page.click("#speak")
        say(page.mode("refused", words) and page.text("speak") == "Try again", f"{name}, {message or 'no message'}", page.text("how"))
        page.close()
    page = Page(chrome, url="http://%s:%d/" % room.inside)
    page.click("#speak")
    say(page.mode("refused", "https"), "a page without https", page.text("how"))
    page.close()
    page = Page(chrome, before="window.asked = 0; MediaDevices.prototype.getUserMedia = () => new Promise(() => window.asked++);")
    page.click("#speak")
    until(lambda: page.js("asked")), page.click("#speak"), time.sleep(.3)
    asked, off = page.js("[asked, document.getElementById('speak').ariaDisabled]")
    say(page.mode("asking") and asked == 1 and off == "true", "while the browser asks, another click does nothing", page.text("how"))
    page.close()
    strict = Chrome(room.url, allowed=False)                   # this one asks
    try:
        page = Page(strict)
        page.click("#speak")
        say(page.mode("asking"), "the browser asks", page.text("how"))
        page.close()
        strict.call("Browser.setPermission", permission={"name": "microphone"}, setting="denied", origin=room.url)
        page = Page(strict)
        page.click("#speak")
        say(page.mode("refused", "beside the address"), "the person says no", page.text("how"))
        strict.call("Browser.setPermission", permission={"name": "microphone"}, setting="granted", origin=room.url)
        page.speak()
        say(True, "and then yes", page.text("how"))
        strict.call("Browser.setPermission", permission={"name": "microphone"}, setting="denied", origin=room.url)
        say(page.mode("gone", "allow it again"), "and no again, while the page speaks", page.text("how"))
        page.close()
    finally:
        strict.quit()


LOOK = """(async shot => {
    const image = new Image(), wrong = [];
    image.src = 'data:image/png;base64,' + shot;
    await image.decode();
    const g = new OffscreenCanvas(image.width, image.height).getContext('2d', {willReadFrequently: true}), dots = image.width / innerWidth;
    g.drawImage(image, 0, 0);
    const line = v => (v /= 255) <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4;
    const shown = e => e.checkVisibility() && (e.textContent.trim() || e.tagName === 'CANVAS');
    const name = e => e.id || e.textContent.trim().slice(0, 30) || e.tagName;
    let least = 99;
    for (const e of document.querySelectorAll('strong, span, p, dt, dd, select')) {
        const r = e.getBoundingClientRect();
        if (!shown(e)) continue;
        const style = getComputedStyle(e), words = e.tagName === 'SELECT' && e.disabled ? e.selectedOptions[0].text : '';
        g.font = style.font;                                   // a list hides that its words are cut off. With names of devices that may be
        const room = e.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
        if (words ? g.measureText(words).width > room : e.tagName !== 'SELECT' && e.scrollWidth > e.clientWidth + 1)
            wrong.push(`${name(e)} is cut off`);
        if (r.left < 0 || r.right > innerWidth + 1) wrong.push(`${name(e)} is outside of the window`);
        if (e.closest(':disabled, [aria-disabled=true]') || r.bottom > innerHeight) continue;
        const {data} = g.getImageData(...[r.x, r.y, r.width, r.height].map(v => Math.max(1, v * dots))), all = [];
        for (let i = 0; i < data.length; i += 4)               // how light each dot is
            all.push(.2126 * line(data[i]) + .7152 * line(data[i + 1]) + .0722 * line(data[i + 2]));
        all.sort((a, b) => a - b);
        const few = Math.floor(all.length * .002), back = all[all.length >> 1], ink = back < .3 ? all.at(-1 - few) : all[few];
        const contrast = (Math.max(back, ink) + .05) / (Math.min(back, ink) + .05);
        least = Math.min(least, contrast);
        if (contrast < 4.5) wrong.push(`${name(e)}: contrast ${contrast.toFixed(1)}`);
    }
    for (const e of document.querySelectorAll('button, select'))
        if (e.offsetHeight < 44) wrong.push(`${name(e)} is ${e.offsetHeight} high`);
    const root = document.documentElement, more = root.scrollHeight - innerHeight;
    if (root.scrollWidth > innerWidth) wrong.push(`the page is ${root.scrollWidth} wide`);
    const screen = document.querySelector('#rest:not([hidden])') || document.querySelector('#screen canvas');
    const things = [screen, ...document.querySelectorAll('#hint, #you > *, #pi > div, #silent, #note')].filter(shown);
    const apart = (p, q) => p.right < q.left + 1 || q.right < p.left + 1 || p.bottom < q.top + 1 || q.bottom < p.top + 1;
    for (const [i, a] of things.entries()) for (const b of things.slice(i + 1))
        if (!apart(a.getBoundingClientRect(), b.getBoundingClientRect())) wrong.push(`${name(a)} lies on ${name(b)}`);
    const s = screen.getBoundingClientRect(), stage = document.getElementById('stage').getBoundingClientRect();
    const left = s.left - stage.left, right = stage.right - s.right;
    if (Math.abs(left - right) > 1.5) wrong.push(`the screen is not in the middle: ${left}, ${right}`);
    if (Math.abs(s.width / s.height - 16 / 9) > .02) wrong.push(`the screen is ${s.width} x ${s.height}`);
    if (s.width < Math.min(.8 * innerWidth, 440)) wrong.push(`the screen is only ${s.width} wide`);
    const hint = document.getElementById('hint');
    return {wrong, least, more, width: s.width, part: s.width * s.height / innerWidth / innerHeight, hint: shown(hint) && hint.textContent};
})"""


def part_looks(room, chrome):
    """in windows of many sizes, and in all states: nothing is cut off, covered or hard to read (look at the pictures, too)"""
    def look(page, state, all_seen=True):                      # all_seen: without scrolling
        for size, (w, h, _) in SIZES.items():
            page.size(size)
            time.sleep(.4)
            found = page.js(f"{LOOK}({page.shot(f'{state}-{size}')!r})")
            if bool(found["hint"]) != (state != "off" and "phone" not in size):
                found["wrong"].append(f"the words about keyboard and mouse: {found['hint']!r}")
            say(not found["wrong"] and not (found["more"] and all_seen), f"{state}, {size} {w} x {h}", "; ".join(found["wrong"]) or
                f"the screen is {found['width']:.0f} wide, {found['part'] * 100:.0f} % of the window; contrast {found['least']:.1f} or more"
                + f"; {found['more']} more to scroll" * bool(found["more"]))
        page.close()
    page = Page(chrome)
    until(lambda: page.text("cable"))
    look(page, "idle")
    page = Page(chrome, before="""Object.assign(MediaDevices.prototype, {
        getUserMedia: () => new Promise(() => {}), enumerateDevices: async () => []});""")
    until(lambda: page.text("cable"))
    page.click("#speak")
    page.mode("asking")
    look(page, "asking")
    page = Page(chrome)
    room.tell("state", to={**page.js(PI), "speech": {"on": True, "by": [{"name": "Pi"}, {"name": "gpu"}, {"name": "ane"}]}})
    page.speak()
    page.js("document.querySelector('#screen canvas').focus()")
    until(lambda: "gpu" in page.text("who"))
    look(page, "live")
    page = Page(chrome)
    page.speak()
    room.tell("switch", name="screen", on=False), room.tell("switch", name="gomic", on=False), room.tell("state", to="")
    page.mode("live", "Pi is off"), until(lambda: "no answer" in page.text("silent"), 15)
    look(page, "off")
    room.tell("switch", name="screen", on=True), room.tell("switch", name="gomic", on=True)
    room.tell("state", to={                                    # long words
        "screen": {"fps": 5.2}, "mic": {"there": True, "name": "ReSpeaker 2-Mics Pi HAT V2.0 (TLV320AIC3104)"},
        "ethernet": {"up": True, "address": ""}, "speech": {"on": True, "by": [{"name": c * 15} for c in "abc"]},
        "wifi": {"wanted": True, "state": "ASKS FOR AN ADDRESS", "address": "", "name": "a-network-with-32-characters-xyz"}})
    page = Page(chrome, before=no_microphone("NotAllowedError", "Permission denied"))
    until(lambda: "32-char" in page.text("wifi"))
    page.click("#speak")
    look(page, "refused", all_seen=False)


PARTS = {n[5:]: f for n, f in list(globals().items()) if n.startswith("part_")}


# ---- a Pi that runs

PICTURE = """(() => {                                          // what the page shows now of the screen, as a number
    const g = new OffscreenCanvas(160, 90).getContext('2d');
    g.drawImage(document.querySelector('#screen canvas'), 0, 0, 160, 90);
    return g.getImageData(0, 0, 160, 90).data.reduce((h, v) => Math.imul(h ^ v, 16777619), 1);
})()"""


def against(url, qmp):
    """The page of a Pi that runs. What it says is asked twice: the Pi itself, and QEMU, if there is a way to it. A Pi in a busy emulator
    may need seconds for a picture, and it looks at the sound once for each: so there is time."""
    def pi():
        return page.js(PI) or {}

    def gomic(*names, of="mic"):                               # or of="hat"; None: there is no such thing
        os.chdir(pathlib.Path(qmp).parent)                     # the path of a socket has at most 107 characters
        with socket.socket(socket.AF_UNIX) as s, s.makefile("rw") as f:
            s.settimeout(10)
            s.connect(pathlib.Path(qmp).name)
            ask = [("qom-get", {"path": f"/machine/peripheral/{of}", "property": n}) for n in names]
            f.write("".join(json.dumps({"execute": e, "arguments": a}) + "\n" for e, a in [("qmp_capabilities", {}), *ask]))
            f.flush()
            said = itertools.islice((m for m in map(json.loads, f) if "return" in m or "error" in m), 1 + len(names))
            return [m.get("return") for m in said][1:]

    def run(*order):
        home = pathlib.Path(qmp).parent
        done = subprocess.run([LAB / "run", *order], text=True, capture_output=True, timeout=120,
                              env={**os.environ, "RPI_FLOW_NAME": home.name, "RPI_FLOW_WORK": str(home.parent.parent)})
        if done.returncode:
            raise RuntimeError(done.stdout + done.stderr)

    def record(seconds):                                       # on the Pi's own card
        name, before = time.strftime("live-%H%M%S.wav"), gomic("dropped", "silence")
        run("sh", "record", str(seconds), name)
        run("get", name, str(OUT / "heard.wav"))
        lost, silence = (now - then for now, then in zip(gomic("dropped", "silence"), before))
        return (OUT / "heard.wav").read_bytes()[44:], {"lost": lost, "silence": silence, "cuts": math.inf if lost or silence else 0}

    def hears(hz):
        p = pi()["sound"]
        return p if (abs(p["peak_hz"] - hz) < 30 and p["level"] > .1 if hz else p["level"] < .02) else None

    chrome = Chrome(url)
    try:
        page = Page(chrome)
        until(lambda: page.js("document.getElementById('silent').hidden"))
        s = pi()
        size = page.js("(c => [c.width, c.height])(document.querySelector('#screen canvas'))")
        say(size == [s["screen"]["width"], s["screen"]["height"]], "the page shows the Pi's screen", f"{size[0]} x {size[1]}")
        (n, one), t = page.js(f"[pictures, {PICTURE}]"), time.time()
        time.sleep(5 if s["screen"]["fps"] > 3 else 20)
        (m, two), took, drawn = page.js(f"[pictures, {PICTURE}]"), time.time() - t, pi()["screen"]["frames"] - s["screen"]["frames"]
        say(one != two and (m - n) / took > .3 * min(drawn / took, 10), "it moves",
            f"{(m - n) / took:.1f} pictures a second in the browser; the Pi draws {drawn / took:.1f}")
        s = pi()
        say(page.text("cable") == s["ethernet"]["address"] and s["wifi"]["address"] in page.text("wifi")
            and page.text("ear") == s["mic"]["name"], "what the Pi says of itself", page.text("pi"))
        for where in ((.25, .75), (.6, .3)):
            page.click("#screen canvas", *where)
            x, y = (part * whole for part, whole in zip(where, size))
            good = until(lambda: abs((at := pi()["pointer"])["x"] - x) < 5 and abs(at["y"] - y) < 5)
            say(good, f"the mouse, at {x:.0f}, {y:.0f}", "the Pi's pointer is at {x}, {y}".format(**pi()["pointer"]))
        for on in (True, False):
            page.press("F1", "F1", 112)
            say(until(lambda: pi()["look"]["console"] is on), "the keyboard: F1 " + ("opens the shell" if on else "closes it"))
        say(until(lambda: hears(None), 30), "before anybody speaks the Pi hears nothing", pi()["sound"])
        page.speak()
        say(until(lambda: hears(LEFT[0]), 30), f"the Pi hears the tone of the browser, {LEFT[0]} Hz", pi()["sound"])
        if qmp:
            def fetched(of="mic"):
                names = ("delivered" if of == "hat" else "frames", "silence", "dropped")
                behind, a, t = page.js("behind()"), gomic(*names, of=of), time.time()
                time.sleep(10)
                b, took, (waiting, latency) = gomic(*names, of=of), time.time() - t, gomic("waiting", "latency", of=of)
                own, (frames, silence, dropped) = max(0, page.js("behind()") - behind), (y - x for x, y in zip(a, b))
                good = abs(frames / took / 48000 - 1) < .05 and silence / 48 < 200 + own and latency
                return [(good, f"the {'HAT' if of == 'hat' else 'Go Mic'}, as QEMU sees it, for 10 seconds",
                         f"{frames / took:.0f} samples a second, {silence / 48:.0f} ms of silence, {dropped / 48:.0f} ms dropped; "
                         f"{waiting / 48:.0f} ms wait, and no more than {latency} may; Chrome itself lost {own:.0f} ms")]
            steady(fetched)
            good_tone(types.SimpleNamespace(record=record), page, "what the Pi has recorded of it", 5)
        page.shot("running")
        if qmp and gomic("version", of="hat") != [None]:       # run up --hat 2
            run("unplug", "mic")
            say(until(lambda: pi()["mic"]["hat"], 30), "the Go Mic is pulled out: the Pi listens to its HAT", pi()["mic"]["name"])
            say(until(lambda: hears(LEFT[0]), 30), f"and hears the tone of the browser there, {LEFT[0]} Hz", pi()["sound"])
            say(until(lambda: page.text("ear") == pi()["mic"]["name"]), "the page says so", page.text("ear"))
            steady(lambda: fetched("hat"))
            page.shot("hat")
            run("plug", "mic")
            say(until(lambda: not pi()["mic"]["hat"], 30) and until(lambda: hears(LEFT[0]), 30),
                "the Go Mic comes back: the Pi hears the tone there", (pi()["mic"]["name"], pi()["sound"]))
            steady(fetched)
            say(gomic("latency", of="hat") == [0], "and the HAT is ready for a file again")
        page.click("#speak")
        say(page.mode("idle") and until(lambda: hears(None), 30), "Stop: the Pi hears nothing any more", pi()["sound"])
        if qmp:
            say(until(lambda: gomic("latency") == [0]), "and the Go Mic is ready for a file again: nothing of that will be dropped")
        say(not page.wrong, "no errors in the browser", page.wrong or "")
    except (RuntimeError, OSError, KeyError, TypeError) as e:
        say(False, "the page of a Pi that runs", repr(e))
    finally:
        chrome.quit()


def main(args):
    if args == ["list"]:
        return print("\n".join(f"{n:10} {f.__doc__}" for n, f in PARTS.items()))
    OUT.mkdir(parents=True, exist_ok=True)
    signal.signal(signal.SIGTERM, lambda *_: sys.exit("stopped"))              # then "finally" takes browser and container away
    if args[:1] == ["--url"] and len(args) in (2, 4) and args[2:3] in ([], ["--qmp"]):
        against(args[1], os.path.abspath(args[3]) if args[3:] else None)
        return end()
    if unknown := [a for a in args if a not in PARTS]:
        sys.exit(f"no part {unknown[0]!r}; there are: {' '.join(PARTS)}")
    room, chrome = Room(), None
    try:
        chrome = Chrome(room.url)
        for name in args or PARTS:
            print(f"---- {name}: {PARTS[name].__doc__}", flush=True)
            try:
                PARTS[name](room, chrome)
            except (RuntimeError, OSError, IndexError, ValueError) as e:
                say(False, name, e)
            room.tell("state", to=None)
    finally:
        if chrome:
            chrome.quit()
        room.stop()
    end()


def end():
    print("all ok" if not failed else f"{len(failed)} FAILED")
    if failed and (busy := os.getloadavg()[0]) > 3 * os.cpu_count():
        print(f"The load is {busy:.0f}, for {os.cpu_count()} processors: at such a time sound and pictures break up by themselves")
    sys.exit(bool(failed))


if __name__ == "__main__":
    main(sys.argv[1:])
