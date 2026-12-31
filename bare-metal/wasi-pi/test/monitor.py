"""Reads a picture of the monitor back into text: every pixel of a letter has to be there, or it is a \\ufffd"""
import pathlib, re

FLOW = pathlib.Path(__file__).resolve().parents[2] / "flow-os-pi/src/core/letters-px.c"
INKS = {"usual": 0xe8ecf4, "errors": 0xffb469, "kernel": 0x7f8db0, "good": 0x7ee08a, "bad": 0xff7b72}      # src/monitor.cpp
W, H, LEFT, TOP, BAR, BACK, BAR_BACK = 14, 28, 24, 14, 36, 0x0b1020, 0x1a2747


def mix(under, colour, part): rb = (under & 0xff00ff) * (256 - part) + (colour & 0xff00ff) * part; g = (under & 0xff00) * (256 - part) + (colour & 0xff00) * part; return (rb >> 8 & 0xff00ff) | (g >> 8 & 0xff00)


def letters():                                          # {pixels of a cell: (letter, ink)}, on both backgrounds
    text = FLOW.read_text(); large = text[text.index("static const unsigned char large"):]; large = large[:large.index("\n};")]
    signs = [int(x, 16) for x in re.search(r"letters_signs\[\] = \{(.*?)\};", text, re.S)[1].replace("\n", " ").split(",") if "x" in x]
    names = [chr(c) for c in range(32, 127)] + [chr(c) for c in signs]
    cells = [[int(n) for n in re.findall(r"\d+", re.sub(r"//.*", "", c))] for c in re.split(r"\n    \{", large)[1:]]
    assert len(cells) == len(names) and all(len(c) == W * H for c in cells), (len(cells), len(names))
    out = {}
    for back in (BACK, BAR_BACK):
        for ink, colour in INKS.items():
            of = [mix(back, colour, p + (p >> 7)).to_bytes(3, "big") for p in range(256)]
            for name, c in zip(names, cells): out.setdefault(b"".join(of[p] for p in c), (name, ink))
    return out


known = None


def read(ppm):                                          # [(ink, line), ...] and the line at the bottom
    global known
    known = known or letters()
    head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", ppm); w, h = int(head[1]), int(head[2]); px = ppm[head.end():]
    def line(top, columns):
        text, inks = "", []
        for c in range(columns):
            x = LEFT + c * W; cell = b"".join(px[((top + y) * w + x) * 3:((top + y) * w + x + W) * 3] for y in range(H)); name, ink = known.get(cell, ("\ufffd", None))
            text += name
            if name != " ": inks.append(ink)
        return (max(set(inks), key=inks.count) if inks else None, text.rstrip())
    columns, rows = (w - 2 * LEFT) // W, (h - TOP - BAR - 6) // H
    return [line(TOP + r * H, columns) for r in range(rows)], line(h - BAR + (BAR - H) // 2, columns)
