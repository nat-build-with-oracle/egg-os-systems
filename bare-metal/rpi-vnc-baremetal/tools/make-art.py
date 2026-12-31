#!/usr/bin/env python3
# A picture for paint_picture() in src/core/paint.c: make-art.py FROM.jpg TO.art
import sys
import zlib

from PIL import Image

image = Image.open(sys.argv[1]).convert('RGB')
w, h = image.size
data = image.tobytes()
above = bytes(w * 3) + data[:-w * 3]
with open(sys.argv[2], 'wb') as f:
    f.write(b'ART1' + bytes((w >> 8, w & 255, h >> 8, h & 255)) + zlib.compress(bytes((a - b) & 255 for a, b in zip(data, above)), 9))
