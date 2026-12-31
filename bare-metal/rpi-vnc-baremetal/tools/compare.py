"""compare.py [--turned=90] SHOWN.png [SENT.png [N]]: how many pixels of the Pi's screen differ from SENT.png, or without it from what the VNC
server's screen has right now. If the sizes differ, that one is made to fit as the Pi does it: it keeps its shape, in the middle of
black. Ends with 0 if none does. N: up to N of 255 do not count (two programs that scale round differently).
--turned: the picture on the Pi's screen was turned to the right by so many degrees.
A mouse pointer on the server's screen counts as a difference: the server draws it only into what it sends."""
import sys
from PIL import Image, ImageChops, ImageGrab

turned = int(sys.argv.pop(1).split("=")[1]) if sys.argv[1].startswith("--turned=") else 0
shown = Image.open(sys.argv[1]).convert("RGB").rotate(turned, expand=True)      # PIL turns to the left
there = (Image.open(sys.argv[2]) if sys.argv[2:] else ImageGrab.grab(xdisplay=":0")).convert("RGB")
if there.size != shown.size:
    (sw, sh), (w, h) = there.size, shown.size
    size = (w, sh * w // sw) if sw * h > sh * w else (sw * h // sh, h)              # as scale_init() in src/core/scale.c
    fitted = Image.new("RGB", shown.size)
    fitted.paste(there.resize(size, Image.BILINEAR), ((w - size[0]) // 2, (h - size[1]) // 2))
    there = fitted
    print(f"sizes differ; compared with the server's screen as {size[0]}x{size[1]}")
red, green, blue = ImageChops.difference(there, shown).split()
diff = ImageChops.lighter(ImageChops.lighter(red, green), blue)      # the largest difference of the three, never rounded away
allowed = int(sys.argv[3]) if sys.argv[3:] else 0
wrong = sum(diff.histogram()[allowed + 1:])
total = shown.width * shown.height
print(f"{wrong} of {total} pixels differ" + (f" by more than {allowed} of 255" if allowed else "") + (f", the most by {diff.getextrema()[1]} of 255, in the area {diff.getbbox()}" if wrong else ""))
sys.exit(wrong > 0)
