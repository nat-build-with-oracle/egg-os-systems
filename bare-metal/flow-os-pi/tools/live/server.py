#!/usr/bin/env python3
"""A web page with the screen of the emulated Pi, on which a person can speak to it. Runs beside QEMU and needs only Python's own library.

  /         the page: index.html, next to this file
  /novnc/   noVNC, the VNC viewer that the page uses
  /letters  the font of the Pi's own text, if it is there
  /screen   WebSocket: QEMU's VNC server, byte for byte
  /mic      WebSocket: a browser's microphone for the emulated Go Mic, or for the ReSpeaker HAT if the Pi listens to that: s16le,
            2 channels, 48000 Hz. One page at a time
  /state    JSON: what the Pi says of itself, and how the sound gets on
  /log      the log of the Pi, as text

Whoever opens the page has the keyboard and the mouse of the Pi. So its port belongs on 127.0.0.1, with "tailscale serve" in front.
"""
import argparse, array, asyncio, base64, collections, errno, hashlib, ipaddress, json, math, os, pathlib, re, socket, sys, time
import urllib.parse

TYPES = {".js": "text/javascript", ".html": "text/html; charset=utf-8", ".ttf": "font/ttf"}
FRAME, RATE = 4, 48000                                         # of the sound: bytes for left and right together, and how many in a second
PIECE = RATE // 100 * FRAME                                    # 10 ms
ROOM = 8 * PIECE                                               # as much may be on the way to the Go Mic
TAKEN, OFF = 4001, 4004                                        # why a WebSocket ends; index.html knows these numbers
OTHER_PAGE, PI_OFF = "another page has the microphone now", "the Pi is off"


def log(*words):
    print(time.strftime("%H:%M:%S"), *words, file=sys.stderr, flush=True)


# ---- HTTP

def ours(host):
    """Is the page to be opened under this name? A foreign site can let a name of its own point to this computer, and its scripts would
    then be of the same origin as our page. An IP address or a name in a tailnet it cannot have."""
    name = re.fullmatch(r"(?:\[([0-9a-f:.]+)\]|([a-z0-9.-]+))(?::\d+)?", host)
    if not name:
        return False
    name = name[1] or name[2]
    if name == "localhost" or name.endswith(".ts.net") or name in options.name:
        return True
    try:
        return bool(ipaddress.ip_address(name))
    except ValueError:
        return False


def reply(writer, status, kind, body, *headers):
    head = [f"HTTP/1.1 {status}", f"Content-Type: {kind}", f"Content-Length: {len(body)}", "Connection: close",
            "X-Content-Type-Options: nosniff", "Referrer-Policy: no-referrer", *headers]
    writer.write("\r\n".join(head).encode() + b"\r\n\r\n" + body)


def refuse(writer, status, why, *headers):
    reply(writer, status, "text/plain; charset=utf-8", why.encode() + b"\n", "Cache-Control: no-store", *headers)


def page(writer, host):
    """index.html, with a policy: nothing runs or loads but what is in it and what comes from here."""
    html = (HERE / "index.html").read_bytes()

    def inline(tag):
        return " ".join(f"'sha256-{base64.b64encode(hashlib.sha256(text).digest()).decode()}'"
                        for text in re.findall(rb"<%b\b[^>]*>(.*?)</%b>" % (tag, tag), html, re.S))
    policy = ("default-src 'none'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'; img-src data: blob:; font-src 'self'; "
              f"style-src {inline(b'style')}; script-src 'self' blob: {inline(b'script')}; worker-src blob:; "
              f"connect-src 'self' ws://{host} wss://{host}")
    reply(writer, "200 OK", TYPES[".html"], html, "Cache-Control: no-store", f"Content-Security-Policy: {policy}",
          "Permissions-Policy: microphone=(self), camera=(), geolocation=()")


def file_of(path):
    """The file behind a path, or None. The path may say what it wants: nothing outside of noVNC's two folders is found."""
    if path == "/letters":
        return options.letters if options.letters.is_file() else None
    try:
        file = options.novnc.joinpath(urllib.parse.unquote(path.removeprefix("/novnc/"))).resolve()
        inside = any(file.is_relative_to(options.novnc / folder) for folder in ("core", "vendor"))
        return file if path.startswith("/novnc/") and inside and file.suffix in TYPES and file.is_file() else None
    except (ValueError, OSError):                              # a NUL in it, too long, a circle of links
        return None


async def answer(request, headers, reader, writer):
    host = headers.get("host", "").lower()
    path, _, query = request.partition("?")
    if not ours(host):
        return refuse(writer, "403 Forbidden", "Open this page under its name in the tailnet, as localhost or with an IP address. "
                      "Another name is possible, too: server.py --name NAME")
    if path in ("/screen", "/mic"):
        key = headers.get("sec-websocket-key", "")
        if headers.get("upgrade", "").lower() != "websocket" or headers.get("sec-websocket-version") != "13" or not key:
            return refuse(writer, "426 Upgrade Required", "This is a WebSocket", "Upgrade: websocket", "Sec-WebSocket-Version: 13")
        if headers.get("origin", "").lower() not in (f"https://{host}", f"http://{host}"):      # any site may try to connect to any other
            log("refused: a page of another site wanted", path)
            return refuse(writer, "403 Forbidden", "Only our own page may connect here")
        key = base64.b64encode(hashlib.sha1(key.encode() + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest()).decode()
        writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      f"Sec-WebSocket-Accept: {key}\r\n\r\n").encode())
        with WebSocket(reader, writer, 1 << 20 if path == "/screen" else 1 << 16) as ws:
            return await (screen(ws) if path == "/screen" else mic.speak(ws, dict(urllib.parse.parse_qsl(query, True))))
    if path == "/":
        return page(writer, host)
    if path == "/state":
        said = json.dumps({**await pi.state(), "mic": mic.report()}).encode()
        return reply(writer, "200 OK", "application/json", said, "Cache-Control: no-store")
    if path == "/log":
        said = await pi.log()
        return reply(writer, "200 OK", "text/plain; charset=utf-8", said, "Cache-Control: no-store") if said else \
            refuse(writer, "502 Bad Gateway", "The Pi does not answer")
    if not (file := file_of(path)):
        return refuse(writer, "404 Not Found", "There is nothing here")
    about = file.stat()
    tag = f'ETag: "{about.st_mtime_ns:x}-{about.st_size:x}"'
    if headers.get("if-none-match") == tag[6:]:
        return reply(writer, "304 Not Modified", TYPES[file.suffix], b"", tag, "Cache-Control: no-cache")
    reply(writer, "200 OK", TYPES[file.suffix], file.read_bytes(), tag, "Cache-Control: no-cache")


async def serve(reader, writer):
    """One connection: one request, or a WebSocket."""
    try:
        async with asyncio.timeout(10):
            lines = (await reader.readuntil(b"\r\n\r\n")).decode("latin-1").split("\r\n")
        request, headers = re.fullmatch(r"GET (/[!-~]*) HTTP/1\.1", lines[0]), {}
        for line in filter(None, lines[1:]):
            name, _, value = line.partition(":")
            headers[name.lower()] = f"{headers[name.lower()]}, {value.strip()}" if name.lower() in headers else value.strip()
        if not request:
            return refuse(writer, "405 Method Not Allowed", "Only GET", "Allow: GET")
        await answer(request[1], headers, reader, writer)
        await finish(writer)
    except (asyncio.IncompleteReadError, asyncio.LimitOverrunError, ConnectionError, TimeoutError):
        pass                                                   # it has gone, or never was a browser
    finally:
        writer.close()


async def finish(writer):
    """Sends the rest, however slowly the other side takes it. But if that takes nothing for a minute, close() alone would wait for ever."""
    writer.close()
    left, since = 0, time.monotonic()
    while rest := writer.transport.get_write_buffer_size():
        if rest != left:
            left, since = rest, time.monotonic()
        elif time.monotonic() - since > 60:
            writer.transport.abort()
        await asyncio.sleep(1)


# ---- WebSocket: RFC 6455, our end of it, without extensions

class WebSocket:
    def __init__(self, reader, writer, most):
        self.reader, self.writer, self.most = reader, writer, most             # most: the longest message that makes sense here
        self.heard, self.ends = time.monotonic(), False

    def __enter__(self):
        self.look()
        return self

    def __exit__(self, *_):
        self.timer.cancel()

    def look(self):
        """A phone that walks out of reach says no goodbye, and a dead connection looks like a quiet one: ask. The page wants to know the
        same, but its browser tells it nothing of a ping: the empty message is for the page."""
        if time.monotonic() - self.heard > 30:
            return self.writer.transport.abort()
        self.frame(9, b"")
        self.send("")
        self.timer = asyncio.get_running_loop().call_later(4, self.look)

    def frame(self, kind, data):
        if not self.writer.is_closing():
            n = len(data)
            size = bytes([n]) if n < 126 else b"\x7e" + n.to_bytes(2, "big") if n < 65536 else b"\x7f" + n.to_bytes(8, "big")
            self.writer.write(bytes([0x80 | kind]) + size + data)

    def send(self, data):
        if not self.ends:
            self.frame(*((1, data.encode()) if isinstance(data, str) else (2, data)))

    def close(self, code, why=""):
        """messages() ends when the browser has answered this, or after 2 seconds."""
        if not self.ends:
            self.ends = True
            self.frame(8, code.to_bytes(2, "big") + why.encode())
            self.timer.cancel()
            self.timer = asyncio.get_running_loop().call_later(2, self.writer.transport.abort)

    async def messages(self):
        """What the browser sends, until one of the two has closed the connection."""
        whole, kind, get, since = b"", 0, self.reader.readexactly, time.monotonic()
        while True:
            if time.monotonic() - since > 0.002:               # it may send a million tiny ones: the others have their turn in between
                await asyncio.sleep(0)
                since = time.monotonic()
            first, n = await get(2)
            op, last, n, masked = first & 15, first & 0x80, n & 127, n & 128
            if op > 7:
                wrong = op > 10 or not last or n > 125
            else:                                              # a message begins inside of another, or one goes on that never began
                wrong = op > 2 or bool(op) == bool(kind)
            if wrong or not masked or first & 0x70:
                self.close(1002, "against the rules")
                return
            if n > 125:
                n = int.from_bytes(await get(2 if n == 126 else 8), "big")
            if len(whole) + n > self.most:
                self.close(1009, "too long")
                return
            mask = await get(4)
            data = int.from_bytes(await get(n), "big") ^ int.from_bytes((mask * (n // 4 + 1))[:n], "big")
            data = data.to_bytes(n, "big")
            self.heard = time.monotonic()
            if op == 8:
                self.close(int.from_bytes(data[:2], "big") if n > 1 else 1000)         # says it back, if we were not the first
                return
            if op == 9:
                self.frame(10, data)
                await self.writer.drain()                      # who only asks and never listens has to wait
            if op < 8:
                whole, kind = whole + data, op or kind
                if last:
                    yield kind, whole
                    whole, kind = b"", 0


# ---- the screen, the microphone, and what the Pi says

async def screen(ws):
    try:
        async with asyncio.timeout(3):
            reader, writer = await asyncio.open_connection(*options.screen)
    except OSError:
        ws.close(OFF, PI_OFF)
        async for _ in ws.messages():
            pass
        return

    async def picture():
        try:
            while data := await reader.read(1 << 14):          # small pieces: over a thin line, too, the page hears of us in time
                ws.send(data)
                await ws.writer.drain()
        except ConnectionError:
            pass
        ws.close(OFF, PI_OFF)
    task = asyncio.create_task(picture())
    try:
        async for _, data in ws.messages():
            if not writer.is_closing():
                writer.write(data)
                await writer.drain()
    finally:
        task.cancel()
        writer.close()


class Ear:
    """One of the two microphones that the Pi can have."""

    def __init__(self, path, name, fetches):
        self.path, self.name = str(path), name                 # its socket, and what QEMU calls it
        self.fetches = fetches                                 # its property that is not 0 while the Pi fetches the sound
        self.part = 1                                          # how loud: the microphones of the HAT are quiet, its chip makes up for that

    def hears(self, sound):
        if self.part == 1:
            return sound
        return array.array("h", (round(v * self.part) for v in array.array("h", sound))).tobytes()


class Mic:
    """The microphone of the Pi. What the page that has it sends goes to the emulated Go Mic, or to the HAT if the Pi listens to that. What
    these do not take waits here, but not for long: the oldest gets dropped, because a voice that comes late is worse than a small gap."""

    def __init__(self, ears, most):
        self.ears, self.most = ears, most / 1000               # the first one gets the sound
        self.ws, self.page, self.tasks = None, "", []          # who speaks: the WebSocket, and the number that the page gave itself
        self.waiting, self.fresh = collections.deque(), asyncio.Event()        # the sound, and when it came
        self.plugged, self.gomic = False, None                 # is the Pi on; what QEMU says of the Go Mic, None: nothing
        self.passed = 0                                        # frames that went into its socket, since we are connected
        self.begin()

    def begin(self):
        """A page begins to speak."""
        self.waiting.clear()
        self.taken = self.dropped = self.heard = 0             # frames, since then
        self.least, self.worst = math.inf, -math.inf           # how far the sound was behind the clock, in the present half second
        self.lumps = collections.deque(maxlen=60)              # the difference of the two in ms, for each half second of the last 30 s
        self.torn = collections.deque(maxlen=600)              # where sound got torn: the limit that would have been right; 5 min

    def report(self):
        """For the page. listens: does the Pi fetch the sound; waiting: in ms, here and in the Go Mic; taken: without what may still be on
        its way, because all of that can stand there and wait until somebody else's file is over"""
        inside = self.gomic or {"streaming": None, "waiting": 0}
        return {"live": bool(self.ws), "plugged": self.plugged, "listens": inside["streaming"],
                "taken": self.taken - min(self.passed, ROOM // FRAME), "dropped": self.dropped,
                "waiting": (sum(len(data) for _, data in self.waiting) // FRAME + inside["waiting"]) * 1000 // RATE}

    async def speak(self, ws, query):
        page = query.get("page", "")
        if self.ws and "again" in query and page != self.page:             # its connection broke, and meanwhile somebody else has begun
            ws.close(TAKEN, OTHER_PAGE)
        else:
            if self.ws:
                self.ws.close(TAKEN, OTHER_PAGE)
            log("microphone:", "a page speaks" if not self.ws else "the same page again" if page == self.page else "another page took over")
            self.ws, self.page = ws, page
            self.begin()
            self.tasks = self.tasks or [asyncio.create_task(t) for t in (self.feed(), self.care())]
        try:
            async for kind, data in ws.messages():
                if kind != 2 or len(data) % FRAME:
                    ws.close(1003, "wanted: s16le, 2 channels, 48000 Hz")
                elif self.ws is ws:
                    self.hear(data)
        finally:
            if self.ws is ws:
                log("microphone: the page has gone")
                self.ws, self.last = None, asyncio.create_task(self.leave())

    def hear(self, data):
        now, n = time.monotonic(), len(data) // FRAME
        behind = now * RATE - self.heard                       # the most just before something comes, the least just after it
        self.least, self.worst = min(self.least, behind - n), max(self.worst, behind)
        self.heard += n
        if self.plugged:                                       # otherwise the Pi would begin with something old when it comes back
            self.waiting.append((now, data))
            while now - self.waiting[0][0] > self.most:
                self.dropped += len(self.waiting.popleft()[1]) // FRAME
            self.fresh.set()

    async def feed(self):
        """Connected only while a page speaks: at other times somebody else can use the socket."""
        loop, ear = asyncio.get_running_loop(), self.ears[0]
        while True:
            with socket.socket(socket.AF_UNIX) as pipe:
                pipe.setblocking(False)
                # 80 ms may be on the way: a busy computer wakes both sides up late. Without this line: half a second, and that comes late
                pipe.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, ROOM)
                try:
                    # One speaks, one waits, and there is no room for a third: then this asks again (asyncio would take it for a connection)
                    while (error := pipe.connect_ex(ear.path)) == errno.EAGAIN:
                        self.plugged = True
                        await asyncio.sleep(0.1)
                    if error:
                        raise OSError(error, os.strerror(error))
                    log("microphone: plugged in")
                    self.plugged = True
                    while True:
                        await self.fresh.wait()
                        if self.waiting:                       # a new page may just have emptied it
                            _, piece = self.waiting.popleft()
                            await loop.sock_sendall(pipe, ear.hears(piece))
                            self.taken += len(piece) // FRAME
                            self.passed += len(piece) // FRAME
                        if not self.waiting:
                            self.fresh.clear()
                except OSError as e:
                    if self.plugged:
                        log("microphone: the Pi has gone:", e.strerror)
                finally:
                    self.plugged, self.passed = False, 0
                    self.waiting.clear()
                    self.fresh.clear()
            await asyncio.sleep(0.5)

    async def care(self):
        """Twice in a second: looks after the Go Mic, and tells the page how it goes."""
        late, before = False, None                             # before: the last answer. Sometimes there is none, but QEMU goes on counting
        while True:
            await asyncio.sleep(0.5)
            # Some browsers send the sound in lumps, and a weak Wi-Fi makes some: as much has to wait as such a lump holds, and a bit more,
            # or each one gets cut, with a hole before the next. Later is better than torn. A single hiccup does not count: it shows in one
            # half second, or in two
            if self.worst > self.least:
                self.lumps.append(round((self.worst - self.least) * 1000 / RATE))
            self.least, self.worst = math.inf, -math.inf
            lump, enough = (sorted(them)[-3:][0] if them else 0 for them in (self.lumps, self.torn))
            limit = max(options.latency, min(max(lump + 30, enough), options.latency + 100))
            # A file may play when we come or when the Pi comes back, and it stays whole: the limit has to wait until all that is in the
            # Go Mic is ours (it holds 200 ms)
            limits = [max(lump + 10, enough, limit // 2)] * late + [limit] if self.ws and self.passed > RATE // 2 else []
            now = self.gomic = await self.visit(*limits)
            if self.ws and now and not now["streaming"] and await self.other():
                now = before = None
            if now and before:
                self.dropped += max(0, now["dropped"] - before["dropped"])
                lost, missing = now["dropped before"] - before["dropped"], now["silence"] - before["silence"]
                # Too much for the limit, and too little a moment later: the Pi fetches in jerks, because its computer is busy
                torn = min(lost, missing) * 1000 // RATE
                self.torn.append(limit + torn if torn > 0 else 0)
                # No two clocks agree. If the Pi's is slower, the sound stands at the limit after some minutes, and would lose a bit with
                # each packet: one larger step is better, half of it away. (If it is faster, the Pi hears nothing for a moment now and then)
                late = lost > 0 and missing == 0
            before = now or before
            if self.ws:
                self.ws.send(json.dumps(self.report()))

    async def other(self):
        """The Pi does not fetch this sound. If it listens to its other microphone, that one gets the sound from now on."""
        now = await self.visit(ear=self.ears[1])
        if not now or not now["streaming"]:
            return False
        self.tasks[0].cancel()                                 # it may wait for the first one for ever: that is unplugged
        await self.visit(0)                                    # as it was, for a file
        self.ears.reverse()
        log("microphone: the Pi listens to", self.ears[0].name)
        self.tasks[0] = asyncio.create_task(self.feed())
        self.plugged, self.gomic = True, None                  # it has just answered. But no sound is there yet: nothing to tell the page
        return True

    async def leave(self):
        """The Go Mic as it was, and only then the socket for the next one: a file that waits for it would lose its beginning."""
        done = await self.visit(0)
        if self.ws:                                            # a page speaks again
            return
        for t in self.tasks:
            t.cancel()
        self.tasks, self.gomic = [], None
        for _ in range(60):                                    # somebody else spoke with QEMU just then, and may take long
            if done or self.ws or not options.qmp.exists():
                break
            await asyncio.sleep(1)
            done = self.ws or await self.visit(0)

    async def visit(self, *limits, ear=None):
        """Tells the Go Mic how much sound may wait in it, in ms; what is older it drops. Normal is 0: all sound waits, and so does the
        sender. That is right for a file ("run say"), but a voice would be late for good after one hiccup of the network: nobody ever
        catches up. Several limits: one after the other; none: as it is. And asks how it goes, in samples."""
        ear = ear or self.ears[0]
        names = (ear.fetches, "waiting", "silence", "dropped")

        def ask(what, name, **more):
            return {"execute": what, "arguments": {"path": ear.name, "property": name, **more}}
        asked = [{"execute": "qmp_capabilities"}, ask("qom-get", "dropped"), ask("qom-get", "version"),
                 *(ask("qom-set", "latency", value=ms) for ms in limits), *(ask("qom-get", name) for name in names)]
        said = []
        try:
            async with asyncio.timeout(1):                     # QEMU hears one visitor at a time: ask, and go
                reader, writer = await asyncio.open_unix_connection(options.qmp)
                try:
                    writer.write("".join(json.dumps(a) + "\n" for a in asked).encode())
                    while len(said) < len(asked):
                        answer = json.loads(await reader.readline())
                        said += [answer] if "return" in answer or "error" in answer else []        # the rest: a greeting, and events
                finally:
                    writer.close()
        except (OSError, ValueError):                          # it is off, or takes too long
            return None
        ear.part = {1: 0.0089, 2: 0.0398}.get(said[2].get("return"), 1)        # the Go Mic has no version. These are 41 and 28 dB
        if "error" in said[1] or "error" in said[-1]:          # it is unplugged
            return {"streaming": False, "waiting": 0, "silence": 0, "dropped": 0, "dropped before": 0}
        streaming, *rest = (a["return"] for a in said[-4:])
        return {"dropped before": said[1]["return"], "streaming": bool(streaming), **dict(zip(names[1:], rest))}


class Pi:
    """Asks the Pi what it says of itself, once in a second at most, however many pages are open."""

    def __init__(self, addresses):
        self.addresses, self.lock = list(addresses), asyncio.Lock()        # one for each of its networks; the first that answers counts
        self.at, self.said = -9, {}

    async def state(self):
        async with self.lock:
            if time.monotonic() - self.at > 0.9:
                why = []
                for address in list(self.addresses):
                    try:
                        async with asyncio.timeout(2):
                            self.said = {"pi": await self.ask(address), "address": address}
                        self.addresses.sort(key=lambda a: a != address)    # the next time this one is the first
                        break
                    except TimeoutError:
                        why.append(f"{address}: no answer")
                    except (OSError, ValueError) as e:
                        why.append(f"{address}: {os.strerror(e.errno).lower() if getattr(e, 'errno', None) else e}")
                else:
                    self.said = {"pi": None, "why": "; ".join(why)}
                self.at = time.monotonic()
            return self.said

    async def log(self):
        async with self.lock:
            for address in self.addresses:
                try:
                    async with asyncio.timeout(3):
                        return await self.get(address, "/log")
                except (TimeoutError, OSError, ValueError):
                    pass

    async def ask(self, address):
        said = json.loads(await self.get(address, "/state"), parse_constant=lambda _: None)        # NaN is not JSON, a browser would refuse all of it
        if not isinstance(said, dict):
            raise ValueError("not an object")
        return said

    @staticmethod
    async def get(address, path):
        host, _, port = address.partition(":")
        reader, writer = await asyncio.open_connection(host, int(port or 80))
        try:
            writer.write(f"GET {path} HTTP/1.1\r\nHost: {address}\r\nConnection: close\r\n\r\n".encode())
            answer = b""
            while data := await reader.read(65536):
                answer += data
                if len(answer) > 1 << 18:
                    raise ValueError("an endless answer")
        finally:
            writer.close()
        head, _, body = answer.partition(b"\r\n\r\n")
        if not re.match(rb"HTTP/1\.[01] 200 ", head):
            raise ValueError("it answers: " + head[:80].decode("latin-1").splitlines()[0] if head else "it hangs up")
        return body


# ---- the start

def place(text):
    host, _, port = text.rpartition(":")
    return host.strip("[]"), int(port)


async def main():
    global mic, pi
    ears = [Ear(options.mic, options.gomic, "streaming"), Ear(options.hat, "/machine/peripheral/hat", "rate")]
    mic, pi = Mic(ears, options.queue), Pi(options.pi or ["10.0.2.15", "10.0.3.15"])
    server = await asyncio.start_server(serve, *options.listen)
    log("the page is at", *(f"http://{a}:{p}/" for a, p, *_ in (s.getsockname() for s in server.sockets)))
    await server.serve_forever()


HERE = pathlib.Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument("--listen", type=place, default="0.0.0.0:6080", metavar="HOST:PORT", help="for the page (%(default)s)")
parser.add_argument("--screen", type=place, default="127.0.0.1:5901", metavar="HOST:PORT", help="QEMU's VNC server (%(default)s)")
parser.add_argument("--mic", type=pathlib.Path, default="/pi/mic.sock", metavar="SOCKET", help="of the emulated Go Mic (%(default)s)")
parser.add_argument("--hat", type=pathlib.Path, default="/pi/hat.sock", metavar="SOCKET",
                    help="of the emulated ReSpeaker HAT (%(default)s)")
parser.add_argument("--qmp", type=pathlib.Path, default="/pi/qmp.sock", metavar="SOCKET", help="where QEMU takes orders (%(default)s)")
parser.add_argument("--gomic", default="/machine/peripheral/mic", metavar="PATH", help="the Go Mic there (%(default)s)")
parser.add_argument("--latency", type=int, default=60, metavar="MS",
                    help="how much sound may wait in the Go Mic (%(default)s); up to 100 more if it comes in lumps")
parser.add_argument("--pi", action="append", metavar="ADDRESS",
                    help="where the Pi answers /state; may be given several times (10.0.2.15, 10.0.3.15)")
parser.add_argument("--name", action="append", default=[], type=str.lower, metavar="HOST",
                    help="another name under which the page may be opened")
parser.add_argument("--queue", type=int, default=80, metavar="MS", help="how much may wait here, if it takes nothing (%(default)s)")
parser.add_argument("--novnc", type=lambda p: pathlib.Path(p).resolve(), default="/usr/share/novnc", metavar="FOLDER", help="(%(default)s)")
parser.add_argument("--letters", type=pathlib.Path, default="/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
                    metavar="FILE", help="a font, TrueType (%(default)s)")
options = parser.parse_args()
if not (options.novnc / "core/rfb.js").is_file():
    sys.exit(f"there is no noVNC in {options.novnc}")
try:
    asyncio.run(main())
except KeyboardInterrupt:
    pass
