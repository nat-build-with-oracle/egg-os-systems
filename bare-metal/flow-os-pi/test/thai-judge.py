#!/usr/bin/env python3
# Is the Thai of src/core/thai.c the Thai of its font? HarfBuzz and FreeType, which browsers and phones use, draw the same texts, and
# every pixel is compared. In the tool box:
#   thai-judge.py /opt/plex                       every consonant with every sign below and one or two above; all pairs of letters
#   thai-judge.py /opt/plex --text FILE           and every line of a text
#   thai-judge.py /opt/plex --show PICTURE.png    of a few lines: ours, theirs, and ten times the difference
import argparse
import ctypes
import importlib.util
import os
import subprocess
import sys
import tempfile
import unicodedata

import freetype
import numpy as np

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('make_thai', os.path.join(HERE, '../tools/make-thai.py'))
make_thai = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make_thai)
ABOVE, BELOW, CONSONANTS = make_thai.ABOVE, make_thai.BELOW, make_thai.CONSONANTS


class Letter(ctypes.Structure):
    _fields_ = [('letter', ctypes.c_uint16), ('above', ctypes.c_uint8 * 2), ('below', ctypes.c_uint8), ('cut', ctypes.c_uint8),
                ('tone', ctypes.c_uint8), ('x', ctypes.c_int32)]


class Plate(ctypes.Structure):
    _fields_ = [(k, ctypes.c_int) for k in 'xywh'] + [('colour', ctypes.c_uint32 * 4), ('px', ctypes.c_void_p)]


class Ours:
    def __init__(self):
        with tempfile.TemporaryDirectory() as folder:
            sources = [os.path.join(HERE, '../src/core', name) for name in ('thai.c', 'thai-font.c', 'thai-words.c')]
            subprocess.run(['gcc', '-std=gnu11', '-O2', '-shared', '-fPIC', '-o', folder + '/thai.so', *sources], check=True)
            self.c = ctypes.CDLL(folder + '/thai.so')
        self.c.thai_work.restype = ctypes.c_size_t
        self.letters = (Letter * 10000)()

    def places(self, text):
        """Where each letter stands; the last number is where the text ends."""
        data = text.encode()
        n = self.c.thai_read(self.letters, len(self.letters), data, ctypes.c_size_t(len(data)))
        return [self.letters[i].x for i in range(n + 1)]

    def draw(self, text, size, w, h, x, y):
        """How much of each pixel a text covers that begins at x, y (pixels) in a picture of w * h, and how wide it is."""
        n = len(self.places(text)) - 1
        px = np.zeros((h, w), np.uint16)
        plate = Plate(0, 0, w, h, (0,) * 4, px.ctypes.data)
        work = np.empty(self.c.thai_work(size), np.uint8)
        self.c.thai_ink(ctypes.byref(plate), ctypes.c_void_p(work.ctypes.data), size, round(x * 256), round(y * 256), self.letters, 0, n)
        return (px >> 8 & 63) / 63, self.letters[n].x


class Theirs:
    FINE = 8                                                   # drawn so many times larger, then made small: FreeType's curves have corners
                                                               # that are up to 1/16 pixel off, and its places are on a grid of 1/64
    def __init__(self, folder):
        paths = [os.path.join(folder, name) for name in (make_thai.MAIN, make_thai.MORE)]
        self.hb, self.faces, self.size, self.ready = make_thai.HarfBuzz(paths[0]), [freetype.Face(p) for p in paths], 0, {}

    def glyph(self, number, fx, fy):
        """How much of each pixel it covers, 0 to 1, moved by fx and fy (right, down; parts of a pixel), and the place of its corner."""
        if (number, fx, fy) not in self.ready:
            n, face = self.FINE, self.faces[number < 0]
            face.load_glyph(abs(number), freetype.FT_LOAD_NO_HINTING | freetype.FT_LOAD_NO_BITMAP)
            slot = face.glyph
            freetype.FT_Outline_Translate(ctypes.byref(slot.outline._FT_Outline), fx, -fy)
            slot.render(freetype.FT_RENDER_MODE_NORMAL)
            b, left, top = slot.bitmap, slot.bitmap_left, -slot.bitmap_top
            x0, y0 = left // n, top // n
            large = np.zeros((-(-(top + b.rows) // n) * n - y0 * n, -(-(left + b.width) // n) * n - x0 * n), np.float32)
            if b.rows:
                px = np.array(b.buffer, np.uint8).reshape(b.rows, b.pitch)[:, :b.width]
                large[top - y0 * n:top - y0 * n + b.rows, left - x0 * n:left - x0 * n + b.width] = px / 255
            self.ready[number, fx, fy] = large.reshape(large.shape[0] // n, n, large.shape[1] // n, n).mean((1, 3)), x0, y0
        return self.ready[number, fx, fy]

    def shape(self, text):
        # The font forgets the short form of lo chula if there is a sign below as well as above. We do not
        if text[0] == 'ฬ' and len(text) > 2 and text[1] in BELOW:
            return np.vstack([self.hb.shape('ฬ' + text[2:]), self.hb.shape(text[:2])[1:]])
        # What the first font has not comes from the second (here: with a minus), and gets the gaps of its letter without the accent
        main, more = self.faces
        plain = [c if main.get_char_index(c) else unicodedata.normalize('NFD', c)[0] for c in text]
        glyphs = self.hb.shape(''.join(plain))
        for k, c in enumerate(text):
            if not main.get_char_index(c) and more.get_char_index(c):
                row = np.flatnonzero(glyphs[:, 1] == k)[0]
                more.load_glyph(more.get_char_index(c), freetype.FT_LOAD_NO_SCALE)
                main.load_glyph(int(glyphs[row, 0]), freetype.FT_LOAD_NO_SCALE)
                wider = more.glyph.advance.x - main.glyph.advance.x
                glyphs[row, 0] = -more.get_char_index(c)
                glyphs[row, 4] += wider
                glyphs[row + 1:, 2] += wider
        return glyphs

    def draw(self, text, size, w, h, x, y):
        if size != self.size:
            self.size, self.ready = size, {}
            for face in self.faces:
                face.set_char_size(size * 64 * self.FINE)
        out, grid = np.zeros((h, w)), 64 * self.FINE
        glyphs = self.shape(text)
        for number, _, gx, gy, _ in glyphs.tolist():
            px, py = round((x + gx * size / 1000) * grid), round((y - gy * size / 1000) * grid)
            cover, left, top = self.glyph(number, px % grid, py % grid)
            x0, y0 = px // grid + left, py // grid + top
            a, b = max(-x0, 0), max(-y0, 0)
            cover = cover[b:max(h - y0, 0), a:max(w - x0, 0)]
            to = out[y0 + b:y0 + b + cover.shape[0], x0 + a:x0 + a + cover.shape[1]]
            to += (1 - to) * cover
        return out, int(glyphs[:, 4].sum())


SHOWN = ('กี่ กุ้ ปี่ ปู่ ฝื่ ฟ้า ป๊า ญู ญี่ ฐุ ฐู ฎุ ฏู ฬิ ฬู่ น้ำ ป้ำ ก็ จ๋า สิทธิ์ ฤๅ', 'ผู้ใหญ่ที่ปั๊มน้ำมันซื้อก๋วยเตี๋ยวเป็ดปี 2007',
         'ASUS Eee PC (100%) é ß Ω ж ệ “ฟื้นฟู” ฿1,250')


def meant(text):
    """What ours takes a text for: a tone mark stands above a vowel sign and the ring of sara am, in whatever order they come."""
    for tone in ABOVE[8:]:
        for vowel in ABOVE[1:8]:
            text = text.replace(tone + vowel, vowel + tone)
    return text.replace('\u200b', '')                          # this one only says where a line may break


class Judge:
    LIMIT = .04                                                # of a pixel. A letter that is 1/16 pixel away from its place is off by more

    def __init__(self, folder):
        self.ours, self.theirs, self.failed = Ours(), Theirs(folder), False

    def say(self, what, n, wrong, more=''):
        print(f'{"FAILED" if wrong else "ok"} {what}: {n}{more}', *map(str, wrong[:6]), flush=True)
        self.failed |= bool(wrong)

    def both(self, text, size):
        wide = self.ours.places(text)[-1]
        w, h, x, y = int((wide / 1000 + 1.2) * size), int(size * 2.3), size * .6, size * 1.45
        return [who.draw(t, size, w, h, x, y) for who, t in ((self.ours, text), (self.theirs, meant(text)))]

    def show(self, name, size):
        from PIL import Image
        rows = []
        for text in SHOWN:
            (a, _), (b, _) = self.both(text, size)
            rows += [a, b, np.minimum(np.abs(a - b) * 10, 1)]
        out = np.zeros((sum(r.shape[0] for r in rows), max(r.shape[1] for r in rows)))
        for k, row in enumerate(rows):
            top = sum(r.shape[0] for r in rows[:k])
            out[top:top + row.shape[0], :row.shape[1]] = row
        Image.fromarray((np.array([4, 16, 42]) + out[..., None] * np.array([240, 220, 174])).astype(np.uint8)).save(name)

    def drawn(self, what, texts, size=48):
        """Draws each with both and compares the pixels."""
        worst, wrong = 0, []
        for text in texts:
            a, b = self.both(text, size)
            far = float(np.abs(a[0] - b[0]).max())
            worst = max(worst, far)
            if far > self.LIMIT or a[1] != b[1]:
                wrong.append((text, f'{far:.0%}', a[1] - b[1]))
        self.say(what, len(texts), wrong, f', no pixel is more than {worst:.1%} off')

    def placed(self, what, texts):
        """Compares where the letters stand. Each text is a list of letters with their signs."""
        n, wrong = 0, []
        for letters in texts:
            text = ''.join(letters)
            glyphs = self.theirs.hb.shape(meant(text))
            _, first = np.unique(glyphs[:, 1], return_index=True)
            at = np.zeros(len(text) + 1, int)
            at[glyphs[first, 1]] = glyphs[first, 2]
            at[-1] = glyphs[:, 4].sum()
            begin = np.cumsum([0] + [len(x) for x in letters])
            ours = np.array(self.ours.places(text))
            n += len(letters)
            if len(ours) != len(begin):
                wrong.append((text[:20], 'another number of letters'))
            else:
                wrong += [(letters[max(k - 1, 0)], letters[min(k, len(letters) - 1)], int(ours[k] - at[begin[k]]))
                          for k in np.nonzero(np.diff(ours) - np.diff(at[begin]))[0] + 1]
        self.say(what, n, wrong, ', each exactly in its place')


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument('fonts')
    ask.add_argument('--text')
    ask.add_argument('--show')
    ask.add_argument('--size', type=int, default=48)
    ask = ask.parse_args()
    judge = Judge(ask.fonts)
    if ask.show:
        judge.show(ask.show, ask.size)
        return
    if ask.text:
        with open(ask.text, encoding='utf-8') as f:
            lines = sorted({' '.join(line.split()) for line in f} - {''})
        judge.drawn(f'lines of {os.path.basename(ask.text)} at {ask.size} pixels', lines, ask.size)
        sys.exit(judge.failed)

    one, two = ABOVE[1:], [a + b for a in ABOVE[1:] for b in ABOVE[1:]]
    judge.drawn('consonants with nothing or one sign above', [c + a for c in CONSONANTS for a in [''] + one])
    judge.drawn('with two signs above', [c + a for c in CONSONANTS for a in two])
    # Ro ru never has a sign below, and the font has no place for one
    below = [c + b for c in CONSONANTS if c != 'ฤ' for b in BELOW[1:]]
    judge.drawn('with one below', below)
    judge.drawn('with one below and one or two above', [c + a for c in below for a in one + two])

    main, more = judge.theirs.faces
    signs = set(''.join(ABOVE + BELOW)) | {'\u0e33', '\xad', ' ', '\xa0'}
    wanted = [chr(c) for c in make_thai.WANTED if chr(c) not in signs]
    singles = [c for c in wanted if main.get_char_index(c)]
    judge.drawn('letters, digits and signs of the first font', singles)
    judge.drawn('of the second font', [c for c in wanted if not main.get_char_index(c) and more.get_char_index(c)])
    singles.append(' ')
    judge.placed('any two of them next to each other',         # but two spaces, which become one
                 [['x'] + [c for b in singles if a + b != '  ' for c in (a, b)] for a in singles])
    carry, random = [c + a for c in CONSONANTS for a in [''] + one + two], np.random.default_rng(5)
    some = carry + singles[:-1] * 5                            # without the space: two in a row become one
    judge.placed('consonants with all signs next to each other and to other letters, at random',
                 [[some[k] for k in random.integers(0, len(some), 500)] for _ in range(1000)])
    sys.exit(judge.failed)


if __name__ == '__main__':
    main()
