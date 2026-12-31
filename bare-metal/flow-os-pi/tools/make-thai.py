#!/usr/bin/env python3
# Writes the Thai and English letters for the texts over the picture: their outlines, and where everything stands. In the tool box:
#   tools/make-thai.py /opt/plex src/core/thai-font.c
# The folder has two fonts of IBM Plex (OFL): Sans Thai Looped, and Sans for the characters that the first one has not.
#
# A Thai font is full of rules: a tone mark moves up over a vowel, becomes narrow beside the tall stem of ป, ญ loses its foot over a vowel,
# and the next letter keeps clear of all that. HarfBuzz follows them here, once, for every consonant with every sign and for every pair of
# letters. What comes out is folded into small tables, and whatever does not fold exactly stops this script.
import ctypes
import hashlib
import os
import sys
import unicodedata

import freetype
import numpy as np

MAIN, MORE = 'IBMPlexSansThaiLooped-SemiBold.ttf', 'IBMPlexSans-SemiBold.ttf'
CONSONANTS = [chr(c) for c in range(0x0e01, 0x0e2f)]
ABOVE = [''] + list('ัิีึื็ํ่้๊๋์๎')                               # the number of a sign is its place in the list. Vowels first
FIRST_TONE = 8
BELOW = [''] + list('ฺุู')
CIRCLE, UNKNOWN = '\u25cc', '\ufffd'                             # carries a sign that has no letter; stands for what is not here

# What there is: English and all letters of Europe and Vietnam, Greek, Russian, Thai, and signs. From the first font that has it
WANTED = [*range(0x20, 0x7f), *range(0xa0, 0x180), 0x1a0, 0x1a1, 0x1af, 0x1b0, *range(0x218, 0x21c), *range(0x386, 0x3ca), 0x401,
          *range(0x410, 0x450), 0x451, *range(0x0e01, 0x0e5c), *range(0x1ea0, 0x1efa), *range(0x2010, 0x2016), *range(0x2018, 0x201f),
          0x2020, 0x2022, 0x2026, 0x2030, 0x2039, 0x203a, *range(0x2070, 0x208a), 0x20a9, 0x20ab, 0x20ac, 0x20b9, 0x20bf, 0x2116, 0x2122,
          0x2153, 0x2154, 0x2190, 0x2191, 0x2192, 0x2193, 0x2206, 0x2212, 0x221a, 0x221e, 0x2248, 0x2260, 0x2264, 0x2265, 0x25cc, 0x2713]


# ---- HarfBuzz, without a Python package: the library is there because Pillow needs it

class HarfBuzz:
    def __init__(self, path):
        hb = self.hb = ctypes.CDLL('libharfbuzz.so.0')
        for name in ('hb_blob_create_from_file', 'hb_face_create', 'hb_font_create', 'hb_buffer_create', 'hb_buffer_get_glyph_infos',
                     'hb_buffer_get_glyph_positions', 'hb_language_from_string'):
            getattr(hb, name).restype = ctypes.c_void_p
        pointer, number = ctypes.c_void_p, ctypes.c_int
        blob = hb.hb_blob_create_from_file(path.encode())
        face = hb.hb_face_create(pointer(blob), 0)
        self.font = pointer(hb.hb_font_create(pointer(face)))       # lengths stay in the units of the font
        self.buffer = pointer(hb.hb_buffer_create())
        self.thai = pointer(hb.hb_language_from_string(b'th', -1))
        self.no_liga = (ctypes.c_uint32 * 4)(int.from_bytes(b'liga', 'big'), 0, 0, 0xffffffff)      # no "fi" in one piece
        hb.hb_buffer_add_utf32.argtypes = [pointer, ctypes.c_char_p, number, ctypes.c_uint, number]
        self.upem = hb.hb_face_get_upem(pointer(face))

    def shape(self, text):
        """For each glyph: its number, the character it comes from, where it stands, and how far the next one is."""
        hb, b = self.hb, self.buffer
        hb.hb_buffer_reset(b)
        hb.hb_buffer_add_utf32(b, text.encode('utf-32-le'), len(text), 0, len(text))
        hb.hb_buffer_set_direction(b, 4)                       # left to right
        hb.hb_buffer_set_script(b, int.from_bytes(b'Thai', 'big'))
        hb.hb_buffer_set_language(b, self.thai)
        hb.hb_buffer_set_cluster_level(b, 1)                   # say of each sign where it comes from, not only of each letter
        hb.hb_shape(self.font, b, self.no_liga, 1)
        n = ctypes.c_uint()
        info = ctypes.cast(hb.hb_buffer_get_glyph_infos(b, ctypes.byref(n)), ctypes.POINTER(ctypes.c_uint32))
        info = np.ctypeslib.as_array(info, (n.value, 5))
        place = np.ctypeslib.as_array(ctypes.cast(hb.hb_buffer_get_glyph_positions(b, None), ctypes.POINTER(ctypes.c_int32)), (n.value, 5))
        ends = np.cumsum(place[:, 0])
        return np.stack([info[:, 0].astype(int), info[:, 2].astype(int), ends - place[:, 0] + place[:, 2], place[:, 3], place[:, 0]], 1)


# ---- FreeType: which characters there are, and their outlines

class Font:
    def __init__(self, path):
        self.face = freetype.Face(path)
        self.codes = {code: glyph for code, glyph in self.face.get_chars() if glyph}

    def outline(self, glyph):
        """The contours, each a list of (x, y, on the line or only pulling at it). Each begins on the line."""
        self.face.load_glyph(glyph, freetype.FT_LOAD_NO_SCALE | freetype.FT_LOAD_NO_HINTING)
        o, start, out = self.face.glyph.outline, 0, []
        for end in o.contours:
            points = [(x, y, tag & 1) for (x, y), tag in zip(o.points[start:end + 1], o.tags[start:end + 1])]
            if any(tag & 2 for tag in o.tags[start:end + 1]):
                sys.exit(f'glyph {glyph} has cubic curves: thai.c only knows those of TrueType')
            first = next((i for i, p in enumerate(points) if p[2]), None)
            if first is None:
                sys.exit(f'glyph {glyph} has a contour without a point on the line')
            out.append(points[first:] + points[:first])
            start = end + 1
        return out

    def wide(self, glyph):
        self.face.load_glyph(glyph, freetype.FT_LOAD_NO_SCALE | freetype.FT_LOAD_NO_HINTING)
        return self.face.glyph.advance.x


# ---- the tables

class Tables:
    def __init__(self, folder):
        self.hb = HarfBuzz(os.path.join(folder, MAIN))
        self.main, self.more = Font(os.path.join(folder, MAIN)), Font(os.path.join(folder, MORE))
        self.shapes, self.known = [[]], {}                     # each of contours that are moved; shape 0 is empty
        self.contours = {}                                     # each begins at 0, 0. Many letters have some in common: é is an e, and more
        self.signs()
        self.letters()
        self.gaps()

    def shape(self, font, glyph):
        """The number of a glyph among our shapes."""
        if (font, glyph) not in self.known:
            parts = []
            for contour in font.outline(glyph):
                x0, y0, _ = contour[0]
                same = tuple((x - x0, y - y0, on) for x, y, on in contour)
                parts.append((self.contours.setdefault(same, len(self.contours)), x0, y0))
            self.known[font, glyph] = len(self.shapes) if parts else 0
            if parts:
                self.shapes.append(parts)
        return self.known[font, glyph]

    def box(self, shape):
        """Left, bottom, right and top of a shape: exact, as each of our contours has points at its ends."""
        contours = list(self.contours)
        points = [(x + x0, y + y0) for k, x0, y0 in self.shapes[shape] for x, y, _ in contours[k]]
        return tuple(f(p[i] for p in points) for i, f in ((0, min), (1, min), (0, max), (1, max))) if points else (0, 0, 0, 0)

    def signs(self):
        """What stands over and under each consonant, and where."""
        place, form = {}, {}
        for c in CONSONANTS:
            for b in range(len(BELOW)):
                for i in range(len(ABOVE)):
                    for j in range(len(ABOVE) if i else 1):
                        glyphs = self.hb.shape(c + BELOW[b] + ABOVE[i] + ABOVE[j])
                        if glyphs[0, 2:4].any() or glyphs[1:, 4].any():
                            sys.exit(f'{c}{BELOW[b]}{ABOVE[i]}{ABOVE[j]}: signs move their letter')
                        place[c, b, i, j] = [(int(g[0]), int(g[2]), int(g[3])) for g in glyphs[1:]]
                        form.setdefault((c, b > 0, i > 0), set()).add(int(glyphs[0, 0]))
        # Above: the same as over ก, only moved; or as over ป, narrow, to keep clear of its stem
        self.kinds, self.above = [], {}
        for c in CONSONANTS:
            mine = {(i, j): place[c, 0, i, j] for i in range(1, len(ABOVE)) for j in range(len(ABOVE))}
            for kind, (_, his) in enumerate(self.kinds):
                x, y = (mine[1, 0][0][k] - his[1, 0][0][k] for k in (1, 2))
                if all([(g, px - x, py - y) for g, px, py in mine[q]] == his[q] for q in mine):
                    self.above[c] = kind, x, y
                    break
            else:
                self.above[c] = len(self.kinds), 0, 0
                self.kinds.append((c, mine))
        if [c for c, _ in self.kinds] != ['ก', 'ป']:
            sys.exit(f'more kinds of consonants than thai.c knows: {[c for c, _ in self.kinds]}')
        self.under = [place['ก', b, 0, 0][0] for b in range(1, len(BELOW))]
        self.below = {c: tuple(place[c, 1, 0, 0][0][k] - self.under[0][k] for k in (1, 2)) for c in CONSONANTS}
        for c in CONSONANTS:
            for b in range(1, len(BELOW)):
                g, x, y = place[c, b, 0, 0][0]
                if c != 'ฤ' and (g, x - self.below[c][0], y - self.below[c][1]) != self.under[b - 1]:
                    sys.exit(f'{c}{BELOW[b]} does not stand as under ก')
                # A sign below and one above do not care about each other. The font forgets one case, ฬ, which has a short form under a
                # sign, but not when there is one below as well: we always take the short one
                for i in range(1, len(ABOVE)):
                    for j in range(len(ABOVE)):
                        if c != 'ฬ' and place[c, b, i, j] != place[c, b, 0, 0] + place[c, 0, i, j]:
                            sys.exit(f'{c}{BELOW[b]}{ABOVE[i]}{ABOVE[j]}: the sign below changes what is above')
        self.below['ฤ'] = self.below['ถ']                      # it never has one, and the font has no place for it
        self.forms = {}
        for c in CONSONANTS:
            plain, over, under, both = (form[c, b, a] for b, a in ((False, False), (False, True), (True, False), (True, True)))
            if len(plain) + len(over) + len(under) != 3 or (both != under and c != 'ฬ') or (over != plain and under != plain):
                sys.exit(f'{c} has more forms than thai.c knows')
            self.forms[c] = [self.shape(self.main, min(f)) for f in (plain, over, under)]

    def letters(self):
        """Everything that has a place of its own in the line."""
        signs = set(map(ord, ''.join(ABOVE + BELOW))) | {0x0e33}
        self.letter, self.source = {}, {}
        for code in WANTED:
            font = self.main if code in self.main.codes else self.more
            if code in signs or code == 0xad or code not in font.codes:
                continue
            self.source[chr(code)] = font
            self.letter[chr(code)] = self.shape(font, font.codes[code]), font.wide(font.codes[code])
        self.letter[UNKNOWN] = self.shape(self.main, 0), self.main.wide(0)
        self.source[UNKNOWN] = self.main

    def places(self, c):
        """Kind, forms and shifts of a letter: how signs stand over it. Kind 2: it carries none."""
        shape, wide = self.letter[c]
        if c in self.above:
            return self.above[c][0], self.forms[c], self.above[c][1:], self.below[c]
        if not (unicodedata.category(c)[0] in 'LN' and not 0x0e00 <= ord(c) < 0x0e80 or c == CIRCLE):
            return 2, [shape] * 3, (0, 0), (0, 0)
        # Over other letters they stand at the right edge, as over ก, and clear of its top and bottom. The font has no rule for that
        ko, own = self.box(self.letter['ก'][0]), self.box(shape)
        x = own[2] - ko[2] if c != CIRCLE else (own[2] + own[0] - ko[2] - ko[0]) // 2
        return 0, [shape] * 3, (x, max(own[3] - ko[3], 0)), (x, min(own[1] - ko[1], 0))

    def gaps(self):
        """How much closer or further apart two letters stand than their widths say, whatever is over them. Most pairs: 0."""
        singles = [c for c, font in self.source.items() if font is self.main and c != UNKNOWN]
        wide = np.array([self.letter[c][1] for c in singles])
        # thai.c puts a tone mark over a vowel sign in whatever order they come, so it never asks for a vowel over a tone
        pairs = [(i, j) for i in range(len(ABOVE)) for j in range(len(ABOVE) if i else 1) if i < FIRST_TONE or not 0 < j < FIRST_TONE]
        contexts = [(c, 0, 0) for c in singles if c not in self.above] + [(c, i, j) for c in CONSONANTS for i, j in pairs]
        after, before = [], []
        for c, i, j in contexts:                               # c s1 c s2 c s3 ... c: with every single letter at once
            left = c + ABOVE[i] + ABOVE[j]
            glyphs = self.hb.shape(''.join(left + s for s in singles) + left)
            _, first = np.unique(glyphs[:, 1], return_index=True)
            n = len(left) + 1
            at = np.full(n * len(singles) + len(left), 1 << 40)
            at[glyphs[first, 1]] = glyphs[first, 2]            # where the letter of each character stands
            after.append(at[n - 1::n] - at[::n][:-1] - self.letter[c][1])
            before.append(at[::n][1:] - at[n - 1::n] - wide)
        after, before = np.array(after), np.array(before)
        if max(abs(after).max(), abs(before).max()) > 999:
            sys.exit('a gap between two letters that cannot be true')
        # Letters with the same gaps to all others are one class
        classes = []
        for table in (after, before):
            _, first, number = np.unique(table, axis=0, return_index=True, return_inverse=True)
            classes.append(([contexts[k] for k in first], dict(zip(contexts, number.ravel().tolist()))))
        (lefts, self.after), (rights, self.before) = classes
        self.gap = [[self.measure(a, b) for b in rights] for a in lefts]
        # Which signs do the same to all consonants
        self.groups = []
        for number in (self.after, self.before):
            same = {}
            for i, j in pairs:
                same.setdefault(tuple(number[c, i, j] for c in CONSONANTS), []).append((i, j))
            self.groups.append((list(same), {q: k for k, group in enumerate(same.values()) for q in group}))
        none = self.gap.index([0] * len(rights)), [list(row) for row in zip(*self.gap)].index([0] * len(lefts))
        for c, font in self.source.items():                    # é of the second font is an e with something on it
            if c not in singles:
                plain = unicodedata.normalize('NFD', c)[0], 0, 0
                self.after[c, 0, 0], self.before[c, 0, 0] = (n.get(plain, o) for n, o in zip((self.after, self.before), none))
        # Does it hold for any two, both with signs? A sample
        some = np.random.default_rng(1).integers(0, len(contexts), (30000, 2))
        for a, b in ((contexts[p], contexts[q]) for p, q in some):
            if self.measure(a, b) != self.gap[self.after[a]][self.before[b]]:
                sys.exit(f'the gap between {a} and {b} is another one than that of their classes')

    def measure(self, a, b):
        left, right = (c + ABOVE[i] + ABOVE[j] for c, i, j in (a, b))
        glyphs = self.hb.shape(left + right)
        return int(glyphs[glyphs[:, 1] == len(left)][0, 2]) - self.letter[a[0]][1]


# ---- as C

HEAD = """\
Thai and English letters for the texts over the picture. Made by tools/make-thai.py: do not edit. thai-font.h says what is what.

From IBM Plex Sans Thai Looped SemiBold and IBM Plex Sans SemiBold, https://github.com/IBM/plex, SHA-256
%s
What was changed: only the characters that we need, no hinting, and the rules for the places of the signs worked out as tables. This
file is not under the licence of the rest of the project, but under that of the fonts:

%s"""


def rows(items, end='', width=138):
    """Joins short pieces to lines."""
    out, line = [], '   '
    for item in items:
        if len(line) + len(item) + 1 > width:
            out.append(line)
            line = '   '
        line += ' ' + item
    return out + [line + end]


def write(t, folder, target):
    sums = []
    for name in (MAIN, MORE):
        with open(os.path.join(folder, name), 'rb') as f:
            sums.append(f'{name} {hashlib.sha256(f.read()).hexdigest()}')
    with open(os.path.join(folder, 'LICENSE.txt'), encoding='utf-8') as f:
        licence = f.read()
    if 'SIL OPEN FONT LICENSE Version 1.1' not in licence:
        sys.exit('another licence than the one that this script knows')
    out = [f'// {line}'.rstrip() for line in (HEAD % ('\n'.join(sums), licence)).splitlines()] + ['#include "thai-font.h"', '']

    # The signs over and under, with their shapes, before the outlines get written
    above = [[[[(t.shape(t.main, g), x, y) for g, x, y in signs.get((i, j), [])] for j in range(len(ABOVE))] for i in range(len(ABOVE))]
             for _, signs in t.kinds]
    below = [(t.shape(t.main, g), x, y) for g, x, y in t.under]

    letters = sorted(t.letter)
    first = letters.index('ก')
    if letters[first:first + len(CONSONANTS)] != CONSONANTS:
        sys.exit('the consonants do not stand in a row')

    out += ['const int16_t thai_points[][2] = {']
    starts, n = [], 0
    for contour in t.contours:
        starts.append(n)
        n += len(contour)
        out += rows([f'{{{2 * x + 1 - on},{y}}},' for x, y, on in contour])
    if n > 65535:
        sys.exit('too many points')
    out += ['};', '', f'const uint16_t thai_contours[{len(starts) + 1}] = {{'] + rows([f'{s},' for s in starts + [n]]) + ['};', '']
    starts, parts = [], []
    for shape in t.shapes:
        starts.append(len(parts))
        parts += [f'{{{",".join(map(str, part))}}},' for part in shape]
    out += ['const struct thai_part thai_parts[] = {'] + rows(parts) + ['};']
    boxes = [t.box(k) for k in range(len(t.shapes))]
    out += [f'const uint16_t thai_shapes[{len(starts) + 1}] = {{'] + rows([f'{s},' for s in starts + [len(parts)]]) + ['};']
    out += [f'const int thai_widest = {max(b[2] - b[0] for b in boxes)}, thai_highest = {max(b[3] - b[1] for b in boxes)};', '']

    out += [f'const struct thai_letter thai_letters[{len(letters)}] = {{']
    items = []
    for c in letters:
        kind, forms, over, under = t.places(c)
        forms, places = '{' + ','.join(map(str, forms)) + '}', ','.join(map(str, (*over, *under)))
        items.append(f'{{0x{ord(c):x},{t.letter[c][1]},{forms},{t.after[c, 0, 0]},{t.before[c, 0, 0]},{kind},{places}}},')
    out += rows(items) + ['};']
    out += [f'const int thai_count = {len(letters)}, thai_consonants = {first}, thai_unknown = {letters.index(UNKNOWN)},'
            f' thai_circle = {letters.index(CIRCLE)}, thai_aa = {letters.index("า")};', '']

    def sign(s):
        return '{' + ','.join(map(str, s)) + '}'

    def signs(two):
        return '{' + ','.join(map(sign, two or [(0, 0, 0)])) + '}'
    out += [f'const struct thai_sign thai_above[2][{len(ABOVE)}][{len(ABOVE)}][2] = {{']
    for kind in above:
        out += ['  {']
        for row in kind:
            out += rows(['{'] + [f'{signs(two)},' for two in row] + ['},'])
        out += ['  },']
    out += ['};', 'const struct thai_sign thai_below[] = { {0,0,0}, ' + ', '.join(map(sign, below)) + ' };', '']

    for name, (kinds, group) in zip(('after', 'before'), t.groups):
        size = len(ABOVE)
        out += [f'const uint8_t thai_{name}_signs[{size}][{size}] = {{',
                *[f'    {{ {", ".join(str(group.get((i, j), 0)) for j in range(size))} }},' for i in range(size)], '};']
        out += [f'const uint8_t thai_{name}[{len(CONSONANTS)}][{len(kinds)}] = {{']
        out += rows(['{' + ','.join(str(k[c]) for k in kinds) + '},' for c in range(len(CONSONANTS))]) + ['};', '']
    starts, items = [], []
    for row in t.gap:
        starts.append(len(items))
        items += [f'{{{k},{gap}}},' for k, gap in enumerate(row) if gap]
    out += [f'const uint16_t thai_gap_rows[{len(starts) + 1}] = {{'] + rows([f'{s},' for s in starts + [len(items)]]) + ['};']
    out += ['const int16_t thai_gaps[][2] = {'] + rows(items) + ['};']
    with open(target, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')
    print(f'{len(letters)} letters; {len(t.shapes)} shapes of {len(parts)} parts; {len(t.contours)} contours of {n} points; '
          f'{len(t.gap)} x {len(t.gap[0])} classes with {len(items)} gaps')


if __name__ == '__main__':
    write(Tables(sys.argv[1]), sys.argv[1], sys.argv[2])
