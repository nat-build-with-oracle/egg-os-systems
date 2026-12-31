"""steady.py SECONDS [PICTURE.png]: looks at the Pi's screen again and again. Ends with 0 if the waiting message never went away, not even for
a moment. With PICTURE.png the screen may show exactly that one, too: the last picture of a server that is gone."""
import json, socket, sys, time
from PIL import Image

s = socket.socket(socket.AF_UNIX)
s.connect("/pi/qmp.sock")
f = s.makefile("rw")
f.readline()


def qmp(command, **arguments):
    f.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
    f.flush()
    while "return" not in (answer := json.loads(f.readline())):
        if "error" in answer:
            sys.exit(answer["error"]["desc"])


qmp("qmp_capabilities")
last = Image.open(sys.argv[2]).convert("RGB").tobytes() if sys.argv[2:] else None
looks, gone, end = 0, 0, time.time() + float(sys.argv[1])
while time.time() < end:
    qmp("screendump", filename="steady.ppm")
    looks += 1
    window = Image.open("/pi/steady.ppm")
    if window.tobytes() == last: continue
    button, title = window.getpixel((98, 137)), list(window.crop((100, 170, 590, 215)).getdata()).count((29, 29, 31))
    gone += button != (255, 95, 87) or title < 200             # the window's red button and the letters of its title, see desk.c
print(f"{looks} looks at the screen in {sys.argv[1]} s, {gone} of them without the message")
sys.exit(gone > 0)
