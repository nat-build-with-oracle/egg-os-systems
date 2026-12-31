#!/usr/bin/env python3
# Writes cat.c: the kitten of Cat Lab as ink, for paint_cat() and paint_badge() in src/core/paint.c. Only how dark each pixel is.
#   uv run --with pillow==12.0.0 tools/make-cat.py src/art/catlab-ink.png src/core/cat.c
import sys
import zlib

from PIL import Image

image = Image.open(sys.argv[1]).convert('L')
head = image.crop((95, 0, image.width - 85, 620)).resize((56, 46), Image.LANCZOS)              # twice as large as on a small monitor
square = Image.new('L', (52, 52), 255)
square.paste(head, (-2, 4))
out = ['// The kitten of Cat Lab, in ink. Made by tools/make-cat.py from src/art/catlab-ink.png: do not edit.', '#include "core.h"', '']
for name, picture in ('cat', image.resize((452, 700), Image.LANCZOS)), ('cat_head', square):
    w, h = picture.size
    rows = b''.join(bytes((v, v, v)) for v in picture.tobytes())
    above = bytes(w * 3) + rows[:-w * 3]
    file = b'ART1' + bytes((w >> 8, w & 255, h >> 8, h & 255)) + zlib.compress(bytes((a - b) & 255 for a, b in zip(rows, above)), 9)
    out += [f'const size_t {name}_size = {len(file)};', f'const uint8_t {name}[] = {{']
    out += ['    ' + ' '.join(f'{b},' for b in file[i:i + 30]) for i in range(0, len(file), 30)] + ['};', '']
with open(sys.argv[2], 'w', encoding='utf-8') as f:
    f.write('\n'.join(out))
