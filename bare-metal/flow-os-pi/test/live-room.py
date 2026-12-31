"""What the page of tools/live has around it, without an emulator: a VNC server with a picture, the socket of the Go Mic, and a Pi that says
how it is. It starts tools/live/server.py, too. live.py runs all this in the tool box, with an empty folder at /pi, and tells it what
to do through /pi/room.sock: a line of JSON for each order, and one for each answer.   live-room.py [PICTURE.png]

What comes out of it: /pi/mic.raw, all the sound that the Pi has fetched from its Go Mic, /pi/hat.raw, the same of the HAT, and
/pi/server.log."""
import asyncio, hashlib, io, json, os, socket, struct, sys, time
from PIL import Image, ImageDraw

WIDTH, HEIGHT, SQUARE = 1280, 720, (600, 690, 616, 706)
LOG = "[   0.0] a log with a <b>name</b> in it: ลูกแก้ว\n[   0.1] its second line\n"
STATE = {"screen": {"width": WIDTH, "height": HEIGHT, "fps": 29.7}, "mic": {"there": True, "rate": 48000, "name": "Samson GoMic"},
         "ethernet": {"there": True, "up": True, "address": "10.0.2.15"},
         "wifi": {"wanted": True, "state": "CONNECTED", "there": True, "up": True, "address": "10.0.3.15", "name": "flow-lab"}}


def picture():
    if sys.argv[1:]:
        return Image.open(sys.argv[1]).convert("RGB").resize((WIDTH, HEIGHT))
    img = Image.new("RGB", (WIDTH, HEIGHT), (5, 13, 38))
    d = ImageDraw.Draw(img)
    for x in range(0, WIDTH, 40):
        d.line((x, 0, x, HEIGHT), fill=(20, 40, 90))
    d.ellipse((400, 120, 880, 600), fill=(20, 71, 173), outline=(255, 209, 66), width=6)
    d.rectangle((0, 0, WIDTH - 1, HEIGHT - 1), outline=(255, 0, 0))                    # the outermost pixels: nothing may cover them
    return img


class GoMic:
    """The emulated microphone, as tools/qemu/new/hw/usb/dev-gomic.c does it, and the Pi that fetches from it. Buffer: ms of sound that it
    has room for, then the sender waits. Latency: ms that may wait, then the oldest is dropped and nobody waits; 0 is off. Jerk: for so
    many seconds all stands still, about twice in a second, as in a busy computer; then the Pi fetches what it has missed.
    The microphones of the HAT behave the same: "hat" is a second one of these, or None."""

    def __init__(self, name="mic"):
        self.name, self.hat, self.fetches = name, None, name == "mic"
        self.there = True                                      # if not: its socket is there, but nobody reads it
        self.buffer, self.speed, self.jerk, self.tasks = 200, 1, 0, []         # speed: of the Pi's clock; ours is 1
        self.file = open(f"/pi/{name}.raw", "wb")
        self.record()

    def record(self):                                          # from now on, into an empty file
        self.file.truncate(0)
        self.file.seek(0)
        self.arrived, self.fetched, self.limits, self.silence, self.cuts, self.lost = [], [], [], 0, 0, 0

    async def switch(self, on):
        if on:
            self.latency, self.dropped, self.all_silence, self.waiting, self.connected = 0, 0, 0, bytearray(), False
            self.tasks = [asyncio.create_task(t) for t in (self.listen(), self.fetch())]
            if self.name == "mic":                             # it answers for the HAT, too
                self.visitor = asyncio.Lock()
                qmp = await asyncio.start_unix_server(self.qmp, "/pi/qmp.sock")
                self.tasks.append(asyncio.create_task(qmp.serve_forever()))
        else:
            for t in self.tasks:
                t.cancel()
            await asyncio.wait(self.tasks)
            for name in (self.name, "qmp")[:1 + (self.name == "mic")]:
                os.path.exists(f"/pi/{name}.sock") and os.unlink(f"/pi/{name}.sock")

    async def listen(self):                                    # one sender at a time, the next one waits
        loop = asyncio.get_running_loop()
        with socket.socket(socket.AF_UNIX) as door:
            door.setblocking(False)
            door.bind(f"/pi/{self.name}.sock")
            door.listen(1)
            try:
                while True:
                    sender, _ = await loop.sock_accept(door)
                    with sender:
                        self.connected = True
                        while True:
                            room = (1000 if self.latency else self.buffer) * 192 - len(self.waiting)
                            if room <= 0 or not self.there:
                                await asyncio.sleep(0.001)
                                continue
                            try:
                                data = await loop.sock_recv(sender, room)
                            except ConnectionError:
                                break
                            if not data:
                                break
                            self.arrived.append((time.time(), len(data) // 4))
                            self.waiting += data
                            self.drop()
                        self.connected = False
            finally:
                self.connected = False

    def drop(self):
        if self.latency and (old := len(self.waiting) - self.latency * 192) > 0:
            del self.waiting[:old]
            self.dropped += old // 4
            self.lost += old // 4
            self.cuts += 1

    async def fetch(self):                                     # as fast as it was spoken; if nothing is there, the Pi hears silence
        at = jerked = time.monotonic()
        while True:
            await asyncio.sleep(0.001)
            if self.jerk and time.monotonic() - jerked > .43:
                time.sleep(self.jerk)
                jerked = time.monotonic()
            rate = 48000 * self.speed
            n = int((time.monotonic() - at) * rate)
            at += n / rate
            if self.fetches:
                data = self.waiting[:n * 4]
                del self.waiting[:n * 4]
                self.file.write(data)
                missing = n - len(data) // 4
                self.silence += missing
                self.all_silence += missing
                if data:
                    self.fetched.append((time.time(), len(data) // 4))

    async def qmp(self, reader, writer):
        async with self.visitor:                               # one at a time, the next one does not even get a greeting
            writer.write(b'{"QMP": {}}\n{"event": "NOTHING"}\n')
            async for line in reader:
                order = json.loads(line)
                to, answer = order.get("arguments", {}), {"return": {}}
                ear = {"": self, "/machine/peripheral/mic": self, "/machine/peripheral/hat": self.hat}[to.get("path", "")]
                if not ear or not ear.there:
                    answer = {"error": {"class": "DeviceNotFound", "desc": "there is none"}}
                elif order["execute"] == "qom-set":
                    assert to["property"] == "latency"
                    ear.latency = to["value"]
                    ear.limits.append(ear.latency)
                    ear.drop()
                elif order["execute"] == "qom-get":
                    has = {"dropped": ear.dropped, "waiting": len(ear.waiting) // 4, "silence": ear.all_silence}
                    has |= {"streaming": ear.fetches} if ear is self else {"rate": 48000 * ear.fetches, "version": 2}
                    answer = {"return": has[to["property"]]} if to["property"] in has else {"error": {"desc": "no such property"}}
                writer.write(json.dumps(answer).encode() + b"\n")
            writer.close()


class Room:
    def __init__(self):
        self.img, self.viewers, self.seen, self.screen, self.jpegs = picture(), set(), [], None, 0
        self.still = False                                     # then nothing on the screen changes
        self.gomic, self.state, self.asked = GoMic(), STATE, 0

    # ---- the screen: RFB 3.8, no password. Raw pixels, and what moves as JPEG, as QEMU sends it. It writes down keys and mouse

    async def viewer(self, reader, writer):
        get, dirty, tight = reader.readexactly, (0, 0, WIDTH, HEIGHT), False
        self.viewers.add(writer)
        try:
            writer.write(b"RFB 003.008\n")
            await get(12)
            writer.write(b"\1\1")
            await get(1)
            writer.write(bytes(4))
            await get(1)
            writer.write(WIDTH.to_bytes(2, "big") + HEIGHT.to_bytes(2, "big")
                         + bytes([32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0]) + (4).to_bytes(4, "big") + b"room")
            while True:
                kind = (await get(1))[0]
                if kind == 0:
                    assert (await get(19))[13:16] == bytes([0, 8, 16]), "only the order red, green, blue"
                elif kind == 2:
                    n = int.from_bytes((await get(3))[1:], "big")
                    self.wishes = struct.unpack(f">{n}i", await get(4 * n))
                    tight = 7 in self.wishes
                elif kind == 3:
                    if not (await get(9))[0]:
                        dirty = (0, 0, WIDTH, HEIGHT)
                    await self.show(writer, dirty, tight)
                    dirty = None
                elif kind == 4:
                    down, _, _, *key = await get(7)
                    self.seen.append(["key", bool(down), int.from_bytes(bytes(key), "big")])
                elif kind == 5:
                    buttons, *at = await get(5)
                    self.seen.append(["mouse", buttons, int.from_bytes(bytes(at[:2]), "big"), int.from_bytes(bytes(at[2:]), "big")])
                elif kind == 6:
                    await get(abs(int.from_bytes((await get(7))[3:], "big", signed=True)))
                else:
                    raise ValueError(f"message {kind}")
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        finally:
            self.viewers.discard(writer)
            writer.close()

    async def show(self, writer, dirty, tight):                # all of it once, then a small square that changes 20 times in a second
        if not dirty:
            await asyncio.sleep(0.05)
            while self.still:
                await asyncio.sleep(0.05)
            v, dirty = int(time.monotonic() * 97) % 256, SQUARE
            self.img.paste((v, 255 - v, 128), dirty)
        x0, y0, x1, y1 = dirty
        head = b"\0\0\0\1" + struct.pack(">4H", x0, y0, x1 - x0, y1 - y0)
        if tight and dirty == SQUARE:
            self.img.crop(dirty).save(file := io.BytesIO(), "JPEG", quality=90)
            data, self.jpegs = file.getvalue(), self.jpegs + 1
            assert 127 < len(data) < 16384                     # a length of two bytes, 7 bits in each
            writer.write(head + struct.pack(">i3B", 7, 0x90, len(data) & 127 | 128, len(data) >> 7) + data)
        else:
            writer.write(head + bytes(4) + self.img.crop(dirty).convert("RGBX").tobytes())
        await writer.drain()

    def hash(self):                                            # without the square that changes
        img = self.img.convert("RGBA")
        img.paste((0, 0, 0, 0), SQUARE)
        return hashlib.sha256(img.tobytes()).hexdigest()

    # ---- the Pi's own web server

    async def pi(self, reader, writer):
        request = await reader.readuntil(b"\r\n\r\n")
        path = request.split(b" ")[1]
        self.asked += path == b"/state"
        if isinstance(self.state, dict):
            assert request.startswith(b"GET %b HTTP/1.1\r\n" % path)
            body = {b"/state": json.dumps(self.state), b"/log": LOG}[path].encode()
            writer.write(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\n" % len(body))
            writer.write(b"Connection: close\r\n\r\n" + body)
        elif self.state:                                       # any other answer, as it is
            writer.write(self.state.encode())
        else:
            await asyncio.sleep(5)
        writer.close()

    # ---- orders

    async def switch(self, name, on):
        if name == "gomic":
            await self.gomic.switch(on)
        elif name == "hat":
            hat = self.gomic.hat or GoMic("hat")
            self.gomic.hat = hat if on else None
            await hat.switch(on)
        elif on:
            self.screen = await asyncio.start_server(self.viewer, "127.0.0.1", 5901)
        else:
            self.screen.close()
            for v in list(self.viewers):
                v.close()

    async def orders(self, reader, writer):
        async for line in reader:
            order, answer, mic = json.loads(line), None, self.gomic
            both = [mic, mic.hat][:1 + bool(mic.hat)]
            match order.pop("do"):
                case "switch": await self.switch(**order)
                case "gomic": vars(mic).update(order)
                case "hat": vars(mic.hat).update(order)
                case "state": self.state = STATE if order["to"] is None else order["to"]
                case "asked": answer, self.asked = self.asked, 0
                case "seen": answer, self.seen = self.seen, []
                case "still": self.still = order["on"]
                case "picture": answer = self.hash()
                case "jpegs": answer = self.jpegs
                case "wishes": answer = self.wishes            # of the last viewer: numbers of RFB's encodings
                case "record":
                    for ear in both:
                        ear.record()
                case "sound":
                    mic = both[order.get("ear") == "hat"]
                    mic.file.flush()
                    names = "arrived fetched limits silence cuts lost dropped latency connected"   # the first six: since "record"
                    answer = {n: getattr(mic, n) for n in names.split()}
            writer.write(json.dumps(answer).encode() + b"\n")

    async def run(self):
        await self.switch("screen", True)
        await self.switch("gomic", True)
        await asyncio.start_server(self.pi, "127.0.0.1", 8015)
        await asyncio.start_unix_server(self.orders, "/pi/room.sock", limit=1 << 20)
        with open("/pi/server.log", "wb") as log:
            server = await asyncio.create_subprocess_exec("/usr/bin/python3", "-I", "/lab/tools/live/server.py", "--name", "My-Pi.local",
                                                          "--pi", "127.0.0.1:8016", "--pi", "127.0.0.1:8015", stderr=log)
            sys.exit(await server.wait())


asyncio.run(Room().run())
