#!/usr/bin/env python3
"""Two pictures of the Pi's screen: how much of them differs, and how bright they are. For ./prove.   compare.py A.png B.png"""
import json, sys
import numpy
from PIL import Image

a, b = (numpy.asarray(Image.open(f).convert("RGB")).astype(int) for f in sys.argv[1:3])
gold = lambda p: int(((p[..., 0] > 110) & (p[..., 0] - p[..., 2] > 16) & (p[..., 1] - p[..., 2] > 8)).sum())
differ = (abs(a - b).max(axis=2) > 24).mean() if a.shape == b.shape else 1
print(json.dumps({"differ": round(float(differ), 4), "bright": [round(float(p.mean()), 2) for p in (a, b)], "gold": [gold(a), gold(b)]}))
