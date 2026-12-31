"""looks.py: starts with the Pi, looks at its monitor ten times a second until the picture of the server is there, and says what was on it.
Whatever is neither black from edge to edge, nor the kitten, nor the desktop, nor that picture goes to /pi/other-N.png. Ends with 0 if
nothing did. A look may meet the moment in which one of these pictures takes the place of another: then each pixel is from one of them."""
import json, socket, sys, time
from PIL import Image, ImageChops

sent = Image.open("/pi/sent.png").convert("RGB").tobytes()
while True:                                                     # QEMU is just starting
    s = socket.socket(socket.AF_UNIX)
    try:
        s.connect("/pi/qmp.sock")
        break
    except (FileNotFoundError, ConnectionRefusedError):
        time.sleep(0.02)
start = time.monotonic()
f = s.makefile("rw")
f.readline()


def qmp(command, **arguments):
    f.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
    f.flush()
    while "return" not in (answer := json.loads(f.readline())):
        if "error" in answer:
            sys.exit(answer["error"]["desc"])


def what(i):
    w, h = i.size
    if i.tobytes() == sent: return "the picture of the server"
    if not any(high for _, high in i.getextrema()): return "black"
    if i.getpixel((5, 5)) == i.getpixel((w - 10, h - 20)) == (255, 255, 255): return "the kitten"
    if i.getpixel((98, 137)) == (255, 95, 87): return "the desktop"      # the red button of its window
    return "something else"


def differs(a, b):                                              # 0 where a pixel is the same
    red, green, blue = ImageChops.difference(a, b).split()
    return ImageChops.lighter(ImageChops.lighter(red, green), blue)


qmp("qmp_capabilities")
seen, odd, others, last = [], [], 0, None                       # odd: looks that may be half of the last and half of the next picture
while (not seen or seen[-1][0] != "the picture of the server") and time.monotonic() - start < 60:
    qmp("screendump", filename="look.ppm")
    now, image = time.monotonic() - start, Image.open("/pi/look.ppm").convert("RGB")
    name = what(image)
    if name == "something else":
        odd.append(image)
    else:
        for i in odd:
            if last and not ImageChops.darker(differs(i, last), differs(i, image)).getbbox(): continue
            others += 1
            i.save(f"/pi/other-{others}.png")
        odd, last = [], image
        if not seen or seen[-1][0] != name: seen.append([name, now, 0])
        seen[-1][2] += 1
    time.sleep(0.07)
print(f"{sum(n for _, _, n in seen)} looks at the monitor: " + ", ".join(f"{name} from {at:.1f} s on" for name, at, _ in seen)
      + (f"; {others + len(odd)} looks at something else" if others or odd else "; never anything else"))
sys.exit(bool(others or odd or not seen or seen[-1][0] != "the picture of the server"))
