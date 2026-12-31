"""The VNC client against a real server, the Xvnc of TigerVNC: every pixel it shows must be the one on the screen of the X server.
It runs in the tool box of this project:
  docker run --rm --memory 2g --network none --user $(id -u):$(id -g) -v $PWD:/r:ro -v AN_EMPTY_DIRECTORY:/t \\
    $(cat .work/tools-tag) python3 -I /r/test/rfb-live.py /t
Everything the servers said stays in that directory. small.rfb is test/data/tigervnc.rfb."""
import os, random, subprocess, sys, time, tkinter, zlib
from PIL import Image, ImageChops, ImageDraw, ImageFont, ImageGrab

HERE, OUT = os.path.dirname(os.path.abspath(__file__)), sys.argv[1]
os.environ.update(DISPLAY=":0", HOME="/tmp")
os.makedirs("/tmp/.X11-unix", exist_ok=True)                   # an X server makes it only for root
failed = False


def check(good, what, got="", wanted=""):
    global failed
    print(f"ok {what}" if good else f"FAILED {what}: got {got}, wanted {wanted}", flush=True)
    failed |= not good


def build():
    core = [f"{HERE}/../src/core/{name}.c" for name in ("rfb", "zrle", "text", "auth")]
    strict = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-g", *strict, "-o", "/tmp/rfb", f"{HERE}/rfb.c", *core, "-lz"], check=True)


class Server:
    def __init__(self, size, *options):
        self.log = open("/tmp/server.log", "a")
        about = ["-geometry", size, "-depth", "24", "-rfbport", "5900", "-AlwaysShared", "-desktop", "The cat\u2019s screen"]
        self.process = subprocess.Popen(["Xtigervnc", ":0", *about, *options], stdout=self.log, stderr=self.log)
        while subprocess.run(["xset", "q"], capture_output=True).returncode:
            time.sleep(0.05)

    def stop(self):
        self.process.terminate()
        self.process.wait()


def screen():                                                  # what is on it, without the pointer
    return ImageGrab.grab(xdisplay=":0").convert("RGB")


class Viewer:
    def __init__(self, name, password=""):
        self.process = subprocess.Popen(["/tmp/rfb", "live", "127.0.0.1", "5900", "", password, f"{OUT}/{name}.rfb"],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.hello = self.process.stdout.readline().strip()

    def tell(self, order):
        self.process.stdin.write(order + "\n")
        self.process.stdin.flush()

    def picture(self):
        self.tell("picture /tmp/shown.ppm")
        line = self.process.stdout.readline()
        if not line.startswith("picture"):
            sys.exit(f"the viewer has gone: {line} {self.process.stdout.read()}")
        return Image.open("/tmp/shown.ppm").convert("RGB")

    def wait(self, good):                                      # until good(where the two pictures differ), or 10 s
        end = time.time() + 10
        while True:
            there, shown = screen(), self.picture()
            where = ImageChops.difference(shown, there).getbbox() if shown.size == there.size else "size"
            if good(where) or time.time() > end:
                return there, where
            time.sleep(0.02)

    def shows(self, what):
        there, where = self.wait(lambda where: not where)
        check(not where, f"{what}: every pixel of {there.width}x{there.height}", f"another {where}", "the same")
        return there

    def end(self):
        self.tell("end")
        last = self.process.stdout.read().strip()
        check(last == "over:", "the viewer has nothing to complain about", last, "over:")


# ---- what there is to see

dice = random.Random(1)
font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 13)
LETTERS = "The quick brown fox jumps 0123456789 (over) {the} lazy dog; "


def noise(w, h):
    return Image.frombytes("RGB", (w, h), dice.randbytes(w * h * 3))


def photo(w, h):                                               # soft shapes with a little grain, like a frame of a film
    soft = Image.frombytes("RGB", (w // 40 + 2, h // 40 + 2), dice.randbytes((w // 40 + 2) * (h // 40 + 2) * 3))
    return ImageChops.add(soft.resize((w, h), Image.BICUBIC), noise(w, h).point(lambda v: v >> 5))


def words(w, h, smooth):
    img = Image.new("RGB", (w, h), "white")
    d = ImageDraw.Draw(img)
    d.fontmode = "L" if smooth else "1"
    for y in range(0, h, 18):
        line = "".join(dice.choice(LETTERS) for _ in range(w // 8))
        colour = dice.choice(["black", "black", "navy", "darkred"]) if smooth else "black"
        d.text((dice.randrange(8), y), line, font=font, fill=colour)
    return img


def colours(w, h, n):                                          # n different ones, and not a line of two equal pixels
    palette = [dice.randrange(1 << 24).to_bytes(3, "big") for _ in range(n)]
    return Image.frombytes("RGB", (w, h), b"".join(palette[i] for i in dice.choices(range(n), k=w * h)))


def stripes(w, h, n):                                          # long runs of many colours
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    for i in range(0, w * h, 37):
        d.rectangle((i % w, i // w, i % w + 36, i // w), fill=(i // 37 % n, 7 * (i // 37 % n) % 256, 90))
    return img


class Desktop:                                                 # one window without a frame for each picture
    def __init__(self):
        self.root = tkinter.Tk()
        self.root.withdraw()
        self.windows = []

    def show(self, img, x=0, y=0):
        w = tkinter.Toplevel(self.root)
        w.overrideredirect(True)
        w.geometry(f"{img.width}x{img.height}+{x}+{y}")
        w.photo = tkinter.PhotoImage(data=b"P6 %d %d 255\n" % img.size + img.tobytes(), format="ppm", master=w)
        tkinter.Label(w, image=w.photo, borderwidth=0, highlightthickness=0).pack()
        self.windows.append(w)
        self.root.update()

    def move(self, x, y):                                      # the latest one
        self.windows[-1].geometry(f"+{x}+{y}")
        self.root.update()

    def close(self):
        self.windows.pop().destroy()


# ---- the tests

def pictures(viewer, desktop):
    for what, img in (("noise", noise(1920, 1080)), ("a photo", photo(1920, 1080)), ("smooth text", words(1920, 1080, True)),
                      ("plain text", words(1920, 1080, False)), ("one colour", Image.new("RGB", (1920, 1080), "#123456")),
                      ("runs of 100 colours", stripes(1920, 1080, 100))):
        desktop.show(img)
        viewer.shows(what)
    for n in range(2, 19):                                     # each palette in a place of its own: the server sees it alone
        desktop.show(colours(201, 101, n), 1 + 205 * (n % 9), 301 + 105 * (n // 9))
        viewer.shows(f"{n} colours")
    desktop.show(words(500, 300, True), 100, 100)
    for x, y in ((130, 100), (90, 100), (97, 140), (333, 77), (1300, 700)):
        desktop.move(x, y)
        viewer.shows(f"a window that has moved to {x},{y}")
    end = time.time() + 5                                      # a film: how it ends is what counts
    while time.time() < end:
        desktop.close()
        desktop.show(photo(640, 360), 600, 300)
    viewer.shows("after a film")
    for size in ("800x600", "1280x720", "640x480", "1920x1200"):
        subprocess.run(["xrandr", "-s", size], check=True)
        there = viewer.shows(f"the screen has a new size, {size}")
        check(there.size == tuple(map(int, size.split("x"))), f"it is {size}", there.size, size)
    while desktop.windows:
        desktop.close()


def hands(viewer, desktop):                                    # keys and the mouse, as a program over there sees them
    seen = []
    pad = tkinter.Toplevel(desktop.root, cursor="crosshair", background="white")
    pad.overrideredirect(True)
    pad.geometry("300x200+50+60")
    pad.bind("<Key>", lambda e: seen.append(e.keysym))
    pad.bind("<Button>", lambda e: seen.append((e.num, e.x_root, e.y_root)))
    desktop.root.update()
    pad.focus_force()
    for order in ("mouse 111 122 0", "mouse 111 122 1", "mouse 111 122 0", "mouse 70 80 4", "mouse 70 80 0", "mouse 200 160 0",
                  "key 61 1", "key 61 0", "key ff0d 1", "key ff0d 0", "key 1000e01 1", "key 1000e01 0"):
        viewer.tell(order)
    end = time.time() + 5
    while len(seen) < 5 and time.time() < end:
        desktop.root.update()
        time.sleep(0.02)
    wanted = [(1, 111, 122), "a", "Return", "U0E01", (3, 70, 80)]
    check(sorted(seen, key=str) == sorted(wanted, key=str), "keys and the mouse", seen, wanted)
    near = lambda a: a and a != "size" and 170 < a[0] <= 200 < a[2] < 230 and 130 < a[1] <= 160 < a[3] < 190
    where = viewer.wait(near)[1]
    check(near(where), "the server draws its pointer into the picture", where, "a small difference around 200,160")


def large():
    server = Server("1920x1080", "-SecurityTypes", "None")
    viewer = Viewer("large")
    check(viewer.hello == 'connected to "The cat\u2019s screen", 1920x1080', "no password", viewer.hello, "connected")
    viewer.shows("an empty screen")
    desktop = Desktop()
    pictures(viewer, desktop)
    hands(viewer, desktop)
    viewer.end()
    desktop.root.destroy()
    server.stop()


def small():                                                   # for test/data: all kinds of rectangles in less than 100 KB
    server = Server("240x160", "-SecurityTypes", "VncAuth", "-PasswordFile", "/tmp/password")
    viewer = Viewer("small", "secret")
    check(viewer.hello == 'connected to "The cat\u2019s screen", 240x160', "with the password", viewer.hello, "connected")
    desktop = Desktop()
    viewer.shows("an empty screen")
    for img, x, y in ((words(240, 160, True), 0, 0), (words(120, 60, False), 10, 10), (noise(70, 20), 90, 5),
                      (colours(66, 30, 2), 5, 70), (colours(50, 30, 4), 80, 70), (colours(33, 30, 13), 140, 70),
                      (stripes(80, 50, 60), 100, 100)):
        desktop.show(img, x, y)
        viewer.shows(f"a picture of {img.width}x{img.height}")
    desktop.move(60, 90)
    viewer.shows("a window that has moved")
    subprocess.run(["xrandr", "--fb", "300x200"], check=True)
    desktop.show(words(90, 40, True), 205, 155)
    there = viewer.shows("a new size")
    print(f"for test/rfb.c: small.rfb ends with {there.width}x{there.height}, CRC-32 0x{zlib.crc32(there.tobytes()):08x}")
    viewer.end()
    desktop.root.destroy()
    for password, wanted in (("wrong", "over: refused: The server does not accept the password in vnc.txt. It says: Authentication failed"),
                             ("", "over: refused: The server wants a password; put it into vnc.txt")):
        got = Viewer("refused", password).hello
        check(got == wanted, f"the password \"{password}\"", got, wanted)
    server.stop()
    server = Server("640x480", "-SecurityTypes", "TLSVnc,X509None")
    got, wanted = Viewer("encrypted", "secret").hello, "over: The server insists on encryption, which this version cannot do"
    check(got == wanted, "only TLS", got, wanted)
    server.stop()


build()
with open("/tmp/password", "wb") as f:
    f.write(subprocess.run(["tigervncpasswd", "-f"], input=b"secret\n", capture_output=True, check=True).stdout)
for test in (small, large):                                    # each in a process of its own: Tk never lets go of a server
    if not os.fork():
        test()
        os._exit(failed)
    failed |= os.wait()[1] != 0
sys.exit(failed)
