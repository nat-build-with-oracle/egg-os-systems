#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "sentencepiece"]
# ///
"""Makes the file with the language model for the Pi (words.bin, see FORMAT.md) from plain text: which tokens of a speech model follow
each other.

    make-words.py TOKENIZER MODEL.ears OUT.bin TEXT... [--like openthai] [--least 2,3,5] [--limit 1e-7] [--weight W] [--bonus B]

TOKENIZER: tokenizer.model out of the .nemo file of the same model (a .nemo file is a tar), or the .nemo file itself. TEXT: UTF-8, a
sentence or paragraph in each line, also .gz, .bz2 and .xz. --like openthai|edge|pathumma: the text is changed to the way in which this
model writes, and the weights are those that were best for it. n-grams of up to four tokens with absolute discounting (Ney); those that
change little are left out (Stolcke). Works through the text in parts: 300 million tokens need about 600 MB of memory. The same input
always gives the same bytes.
"""
import argparse
import bz2
import glob
import gzip
import lzma
import os
import re
import struct
import tarfile
import tempfile
import unicodedata
import zlib

import numpy as np

ORDER, BITS = 4, 12                             # tokens of an n-gram; bits of a token in the number that stands for an n-gram
CHUNK, PART = 1 << 24, 5_000_000                # tokens that are looked at together; n-grams that are sorted together
u = np.uint64
ONES = 'ศูนย์ หนึ่ง สอง สาม สี่ ห้า หก เจ็ด แปด เก้า'.split()
SCALES = ' สิบ ร้อย พัน หมื่น แสน'.split(' ')
# Words that are often said twice, for which ๆ is written
TWICE = '''จริง ต่าง อื่น ทุก มาก ง่าย ใด เร็ว ดี เด็ก เล็ก แน่ ค่อย หลาย เรื่อย น้อย สาว เพื่อน แปลก สุด รอบ ใคร สั้น ใกล้ ใหม่
ข้าง เย็น ช้า จู่ นั้น บ่อย คน ตรง เงียบ เฉย แรก สวย น้อง ลูก สบาย นาน ชัด คล้าย พร้อม เบา ใหญ่ หนุ่ม เยอะ หลัก พี่
ต้น ไกล ห่าง หนึ่ง เก่า ร้อน ราว ลึก ทั่ว เปล่า นิ่ง ดัง สด ยาว หนัก คร่าว วัน เต็ม แน่น อ่อน ปี บาง สูง กลาง'''.split()
TWICE = re.compile('(' + '|'.join(sorted(TWICE, key=len, reverse=True)) + ') ?ๆ ?')
# Weight and bonus: the best on sentences that no test uses, 439 of FLEURS and 300 of Common Voice (pathumma: a CTC head of our own on it)
BEST = {'openthai': (0.3, 2.0), 'edge': (0.35, 2.5), 'pathumma': (0.4, 3.0)}
NUMBER, BETWEEN = re.compile(r'\d[\d,]*(?:\.\d+)?'), re.compile('(?<=[\u0e01-\u0e5b]) (?=[\u0e01-\u0e5b])')
MARKS = {c: ' ' for c in range(0x20, 0x3100) if unicodedata.category(chr(c))[0] in 'PSZC'}


# ------------------------------------------------------------------------------------------------------------ from text to tokens

def spoken(number):
    """12,345.6 -> the words that are said for it."""
    whole, _, part = number.group(0).replace(',', '').partition('.')
    if len(whole) > 12:
        return ' '

    def say(n):
        if n >= 1000000:
            return say(n // 1000000) + 'ล้าน' + (say(n % 1000000) if n % 1000000 else '')
        out = ''
        for i in range(5, -1, -1):
            digit = n // 10 ** i % 10
            if digit and i == 1:
                out += {1: '', 2: 'ยี่'}.get(digit, ONES[digit]) + 'สิบ'
            elif digit:
                out += ('เอ็ด' if i == 0 and digit == 1 and n > 10 else ONES[digit]) + SCALES[i]
        return out or ONES[0]
    return say(int(whole)) + ('จุด' + ''.join(ONES[int(c)] for c in part) if part else '')


def written(line, like):
    """The line in the way that a speech model writes: each of them follows the texts that it has learned from."""
    line = unicodedata.normalize('NFC', line)
    if like != 'pathumma':
        line = NUMBER.sub(spoken, line)
    if like == 'edge':
        line = TWICE.sub(r'\1 \1', line).replace('ๆ', ' ')
    elif like == 'pathumma':
        line = line.replace('ๆ', ' ๆ ').lower()
    line = ' '.join(line.replace(',', '').translate(MARKS).split())
    return BETWEEN.sub('', line) if like == 'openthai' else line


def tokens_of(path, tokenizer, like, out):
    """Writes the tokens of a text as 16-bit numbers; before each line the number after the last token, which stands for the beginning."""
    start, lines = tokenizer.vocab_size(), []

    def flush():
        for line in tokenizer.encode(lines, num_threads=2):
            np.array([start] + [t for t in line if t], '<u2').tofile(out)      # 0 is <unk>
        lines.clear()
    opened = {'.gz': gzip.open, '.bz2': bz2.open, '.xz': lzma.open}.get(os.path.splitext(path)[1], open)
    with opened(path, 'rt', encoding='utf-8', errors='replace') as f:
        for line in f:
            lines.append(written(line, like))
            if len(lines) == 20000:
                flush()
    flush()


# ------------------------------------------------------------------------------------------------------------ the model

class Model:
    """K[n]: the n-grams of n tokens as sorted numbers, the oldest token in the highest bits. P: log p of the last token after the
    others. B: log of what the n-gram as a history leaves to tokens that were never seen after it."""

    def __init__(self, tokens):
        self.K, self.P, self.B, self.tokens = {}, {}, {}, tokens

    def find(self, n, k):
        i = np.minimum(np.searchsorted(self.K[n], k), len(self.K[n]) - 1)
        return i, self.K[n][i] == k

    def prob(self, n, k):
        if n == 1:
            return self.P[1][k.astype(np.int64)]
        i, there = self.find(n, k)
        p = np.where(there, self.P[n][i], np.float32(0))
        other = np.flatnonzero(~there)
        if len(other):
            k = k[other]
            j, known = self.find(n - 1, k >> u(BITS))
            p[other] = self.prob(n - 1, k & low(n - 1)) + np.where(known, self.B[n - 1][j], np.float32(0))
        return p

    def shorter(self, n, k):                    # log p of the last token without the oldest one
        j, known = self.find(n - 1, k >> u(BITS))
        return self.prob(n - 1, k & low(n - 1)) + np.where(known, self.B[n - 1][j], np.float32(0))


def low(n):
    return u((1 << BITS * n) - 1)


def pieces(texts, n):
    chunk = CHUNK if n > 2 else CHUNK // 8 + 1  # of pairs all are taken, of longer n-grams a part
    for t in texts:
        for at in range(0, len(t), chunk):
            size = min(chunk, len(t) - at - n + 1)
            if size > 0:
                yield np.array(t[at:at + size + n - 1]), size


def shares(seen):
    """Cuts the n-grams into parts of a bearable size: (first token from, to, second token from, to). A frequent token is cut by the one
    after it."""
    all_, begin, size = len(seen), 0, 0
    for t in range(all_):
        if size + seen[t] > PART or seen[t] > PART:
            if t > begin:
                yield begin, t, 0, all_
            begin, size = t, 0
        size += seen[t]
        if seen[t] > PART:
            inner = np.searchsorted(np.cumsum(seen), np.linspace(0, seen.sum(), int(seen[t]) // PART + 2)[1:-1])
            inner = np.unique(np.r_[0, inner, all_])
            yield from ((t, t + 1, c, d) for c, d in zip(inner, inner[1:]))
            begin, size = t + 1, 0
    if begin < all_:
        yield begin, all_, 0, all_


def count(texts, n, least, seen):
    """For each part, in the order of the numbers: (n-grams seen at least so often, how often, how often their history was seen)."""
    start = len(seen) - 1
    for a, b, c, d in shares(seen) if n > 2 else [(0, start + 1, 0, start + 1)]:
        found, many = [], 0
        for t, size in pieces(texts, n):
            i = np.flatnonzero((t[:size] >= a) & (t[:size] < b))
            if (c, d) != (0, start + 1):
                i = i[(t[i + 1] >= c) & (t[i + 1] < d)]
            for j in range(1, n):
                i = i[t[i + j] != start]        # nothing goes over the end of a line
            k = np.zeros(len(i), u)
            for j in range(n):
                k = k << u(BITS) | t[i + j]
            if n == 2:                          # few enough for a counter for each
                many = many + np.bincount(k.astype(np.int64), minlength=start + 1 << BITS)
            else:
                found.append(k)
        if n == 2:
            k = np.flatnonzero(many).astype(u)
            c = many[many > 0]
        else:
            k = np.concatenate(found)
            del found
            k.sort()
            at = np.flatnonzero(np.r_[len(k) > 0, k[1:] != k[:-1]])
            c = np.diff(np.r_[at, len(k)])
            k = k[at]
        if not len(k):
            continue
        h = np.flatnonzero(np.r_[True, k[1:] >> u(BITS) != k[:-1] >> u(BITS)])
        total = np.repeat(np.add.reduceat(c, h), np.diff(np.r_[h, len(k)]))
        keep = c >= least
        yield k[keep], c[keep].astype(np.float32), total[keep].astype(np.float32)


def learn(texts, tokens, least, folder):
    m = Model(tokens)
    seen = sum(np.bincount(t[:size], minlength=tokens + 1) for t, size in pieces(texts, 1)).astype(np.float64)
    said = seen + 0.1
    said[tokens] = 0.1                          # the beginning is never said
    m.K[1], m.B[1] = np.arange(tokens + 1, dtype=u), np.zeros(tokens + 1, np.float32)
    m.P[1] = np.log(said / said.sum()).astype(np.float32)
    for n in range(2, ORDER + 1):
        once = twice = 0
        for part, (k, c, total) in enumerate(count(texts, n, least[n - 2], seen)):
            np.savez(f'{folder}/{part}', k=k, c=c, total=total)
            once, twice = once + int((c == least[n - 2]).sum()), twice + int((c == least[n - 2] + 1).sum())
        # what is taken from each count, for what was not seen
        off = min(least[n - 2] - 1 + once / max(once + 2 * twice, 1), least[n - 2] - 0.05)
        sizes = [0]
        for i in range(part + 1):
            z = np.load(f'{folder}/{i}.npz')
            k = z['k']
            if not len(k):
                sizes.append(0)
                continue
            sure = (z['c'] - np.float32(off)) / z['total']
            h = np.flatnonzero(np.r_[True, k[1:] >> u(BITS) != k[:-1] >> u(BITS)])
            left = 1 - np.add.reduceat(sure, h)
            p = sure + np.repeat(left, np.diff(np.r_[h, len(k)])) * np.exp(m.prob(n - 1, k & low(n - 1)))
            j, known = m.find(n - 1, k[h] >> u(BITS))
            m.B[n - 1][j[known]] = np.log(np.maximum(left[known], 1e-6))
            known = np.repeat(known, np.diff(np.r_[h, len(k)]))                                    # only what has its history in the model
            np.savez(f'{folder}/{i}', k=k[known], p=np.log(p[known]).astype(np.float32))
            sizes.append(int(known.sum()))
        at = np.cumsum(sizes)
        m.K[n], m.P[n] = np.zeros(at[-1], u), np.zeros(at[-1], np.float32)
        for i in range(part + 1):                                              # one part after the other: half the memory
            if sizes[i + 1]:
                z = np.load(f'{folder}/{i}.npz')
                m.K[n][at[i]:at[i + 1]], m.P[n][at[i]:at[i + 1]] = z['k'], z['p']
        m.B[n] = np.zeros(at[-1] if n < ORDER else 0, np.float32)
        print(f'{n} tokens: {len(m.K[n]):,} n-grams seen {least[n - 2]} times and more, {off:.2f} taken from each count', flush=True)
    return m


def thin(m, limit):
    """Leaves out the n-grams without which little changes: p(n-gram) * |log p - log p without it| below the limit."""
    by = lambda k: np.array_split(k, len(k) // 1_000_000 + 1)
    for n in range(ORDER, 1, -1):
        keep = []
        for k, p in zip(by(m.K[n]), by(m.P[n])):
            whole = sum(m.prob(j, k >> u(BITS * (n - j))) for j in range(1, n)) + p
            keep.append(np.exp(whole) * np.abs(p - m.shorter(n, k)) >= limit)
        keep = np.concatenate(keep)
        if n < ORDER and len(m.K[n + 1]):       # a history stays while something longer needs it
            keep[np.searchsorted(m.K[n], np.unique(m.K[n + 1] >> u(BITS)))] = True
        m.K[n], m.P[n] = m.K[n][keep], m.P[n][keep]
        if n < ORDER:
            m.B[n] = m.B[n][keep]
    for n in range(2, ORDER + 1):               # what a history leaves: 1 - what it knows, shared out by the shorter one among all others
        k = m.K[n]
        m.B[n - 1][:] = 0
        if not len(k):
            continue
        h = np.flatnonzero(np.r_[True, k[1:] >> u(BITS) != k[:-1] >> u(BITS)])
        known = np.add.reduceat(np.exp(m.P[n].astype(np.float64)), h)
        below = np.add.reduceat(np.concatenate([np.exp(m.prob(n - 1, x & low(n - 1)).astype(np.float64)) for x in by(k)]), h)
        j, _ = m.find(n - 1, k[h] >> u(BITS))
        m.B[n - 1][j] = np.log(np.maximum(1 - known, 1e-6) / np.maximum(1 - below, 1e-6))


# ------------------------------------------------------------------------------------------------------------ the file

def table(values):
    """256 values from the smallest to the largest, and the function that finds the number of the nearest."""
    low, high = min(float(v.min()) for v in values), max(float(v.max()) for v in values)
    step = (high - low) / 255 or 1.0
    return (low + step * np.arange(256)).astype('<f4'), lambda x: np.clip(np.rint((x - low) / step), 0, 255).astype(np.uint8)


def made_for(path):
    """How many tokens a model has, and the CRC-32 over what stands in the tensors "words" and "letters" of its file."""
    f = np.memmap(path, np.uint8, 'r')
    assert f[:8].tobytes() == b'ears\r\n\x1a\n', 'no model file'
    crc = 0
    for i in range(struct.unpack_from('<I', f, 24)[0]):
        name, _, _, _, columns = struct.unpack_from('<24s4I', f, 256 + 64 * i)
        at = struct.unpack_from('<Q', f, 256 + 64 * i + 48)[0]
        if name.rstrip(b'\0') in (b'words', b'letters'):
            crc = zlib.crc32(f[at:at + columns * (4 if name[0:1] == b'w' else 1)], crc)
    return struct.unpack_from('<I', f, 96)[0], crc


def write(path, m, crc, weight, bonus):
    line = lambda a: a.tobytes() + bytes(-a.nbytes % 64)
    orders = max(n for n in m.K if len(m.K[n]))
    p, of_p = table([m.P[n] for n in range(1, orders + 1)])
    b, of_b = table([m.B[n] for n in range(1, orders)])
    body = [p.tobytes(), b.tobytes()]
    for n in range(1, orders + 1):
        if n > 1:
            body.append(line((m.K[n] & low(1)).astype('<u2')))
        if n < orders:
            h = m.K[n + 1] >> u(BITS)
            assert (m.K[n][m.find(n, h)[0]] == h).all(), 'an n-gram without its history'
            body.append(line(np.r_[np.searchsorted(h, m.K[n]), len(h)].astype('<u4')))
        body.append(line(of_p(m.P[n])))
        if n < orders:
            body.append(line(of_b(m.B[n])))
    head = struct.pack('<3I2fI4I', m.tokens, orders, crc, weight, bonus, 0, *(len(m.K[n]) if n <= orders else 0 for n in range(1, 5)))
    body = head + b''.join(body)
    body = struct.pack('<Q', 16 + 8 + len(body)) + body
    with open(path, 'wb') as f:
        f.write(b'word\r\n\x1a\n' + struct.pack('<2I', 1, zlib.crc32(body)) + body)
    return 16 + len(body)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('tokenizer')
    a.add_argument('model')
    a.add_argument('out')
    a.add_argument('text', nargs='+')
    a.add_argument('--like', choices=BEST, default='openthai', help='the speech model')
    a.add_argument('--least', default='2,3,5', help='n-grams of 2, 3 and 4 tokens that were seen less often are left out')
    a.add_argument('--limit', type=float, default=1e-7, help='larger: a smaller file')
    a.add_argument('--weight', type=float, help='of the language against the sound')
    a.add_argument('--bonus', type=float, help='for each token, because the language likes short texts')
    a = a.parse_args()
    weight, bonus = (best if given is None else given for given, best in zip((a.weight, a.bonus), BEST[a.like]))
    tokens, crc = made_for(a.model)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(a.out))) as folder:
        texts = []
        for i, path in enumerate(a.text):
            if not path.endswith('.u16'):       # tokens already
                import sentencepiece
                if a.tokenizer.endswith('.nemo'):
                    with tarfile.open(a.tokenizer) as tar:
                        proto = tar.extractfile(next(x for x in tar.getmembers() if x.name.endswith('tokenizer.model'))).read()
                else:
                    proto = open(a.tokenizer, 'rb').read()
                tokenizer = sentencepiece.SentencePieceProcessor(model_proto=proto)
                assert tokenizer.vocab_size() == tokens, 'the tokenizer belongs to another model'
                with open(f'{folder}/{i}.u16', 'wb') as f:
                    tokens_of(path, tokenizer, a.like, f)
                path = f'{folder}/{i}.u16'
            texts.append(np.memmap(path, '<u2', 'r'))
            print(f'{a.text[i]}: {len(texts[-1]):,} tokens', flush=True)
        m = learn(texts, tokens, [int(x) for x in a.least.split(',')], folder)
    thin(m, a.limit)
    size = write(a.out, m, crc, weight, bonus)
    print(f'{a.out}: {size:,} bytes, {" + ".join(f"{len(m.K[n]):,}" for n in m.K)} n-grams')


if __name__ == '__main__':
    main()
