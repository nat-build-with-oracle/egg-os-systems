#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "torch"]
# [tool.uv.sources]
# torch = { index = "cpu" }
# [[tool.uv.index]]
# name = "cpu"
# url = "https://download.pytorch.org/whl/cpu"
# explicit = true
# ///
"""The speech models of the Pi in PyTorch, as plainly as possible: the judge for src/core/ears.c. It reads the same model files (FORMAT.md)
and computes with the same formulas; NeMo is not needed.

    ears.py MODEL.ears SOUND.wav...            the text of each file (16000 Hz, mono, 16 bits)
    ears.py MODEL.ears                         what is in the model file
"""
import math
import struct
import sys
import wave
import zlib

import numpy as np
import torch
import torch.nn.functional as F

MAGIC = b'ears\r\n\x1a\n'
VERSION = 1
HEAD = 256                                      # bytes before the table
LINE = 64                                       # every block begins at a multiple of this
ENTRY = struct.Struct('<24s4I2HI2Q')
F32, F16, BF16, I8, I4, BYTES, U32 = range(7)
FORMATS = {'f32': F32, 'f16': F16, 'bf16': BF16, 'i8': I8, 'i4': I4, 'bytes': BYTES, 'u32': U32}
BITS = {F32: 32, F16: 16, BF16: 16, I8: 8, I4: 4, BYTES: 8, U32: 32}
OFFSET = 1                                      # flag of an entry: "rows" offsets lie before the values

NUMBERS = (                                     # of the head, from byte 32 on
    ('rate', 'I'), ('window', 'I'), ('hop', 'I'), ('fft', 'I'), ('mels', 'I'), ('emphasis', 'f'), ('guard', 'f'), ('spread', 'f'),
    ('channels', 'I'), ('width', 'I'), ('heads', 'I'), ('layers', 'I'), ('inner', 'I'), ('taps', 'I'), ('left', 'I'), ('right', 'I'),
    ('tokens', 'I'), ('ways', 'I'), ('blocks', 'I'), ('memory', 'I'), ('join', 'I'), ('steps', 'I'), ('most', 'I'))
CTC, TRANSDUCER = 1, 2                          # bits of "ways"
ALL = 0xffffffff                                # "left" and "right": no limit


def up(n, to):
    return (n + to - 1) // to * to


# ------------------------------------------------------------------------------------------------------------------------- the file

def names(n):
    """Every tensor of a file in its order: (name, rows, columns, the formats that it may have, has it offsets)."""
    d, c = n['width'], n['channels']
    small = lambda name, rows, cols: (name, rows, cols, (F32,), False)
    matrix = lambda name, rows, cols, offset=True: (name, rows, cols, (F32, F16, BF16, I8, I4), offset)
    yield 'about', 1, None, (BYTES,), False
    yield 'words', 1, n['tokens'] + 1, (U32,), False
    yield 'letters', 1, None, (BYTES,), False
    yield small('window', 1, n['fft'])
    yield small('bands', n['mels'], n['fft'] // 2 + 1)
    yield small('sub.0', 10, c)
    yield small('sub.1', 10, c)
    yield matrix('sub.2', c, c)
    yield small('sub.3', 10, c)
    yield matrix('sub.4', c, c)
    yield matrix('sub.out', d, up(n['mels'], 8) // 8 * c)
    for i in range(n['layers']):
        l = f'{i:02d}.'
        for half in ('ff1', 'ff2'):
            if half == 'ff2':
                yield small(l + 'att.norm', 2, d)
                yield matrix(l + 'att.q', d, d)
                yield matrix(l + 'att.k', d, d)
                yield matrix(l + 'att.v', d, d)
                yield matrix(l + 'att.pos', d, d, False)
                yield small(l + 'att.uv', 2, d)
                yield matrix(l + 'att.out', d, d)
                yield small(l + 'conv.norm', 2, d)
                yield matrix(l + 'conv.in', 2 * d, d)
                yield small(l + 'conv.deep', n['taps'] + 1, d)
                yield matrix(l + 'conv.out', d, d)
            yield small(l + half + '.norm', 2, d)
            yield matrix(l + half + '.in', n['inner'], d)
            yield matrix(l + half + '.out', d, n['inner'])
        yield small(l + 'norm', 2, d)
    if n['ways'] & CTC:
        for i in range(n['blocks']):
            yield matrix(f'ctc.{i}.in', 2 * d, d)
            yield small(f'ctc.{i}.deep', n['taps'] + 1, d)
            yield matrix(f'ctc.{i}.out', d, d)
        yield matrix('ctc.score', n['tokens'] + 1, d)
    if n['ways'] & TRANSDUCER:
        m, j = n['memory'], n['join']
        yield matrix('pred.embed', n['tokens'] + 1, m, False)
        yield matrix('pred.x', 4 * m, m)
        yield matrix('pred.h', 4 * m, m, False)
        yield matrix('join.enc', j, d)
        yield matrix('join.pred', j, m, False)
        yield matrix('join.score', n['tokens'] + 1 + n['steps'], j)


def shape(format, flags, rows, cols, pack, deep, group):
    """(bytes of the offsets, bytes of the scales, bytes of the values, rows and columns with their padding, scales in a row)"""
    r, c = up(rows, pack), up(cols, deep)
    g = -(-cols // group) if group else 0
    return up(4 * r, LINE) if flags & OFFSET else 0, up(4 * r * g, LINE), up(r * c * BITS[format] // 8, LINE), r, c, g


def blocks(a, pack, deep):
    """[rows, cols], both without a rest, into the order of the file: bands of "pack" rows, in them blocks of "deep" columns."""
    r, c = a.shape
    return a.reshape(r // pack, pack, c // deep, deep).transpose(0, 2, 1, 3)


def unblocks(a, rows, cols, pack, deep):
    return a.reshape(rows // pack, cols // deep, pack, deep).transpose(0, 2, 1, 3).reshape(rows, cols)


class Broken(Exception):
    """This is no good model file."""


def need(what, why):
    if not what:
        raise Broken(why)


def read(path):
    """The numbers and the tensors of a file, all as float32: {name: values} or, for a matrix, {name: (weights, offsets or None)}."""
    data = np.memmap(path, np.uint8, 'r')
    need(len(data) >= HEAD and data[:8].tobytes() == MAGIC, 'no "ears" file')
    version, crc, size, count, table = struct.unpack_from('<2IQ2I', data, 8)
    need(version == VERSION, f'version {version}')
    need(size == len(data), f'{len(data)} bytes instead of {size}: cut')
    need(zlib.crc32(data[16:]) == crc, 'the checksum is wrong')
    n = dict(zip((name for name, _ in NUMBERS), struct.unpack_from('<' + ''.join(f for _, f in NUMBERS), data, 32)))
    n['name'] = data[128:192].tobytes().rstrip(b'\0').decode()
    expected = list(names(n))
    need(count == len(expected) and table == HEAD, 'the table')
    tensors, formats, last = {}, {}, up(HEAD + count * ENTRY.size, LINE)
    for i, (name, rows, cols, allowed, offset) in enumerate(expected):
        name_, format, flags, rows_, cols_, pack, deep, group, at, bytes_ = ENTRY.unpack_from(data, HEAD + i * ENTRY.size)
        cols = cols if cols is not None else cols_
        need((name_.rstrip(b'\0').decode(), rows_, cols_) == (name, rows, cols), f'entry {i}: {name} expected')
        need(format in allowed and pack and deep and flags == OFFSET * offset, f'{name}: its format')
        need((group > 0) == (format in (I8, I4)) and (format != I4 or deep == 32), f'{name}: its groups')
        a, b, c, r, cc, g = shape(format, flags, rows, cols, pack, deep, group)
        need(at == last and bytes_ == a + b + c and at + bytes_ <= size, f'{name}: its place')
        last = at + bytes_
        block = data[at:last]
        w = values(block[a + b:], format, r, cc, pack, deep)[:rows, :cols]
        if g:
            s = unblocks(block[a:a + 4 * r * g].view('<f4'), r, g, pack, 1)[:rows]
            w = w * np.repeat(s, group, 1)[:, :cols]
        if format in (BYTES, U32):
            tensors[name] = w[0].copy()
        elif len(allowed) > 1:
            plus = torch.from_numpy(block[:4 * rows].view('<f4').copy()) if offset else None
            tensors[name] = torch.from_numpy(w.astype(np.float32)), plus
        else:
            tensors[name] = torch.from_numpy(w.astype(np.float32))
        formats[name] = (format, pack, deep, group, bytes_)
    need(last == size, 'something after the last tensor')
    n['about'] = tensors.pop('about').tobytes().decode()
    at, letters = tensors.pop('words'), tensors.pop('letters').tobytes()
    need(at[0] == 0 and (np.diff(at.astype(np.int64)) >= 0).all() and at[-1] <= len(letters), 'the tokens')
    n['words'] = [letters[a:b].decode() for a, b in zip(at, at[1:])]
    return n, tensors, formats


def values(block, format, rows, cols, pack, deep):
    count = rows * cols
    if format == F32:
        flat = block[:4 * count].view('<f4')
    elif format == U32:
        flat = block[:4 * count].view('<u4')
    elif format == F16:
        flat = block[:2 * count].view('<f2')
    elif format == BF16:
        flat = (block[:2 * count].view('<u2').astype(np.uint32) << 16).view(np.float32)
    elif format == I8:
        flat = block[:count].view(np.int8)
    elif format == BYTES:
        flat = block[:count]
    else:                                       # I4: 16 bytes are 32 columns; the first 16 are in the low halves
        two = block[:count // 2].reshape(-1, 16)
        flat = np.concatenate([(two << 4).view(np.int8) >> 4, two.view(np.int8) >> 4], 1).reshape(-1)
    return unblocks(flat, rows, cols, pack, deep)


# ------------------------------------------------------------------------------------------------------------------------- the network

def sound(path):
    with wave.open(path) as w:
        assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (16000, 1, 2), path
        return np.frombuffer(w.readframes(w.getnframes()), '<i2')


class Ears:
    """One model. Every step of the way can be looked at: see(name, values) is called with each."""

    def __init__(self, path, whole=False):      # whole: the inputs of the i8 and i4 matrices become whole numbers too
        self.n, self.w, self.formats = read(path)
        self.whole = {name for name, f in self.formats.items() if f[0] in (I8, I4)} if whole else ()

    # Three kinds of layers do all of the work
    def linear(self, name, x):                  # for each frame: weights * x + offsets
        w, b = self.w[name]
        if name in self.whole:
            scale = x.abs().amax(-1, keepdim=True) / 127
            scale[scale == 0] = 1
            x = (x / scale).round() * scale
        return F.linear(x, w, b)

    def norm(self, name, x):                    # each frame to mean 0 and deviation 1, then its own gains and offsets
        gain, offset = self.w[name]
        return F.layer_norm(x, x.shape[-1:], gain, offset, 1e-5)

    def deep(self, name, x):                    # each column with its own filter over the time
        t = self.w[name]
        return F.conv1d(x.T[None], t[:-1].T[:, None], t[-1], padding=(len(t) - 2) // 2, groups=x.shape[1])[0].T

    # From sound to 80 numbers for each 10 ms
    def mel(self, pcm, see=lambda *_: None):
        n = self.n
        x = torch.from_numpy(np.asarray(pcm, np.float32) / 32768)
        frames = len(x) // n['hop']
        x = torch.cat([x[:1], x[1:] - n['emphasis'] * x[:-1]])
        x = F.pad(x, (n['fft'] // 2, n['fft'] // 2)).unfold(0, n['fft'], n['hop'])[:frames]
        power = torch.view_as_real(torch.fft.rfft(x * self.w['window'][0])).square().sum(2)
        x = torch.log(power @ self.w['bands'].T + n['guard'])
        see('log', x)
        x = (x - x.mean(0)) / (x.std(0, correction=1) + n['spread'])
        see('mel', x)
        return x

    # 80 ms and all bands become one frame of "width" numbers
    def begin(self, x, see=lambda *_: None):
        c = self.n['channels']
        taps = lambda name: self.w[name][:9].T.reshape(c, 1, 3, 3)
        x = F.relu(F.conv2d(x[None, None], taps('sub.0'), self.w['sub.0'][9], stride=2, padding=1))    # [1, channels, time, bands]
        see('sub.0', x[0].permute(1, 2, 0).flatten(1))
        for deep, point in (('sub.1', 'sub.2'), ('sub.3', 'sub.4')):
            x = F.conv2d(x, taps(deep), self.w[deep][9], stride=2, padding=1, groups=c)
            see(deep, x[0].permute(1, 2, 0).flatten(1))
            x = F.relu(self.linear(point, x.permute(0, 2, 3, 1))).permute(0, 3, 1, 2)
            see(point, x[0].permute(1, 2, 0).flatten(1))
        x = self.linear('sub.out', x[0].permute(1, 2, 0).flatten(1))                                   # bands outside, channels inside
        see('sub', x)
        return x

    def places(self, frames):                   # sine and cosine of each distance: frames - 1 down to -(frames - 1)
        d = self.n['width']
        p = torch.arange(frames - 1, -frames, -1, dtype=torch.float32)[:, None]
        p = p * torch.exp(torch.arange(0, d, 2, dtype=torch.float32) * -(math.log(10000.0) / d))
        return torch.stack([p.sin(), p.cos()], 2).flatten(1)

    def forward(self, name, x):
        return self.linear(name + '.out', F.silu(self.linear(name + '.in', x)))

    def attention(self, name, x, places):
        frames, heads = len(x), self.n['heads']
        split = lambda y: y.view(len(y), heads, -1).transpose(0, 1)                                    # [heads, frames, width / heads]
        q, k, v = (split(self.linear(name + s, x)) for s in ('.q', '.k', '.v'))
        p = split(self.linear(name + '.pos', places))
        u, w = self.w[name + '.uv'].view(2, heads, 1, -1)
        far = (q + w) @ p.transpose(1, 2)                                                              # for each frame, each distance
        far = F.pad(far, (1, 0)).view(heads, 2 * frames, frames)[:, 1:].reshape(heads, frames, -1)[:, :, :frames]      # row i - j
        score = (q + u) @ k.transpose(1, 2) + far
        if self.n['left'] != ALL or self.n['right'] != ALL:
            ago = torch.arange(frames)[:, None] - torch.arange(frames)
            score = score.masked_fill((ago > self.n['left']) | (-ago > self.n['right']), -math.inf)
        return self.linear(name + '.out', (score.softmax(2) @ v).transpose(0, 1).flatten(1))

    def convolution(self, name, x):
        a, b = self.linear(name + '.in', x).chunk(2, 1)
        return self.linear(name + '.out', F.silu(self.deep(name + '.deep', a * b.sigmoid())))

    def layer(self, l, x, places, see=lambda *_: None):
        for part, work in (('ff1', self.forward), ('att', self.attention), ('conv', self.convolution), ('ff2', self.forward)):
            y = self.norm(f'{l}.{part}.norm', x)
            x = x + (work(f'{l}.{part}', y, places) if part == 'att' else work(f'{l}.{part}', y))
            see(f'{l}.{part}', x)
        x = self.norm(f'{l}.norm', x)
        see(l, x)
        return x

    def encode(self, mel, see=lambda *_: None):
        x = self.begin(mel, see)
        places = self.places(len(x))
        for i in range(self.n['layers']):
            x = self.layer(f'{i:02d}', x, places, see)
        return x

    # Two ways from frames to tokens
    def ctc(self, x, see=lambda *_: None):      # the best token of each frame; repeated ones count once, the last number means "nothing"
        for i in range(self.n['blocks']):
            x = x + self.convolution(f'ctc.{i}', x)
            see(f'ctc.{i}', x)
        x = self.linear('ctc.score', x)
        see('scores', x)
        best = x.argmax(1).tolist()
        see('best', best)
        return [b for a, b in zip([None] + best, best) if b != a and b != self.n['tokens']]

    def transducer(self, x, see=lambda *_: None):
        n, w, blank = self.n, self.w, self.n['tokens']
        x = self.linear('join.enc', x)
        h, c, last = torch.zeros(n['memory']), torch.zeros(n['memory']), blank
        ahead = None                            # what the tokens so far make likely; it only changes with a new token
        out, trace, t, here = [], [], 0, 0
        while t < len(x):
            if ahead is None:
                gates = self.linear('pred.x', w['pred.embed'][0][last]) + self.linear('pred.h', h)
                i, f, g, o = gates.chunk(4)
                c_ = f.sigmoid() * c + i.sigmoid() * g.tanh()
                h_ = o.sigmoid() * c_.tanh()
                ahead = self.linear('join.pred', h_)
            score = self.linear('join.score', F.relu(x[t] + ahead))
            token = int(score[:blank + 1].argmax())
            step = int(score[blank + 1:].argmax()) if n['steps'] else int(token == blank)
            if len(trace) < 4:
                see(f'join.{len(trace)}', score[None])
            trace.append((t, token, step))
            if token == blank:
                step = max(step, 1)
            else:
                out.append(token)
                last, h, c, ahead = token, h_, c_, None
                here += 1
            if step == 0 and here >= n['most']:                                                        # never stay for ever
                step = 1
            if step:
                t, here = t + step, 0
        see('trace', trace)
        return out

    def text(self, tokens):
        return ''.join(self.n['words'][t] for t in tokens).strip()

    def hear(self, pcm, way=None, see=lambda *_: None):
        with torch.inference_mode():
            x = self.encode(self.mel(pcm, see), see)
            way = way or (TRANSDUCER if self.n['ways'] & TRANSDUCER else CTC)
            tokens = (self.transducer if way == TRANSDUCER else self.ctc)(x, see)
        return self.text(tokens)


def main():
    ears = Ears(sys.argv[1])
    if len(sys.argv) == 2:
        for name, value in ears.n.items():
            print(f'{name:10} {value if name != "words" else " ".join(value[3:40])}')
        for name, (format, pack, deep, group, size) in ears.formats.items():
            kind = next(k for k, v in FORMATS.items() if v == format)
            print(f'{name:14} {kind:5} pack {pack} deep {deep} group {group} {size:10} bytes')
    for path in sys.argv[2:]:
        print(ears.hear(sound(path)))


if __name__ == '__main__':
    main()
