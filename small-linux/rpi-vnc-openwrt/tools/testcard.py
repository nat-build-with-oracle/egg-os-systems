"""A picture that shows at a glance if anything is wrong: cut edges, wrong colours, wrong shape, an old picture (its number)."""
import sys
from PIL import Image, ImageDraw, ImageFont

number, size, file = sys.argv[1:]
w, h = map(int, size.split("x"))
img = Image.new("RGB", (w, h), (32, 40, 52))
d = ImageDraw.Draw(img)
font = lambda px: ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", px)
for x in range(0, w, 40): d.line((x, 0, x, h), fill=(52, 62, 78))
for y in range(0, h, 40): d.line((0, y, w, y), fill=(52, 62, 78))
colors = [("white", (255, 255, 255)), ("yellow", (255, 255, 0)), ("cyan", (0, 255, 255)), ("green", (0, 255, 0)),
          ("magenta", (255, 0, 255)), ("red", (255, 0, 0)), ("blue", (0, 0, 255)), ("black", (0, 0, 0))]
bar = (w - 160) // len(colors)
for i, (name, c) in enumerate(colors):
    d.rectangle((80 + i * bar, h // 9, 79 + (i + 1) * bar, h // 3), fill=c)
    d.text((80 + i * bar + bar // 2, h // 3 + 16), name, font=font(16), fill=(200, 210, 220), anchor="mm")
for x in range(w - 160):                                                    # 256 steps of grey, and of red, green, blue
    v = x * 255 // (w - 161)
    for k, c in enumerate([(v, v, v), (v, 0, 0), (0, v, 0), (0, 0, v)]):
        d.line((80 + x, h * 3 // 4 + k * 20, 80 + x, h * 3 // 4 + k * 20 + 19), fill=c)
d.text((w // 2, h * 9 // 20), "TEST PICTURE", font=font(h // 14), fill=(255, 255, 255), anchor="mm")
d.text((w // 2, h * 3 // 5), number, font=font(h // 6), fill=(255, 176, 0), anchor="mm")
r = min(w, h) // 12
d.ellipse((w - 80 - 2 * r, h * 11 // 20 - r, w - 80, h * 11 // 20 + r), outline=(255, 255, 255), width=3)     # round, if the shape is kept
d.rectangle((0, 0, w - 1, h - 1), outline=(255, 0, 0))                                                         # the outermost pixels
for x in (0, w - 24):
    for y in (0, h - 24): d.rectangle((x, y, x + 23, y + 23), fill=(255, 0, 0))
img.save(file)
