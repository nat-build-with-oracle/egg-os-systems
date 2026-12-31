#!/usr/bin/env python3
# Writes the letters that lie over the picture, in two sizes, out of the font JetBrains Mono. In the tool box:
#   tools/make-letters.py /usr/share/fonts/truetype/jetbrains-mono src/core/letters-px.c        (Debian 13: fonts-jetbrains-mono)
#   tools/make-letters.py DIR --show PICTURE.png     only shows them
import hashlib
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ASCII = ''.join(map(chr, range(32, 127)))
BLOCKS = {**{chr(0x2580 + n): n / 8 for n in range(1, 9)}, '░': 0.25, '▒': 0.5, '▓': 0.75}      # filled from below; all of it in grey
SIGNS = ''.join(sorted('°±·×÷µ–—•…←↑→↓−≈≤≥⏎─│┌┐└┘├┤┬┴┼╭╮╯╰■□▲▶▼◀◆○●⚠⚡✓✗❯' + ''.join(BLOCKS)))
SIZES = [('small', 'JetBrainsMono-Medium.ttf', 9, 18), ('large', 'JetBrainsMono-Regular.ttf', 14, 28)]

HEAD = """\
The letters that lie over the picture. Made by tools/make-letters.py: do not edit.

From %s, SHA-256
%s
What was changed: outlines became pixels, and the blocks (U+2581 to U+2593) are drawn anew, as high as a cell. This file is not
under the licence of the rest of the project, but under that of the font:

%s

"""

LICENCE = """\
This Font Software is licensed under the SIL Open Font License, Version 1.1.
This license is copied below, and is also available with a FAQ at:
https://scripts.sil.org/OFL

-----------------------------------------------------------
SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007
-----------------------------------------------------------

PREAMBLE
The goals of the Open Font License (OFL) are to stimulate worldwide
development of collaborative font projects, to support the font creation
efforts of academic and linguistic communities, and to provide a free and
open framework in which fonts may be shared and improved in partnership
with others.

The OFL allows the licensed fonts to be used, studied, modified and
redistributed freely as long as they are not sold by themselves. The
fonts, including any derivative works, can be bundled, embedded,
redistributed and/or sold with any software provided that any reserved
names are not used by derivative works. The fonts and derivatives,
however, cannot be released under any other type of license. The
requirement for fonts to remain under this license does not apply
to any document created using the fonts or their derivatives.

DEFINITIONS
"Font Software" refers to the set of files released by the Copyright
Holder(s) under this license and clearly marked as such. This may
include source files, build scripts and documentation.

"Reserved Font Name" refers to any names specified as such after the
copyright statement(s).

"Original Version" refers to the collection of Font Software components as
distributed by the Copyright Holder(s).

"Modified Version" refers to any derivative made by adding to, deleting,
or substituting -- in part or in whole -- any of the components of the
Original Version, by changing formats or by porting the Font Software to a
new environment.

"Author" refers to any designer, engineer, programmer, technical
writer or other person who contributed to the Font Software.

PERMISSION & CONDITIONS
Permission is hereby granted, free of charge, to any person obtaining
a copy of the Font Software, to use, study, copy, merge, embed, modify,
redistribute, and sell modified and unmodified copies of the Font
Software, subject to the following conditions:

1) Neither the Font Software nor any of its individual components,
in Original or Modified Versions, may be sold by itself.

2) Original or Modified Versions of the Font Software may be bundled,
redistributed and/or sold with any software, provided that each copy
contains the above copyright notice and this license. These can be
included either as stand-alone text files, human-readable headers or
in the appropriate machine-readable metadata fields within text or
binary files as long as those fields can be easily viewed by the user.

3) No Modified Version of the Font Software may use the Reserved Font
Name(s) unless explicit written permission is granted by the corresponding
Copyright Holder. This restriction only applies to the primary font name as
presented to the users.

4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
Software shall not be used to promote, endorse or advertise any
Modified Version, except to acknowledge the contribution(s) of the
Copyright Holder(s) and the Author(s) or with their explicit written
permission.

5) The Font Software, modified or unmodified, in part or in whole,
must be distributed entirely under this license, and must not be
distributed under any other license. The requirement for fonts to
remain under this license does not apply to any document created
using the Font Software.

TERMINATION
This license becomes null and void if any of the above conditions are
not met.

DISCLAIMER
THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.
"""


def tables(path):
    with open(path, 'rb') as f:
        data = f.read()
    count = struct.unpack('>H', data[4:6])[0]
    entries = (struct.unpack('>4s3I', data[12 + 16 * i:28 + 16 * i]) for i in range(count))
    return data, {tag: data[at:at + size] for tag, _, at, size in entries}


def about(path):
    """The copyright line and the licence that the font names itself: Debian's file about the package says another one."""
    name = tables(path)[1][b'name']
    count, start = struct.unpack('>2H', name[2:6])
    words = {}
    for i in range(count):
        platform, _, _, number, size, at = struct.unpack('>6H', name[6 + 12 * i:18 + 12 * i])
        if platform == 3:
            words[number] = name[start + at:start + at + size].decode('utf-16-be')
    if 'SIL Open Font License, Version 1.1' not in words[13] or 'Reserved' in words[0]:
        sys.exit(f'{path}: another licence than the one that this script writes down: {words[0]} / {words[13]}')
    return words[0]


def has(path):
    """The characters that the font has a glyph for."""
    cmap = tables(path)[1][b'cmap']
    known = set()
    for i in range(struct.unpack('>H', cmap[2:4])[0]):
        at = struct.unpack('>I', cmap[8 + 8 * i:12 + 8 * i])[0]
        if struct.unpack('>H', cmap[at:at + 2])[0] != 12:
            continue
        for g in range(struct.unpack('>I', cmap[at + 12:at + 16])[0]):
            first, last, _ = struct.unpack('>3I', cmap[at + 16 + 12 * g:at + 28 + 12 * g])
            known.update(range(first, last + 1))
    return known


def glyphs(path, w, h):
    font = ImageFont.truetype(path, w / 0.6, layout_engine=ImageFont.Layout.BASIC)       # each letter is 0.6 of the size wide
    known = has(path) | set(map(ord, BLOCKS))
    top = min(font.getbbox(c, anchor='ls')[1] for c in ASCII)
    bottom = max(font.getbbox(c, anchor='ls')[3] for c in ASCII)
    if bottom - top > h:
        sys.exit(f'{path}: letters {bottom - top} pixels high do not fit into {h}')
    base = (h - bottom - top + 1) // 2
    out = []
    for c in ASCII + SIGNS:
        if ord(c) not in known:
            sys.exit(f'{path} has no {c} (U+{ord(c):04X})')
        cell = Image.new('L', (w, h))
        if c in '░▒▓':
            cell.paste(round(255 * BLOCKS[c]), (0, 0, w, h))
        elif c in BLOCKS:
            for y in range(h):
                cell.paste(round(255 * min(max(BLOCKS[c] * h - (h - 1 - y), 0), 1)), (0, y, w, y + 1))
        else:
            ImageDraw.Draw(cell).text((0, base), c, font=font, fill=255, anchor='ls')
        out.append(cell)
    return out


def show(sets, target):
    lines = ['The quick brown fox jumps over the lazy dog. 0123456789', 'flow> state {"level": 0.42, "peak_hz": 221.4} ~!@#$%^&*',
             'wlan0 flow-lab -48 dBm  10.0.3.15  mic: Samson Go Mic', '()[]{}<>/\\|_-+=:;,.?\'"` AVWMQgjpqy lI1 O0', SIGNS]
    order = ASCII + SIGNS
    picture = Image.new('RGB', (900, 420), (9, 14, 23))
    y = 10
    for cells in sets:
        for line in lines:
            for i, c in enumerate(line):
                cell = cells[order.index(c)]
                picture.paste((255, 235, 190), (10 + i * cell.width, y), cell)
            y += cells[0].height
        y += 20
    picture.resize((1800, 840), Image.NEAREST).save(target)


def main():
    folder, *rest = sys.argv[1:]
    sets = [glyphs(os.path.join(folder, name), w, h) for _, name, w, h in SIZES]
    if rest[0] == '--show':
        return show(sets, rest[1])
    names = sorted({name for _, name, _, _ in SIZES})
    sums = []
    for name in names:
        with open(os.path.join(folder, name), 'rb') as f:
            sums.append(f'{name} {hashlib.sha256(f.read()).hexdigest()}')
    head = HEAD % ('JetBrains Mono, from Debian\'s package fonts-jetbrains-mono', '\n'.join(sums), about(os.path.join(folder, names[0])))
    out = [f'// {line}'.rstrip() for line in (head + LICENCE).splitlines()]
    out += ['#include "letters.h"', '', '// Which characters come after the 95 of ASCII, in this order; 0 ends it']
    out += ['extern const uint16_t letters_signs[];', 'const uint16_t letters_signs[] = {']
    signs = [f'0x{ord(c):04x},' for c in SIGNS] + ['0']
    out += ['    ' + ' '.join(signs[i:i + 16]) for i in range(0, len(signs), 16)] + ['};']
    for (size, _, w, h), cells in zip(SIZES, sets):
        out += ['', f'static const unsigned char {size}[{len(cells)}][{w * h}] = {{']
        for c, cell in zip(ASCII + SIGNS, cells):
            out += [f'    {{   // {c if c != chr(92) else "backslash"}']
            px = cell.tobytes()
            out += ['        ' + ''.join(f'{v},' for v in px[y * w:y * w + w]) for y in range(h)]
            out += ['    },']
        out += ['};', f'const struct letters letters_{size} = {{ {w}, {h}, {size}[0] }};']
    with open(rest[0], 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')


main()
