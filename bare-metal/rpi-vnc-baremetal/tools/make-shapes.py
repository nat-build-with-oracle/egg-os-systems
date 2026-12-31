#!/usr/bin/env python3
# Writes shapes.c: the outlines of the letters and icons that src/core/paint.c fills, at whatever size the monitor needs.
#   uv run --with fonttools tools/make-shapes.py Inter-Regular.ttf Inter-SemiBold.ttf LICENSE.txt src/core/shapes.c
# The letters are Inter 4.1: https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip, folder extras/ttf.
# The icons are ours: SVG paths in a box of 100 x 100, y down. Overlapping parts add up; a part drawn the other way round is a hole.
import hashlib
import sys

from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.recordingPen import DecomposingRecordingPen, RecordingPen
from fontTools.svgLib.path import parse_path
from fontTools.ttLib import TTFont


def circle(x, y, r, hole=False):
    s = 0 if hole else 1
    return f'M{x - r},{y} A{r},{r} 0 1 {s} {x + r},{y} A{r},{r} 0 1 {s} {x - r},{y} Z '


def box(x, y, w, h, r, hole=False):
    if hole:
        return (f'M{x + r},{y} A{r},{r} 0 0 0 {x},{y + r} V{y + h - r} A{r},{r} 0 0 0 {x + r},{y + h} H{x + w - r} '
                f'A{r},{r} 0 0 0 {x + w},{y + h - r} V{y + r} A{r},{r} 0 0 0 {x + w - r},{y} Z ')
    return (f'M{x + r},{y} H{x + w - r} A{r},{r} 0 0 1 {x + w},{y + r} V{y + h - r} A{r},{r} 0 0 1 {x + w - r},{y + h} '
            f'H{x + r} A{r},{r} 0 0 1 {x},{y + h - r} V{y + r} A{r},{r} 0 0 1 {x + r},{y} Z ')


ICONS = {                                                      # in the order of enum icon in core.h
    'PLUG': box(28, 34, 44, 40, 6) + box(38, 74, 24, 8, 2) + box(46, 80, 8, 20, 2)
            + box(35, 8, 9, 24, 2) + box(56, 8, 9, 24, 2),
    'PIN': 'M50,6 C69,6 82,20 82,38 C82,60 50,94 50,94 C50,94 18,60 18,38 C18,20 31,6 50,6 Z ' + circle(50, 38, 13, True),
    'FIND': circle(42, 42, 32) + circle(42, 42, 23, True) + 'M62,69 L69,62 L92,85 C96,89 89,96 85,92 Z ',
    'SCREEN': box(8, 16, 84, 56, 7) + box(15, 23, 70, 42, 3, True) + box(42, 72, 16, 11, 0) + box(28, 82, 44, 7, 3),
    'CHECK': 'M20,52 L30,42 L43,55 L71,25 L81,35 L43,75 Z ',
    'CROSS': 'M26,18 L50,42 L74,18 L82,26 L58,50 L82,74 L74,82 L50,58 L26,82 L18,74 L42,50 L18,26 Z ',
}
WANTED = [*range(0x20, 0x7f), *range(0xa0, 0x180), *range(0x192, 0x193), *range(0x218, 0x21c), *range(0x384, 0x3cf), *range(0x400, 0x460),
          0x490, 0x491, *range(0x2010, 0x2016), *range(0x2018, 0x201f), 0x2020, 0x2022, 0x2026, 0x2032, 0x2039, 0x203a, 0x20ac, 0x2122,
          *range(0x2190, 0x2194), 0x2212, 0x221e, 0x2260, 0x2264, 0x2265]


class Outline:                                                 # numbers: each point is 2x + 1 (a control point) or 2x, then y
    def __init__(self, sx, sy, dy):
        self.sx, self.sy, self.dy, self.out = sx, sy, dy, []

    def point(self, p, control=False):
        return [round(p[0] * self.sx) * 2 + control, round(p[1] * self.sy + self.dy)]

    def take(self, recorded):
        part = []
        for what, points in recorded:
            if what == 'moveTo':
                part = self.point(points[0])
            elif what == 'lineTo':
                part += self.point(points[0])
            elif what == 'qCurveTo':
                *control, end = points
                if end is None:                                # TrueType: a part without any point on the line
                    end = ((control[-1][0] + control[0][0]) / 2, (control[-1][1] + control[0][1]) / 2)
                    part = self.point(end)
                for a, b in zip(control, control[1:]):
                    part += self.point(a, True) + self.point(((a[0] + b[0]) / 2, (a[1] + b[1]) / 2))
                part += self.point(control[-1], True) + self.point(end)
            elif what in ('closePath', 'endPath'):
                self.out += [len(part) // 2] + part
        return self.out


def main():
    regular, bold, licence, target = sys.argv[1:]
    numbers, shapes, tables, digests = [], [], [], []

    def add(outline, advance):
        shapes.append((len(numbers), advance))
        numbers.extend(outline + [0])
        return len(shapes) - 1

    for path in (regular, bold):
        with open(path, 'rb') as f:
            digests.append(hashlib.sha256(f.read()).hexdigest())
        font = TTFont(path)
        glyphs, cmap, scale = font.getGlyphSet(), font.getBestCmap(), 1000 / font['head'].unitsPerEm
        table, done = [], {}
        for c in WANTED:
            name = cmap.get(c)
            if not name:
                continue
            if 0x30 <= c <= 0x39 and name + '.tf' in glyphs:   # digits of one width: a clock does not dance
                name += '.tf'
            if name not in done:
                pen = DecomposingRecordingPen(glyphs)
                glyphs[name].draw(pen)
                done[name] = add(Outline(scale, -scale, 0).take(pen.value), round(glyphs[name].width * scale))
            table.append((c, done[name]))
        tables.append(table)
    icons = len(shapes)
    for path in ICONS.values():
        pen = RecordingPen()
        parse_path(path, Cu2QuPen(pen, 0.15, all_quadratic=True))
        add(Outline(10, 10, 0).take(pen.value), 1000)

    with open(licence, encoding='utf-8') as f:
        text = f.read()
    out = ['// Outlines of letters and icons for paint.c. Made by tools/make-shapes.py: do not edit.', '//',
           '// The letters are from Inter 4.1, regular and semibold, SHA-256 ' + digests[0], '// and ' + digests[1] + '.',
           '// What was changed: only the format, and some characters were left out. The letters are under the licence of the font:', '//']
    out += [f'// {line}'.rstrip() for line in text.splitlines()]
    out += ['', '#include "core.h"', '', '// Thousandths of the size. Each part of a shape: how many points, then x * 2 (+ 1: a control point) and y, down; 0: the end']
    out += ['const int16_t shape_points[] = {']
    line = '   '
    for n in numbers:
        if len(line) > 132:
            out.append(line)
            line = '   '
        line += f' {n},'
    out += [line, '};', '', '// Where a shape starts, and how far it is to the next letter', 'const struct shape shapes[] = {']
    rows = [f'{{{a},{b}}},' for a, b in shapes]
    out += ['    ' + ' '.join(rows[i:i + 9]) for i in range(0, len(rows), 9)] + ['};', f'const int shape_icons = {icons};', '']
    out += ['// Each character and the number of its shape, sorted by character: regular, semibold']
    out += [f'const int letter_count[2] = {{ {len(tables[0])}, {len(tables[1])} }};']
    out += [f'const uint16_t letters[2][{max(map(len, tables))}][2] = {{']
    for table in tables:
        rows = [f'{{0x{c:04x},{s}}},' for c, s in table]
        out += ['    {'] + ['        ' + ' '.join(rows[i:i + 9]) for i in range(0, len(rows), 9)] + ['    },']
    out += ['};']
    with open(target, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')
    print(len(shapes), 'shapes,', len(numbers) * 2 // 1024, 'KB; letters', [len(t) for t in tables])


main()
