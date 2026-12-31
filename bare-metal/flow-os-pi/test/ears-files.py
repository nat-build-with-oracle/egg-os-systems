#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "pyyaml", "sentencepiece", "torch"]
# [tool.uv.sources]
# torch = { index = "cpu" }
# [[tool.uv.index]]
# name = "cpu"
# url = "https://download.pytorch.org/whl/cpu"
# explicit = true
# ///
"""The tools that write model files (tools/ears), with a small network of random numbers, in a few seconds. What stands where in a file is
computed here once more, straight from the words of FORMAT.md. The tool box has no PyTorch, so this one runs on your computer:

    uv run test/ears-files.py
"""
import os
import struct
import sys
import tempfile
import zlib

import numpy as np
import torch

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'ears'))
import convert
import ears

failed = 0


def say(good, what):
    global failed
    failed += not good
    print('ok' if good else 'FAILED', what, flush=True)


def small(seed=1):
    """Numbers and tensors of a network with both ways, small enough to be looked at."""
    rnd = np.random.default_rng(seed)
    n = dict(rate=16000, window=400, hop=160, fft=512, mels=80, emphasis=0.97, guard=2.0 ** -24, spread=1e-5, channels=8, width=128,
             heads=2, layers=2, inner=40, taps=5, left=ears.ALL, right=ears.ALL, tokens=6, ways=3, blocks=1, memory=12, join=20,
             steps=5, most=3, name='small', about='random numbers')
    n['words'] = ['', ' a', 'b', 'ก', ' ข', 'ค่ะ']
    t = {}
    for name, rows, cols, allowed, offset in ears.names(n):
        if cols is None or name == 'words':
            continue
        w = torch.from_numpy(rnd.normal(0, 0.1, (rows, cols)).astype(np.float32))
        t[name] = (w, torch.from_numpy(rnd.normal(0, 1, rows).astype(np.float32)) if offset else None) if len(allowed) > 1 else w
    t['pred.embed'][0][n['tokens']] = 0
    t['bands'] = t['bands'].abs()
    return n, t


def value(data, entry, r, c):
    """The real number of row r and column c, step by step as FORMAT.md says it."""
    name, format, flags, rows, cols, pack, deep, group, at, size = entry
    line = lambda x: -(-x // 64) * 64
    R, C = -(-rows // pack) * pack, -(-cols // deep) * deep
    G = -(-cols // group) if group else 0
    scales = at + (line(R * 4) if flags & 1 else 0)
    values = scales + line(R * G * 4)
    i = (r // pack) * pack * C + (c // deep) * pack * deep + (r % pack) * deep + c % deep
    scale = struct.unpack_from('<f', data, scales + 4 * ((r // pack) * pack * G + c // group * pack + r % pack))[0] if group else 1.0
    if format == ears.F32: x = struct.unpack_from('<f', data, values + 4 * i)[0]
    if format == ears.F16: x = struct.unpack_from('<e', data, values + 2 * i)[0]
    if format == ears.BF16: x = struct.unpack('<f', b'\0\0' + data[values + 2 * i:values + 2 * i + 2])[0]
    if format == ears.I8: x = struct.unpack_from('<b', data, values + i)[0]
    if format == ears.I4:
        byte = data[values + i // 32 * 16 + i % 16]
        x = (byte & 15 if i % 32 < 16 else byte >> 4)
        x -= 16 * (x > 7)
    return x * scale


def table(data):
    count = struct.unpack_from('<I', data, 24)[0]
    return [ears.ENTRY.unpack_from(data, 256 + 64 * i) for i in range(count)]


def refused(path, data):
    open(path, 'wb').write(data)
    try:
        ears.read(path)
    except (ears.Broken, struct.error, ValueError, UnicodeDecodeError):
        return True
    return False


def right(data):
    """The same bytes with the checksum that belongs to them."""
    return data[:12] + struct.pack('<I', zlib.crc32(data[16:])) + data[16:]


def main():
    torch.set_num_threads(1)
    n, t = small()
    rnd = np.random.default_rng(2)
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, 'small.ears')
        # the largest error: as part of the number itself, or (whole numbers) of the largest one of its group
        far = {'f32': 0, 'f16': 2 ** -11, 'bf16': 2 ** -8, 'i8': 0.5 / 127, 'i7': 0.5 / 63, 'i4': 1 / 8}
        for kind, (format, largest, *_) in convert.KINDS.items():
            good, looked = True, 0
            for pack, deep in ((1, 1), (4, 32), (8, 1), (4, 2), (3, 5)):
                convert.write(path, n, t, lambda *_: (format, largest, pack, deep))
                data = open(path, 'rb').read()
                _, back, formats = ears.read(path)
                for entry in table(data):
                    name = entry[0].rstrip(b'\0').decode()
                    if name in ('about', 'words', 'letters'):
                        continue
                    whole = t[name][0] if isinstance(t[name], tuple) else t[name]
                    read = back[name][0] if isinstance(back[name], tuple) else back[name]
                    if isinstance(t[name], tuple):
                        good &= formats[name][0] == format
                        if t[name][1] is not None:
                            good &= torch.equal(back[name][1], t[name][1])
                            r = int(rnd.integers(len(t[name][1])))
                            good &= struct.unpack_from('<f', data, entry[8] + 4 * r)[0] == float(t[name][1][r])
                    if entry[1] == ears.I8:
                        rows, cols = ears.up(entry[3], pack), ears.up(entry[4], deep)
                        numbers = np.frombuffer(data, 'i1', rows * cols, entry[8] + ears.up(4 * rows, 64) * (1 + entry[2]))
                        good &= int(np.abs(numbers.astype(int)).max()) in (0, largest)          # 0: pred.embed has nothing but zeros here
                    for turn in range(12):
                        r, c = int(rnd.integers(entry[3])), int(rnd.integers(entry[4]))
                        group = entry[7] or 1
                        first = c // group * group
                        if turn < 3:            # the largest of its group: that one fits exactly
                            c = first + int(whole[r, first:first + group].abs().argmax())
                            good &= entry[1] not in (ears.I8, ears.I4) or abs(value(data, entry, r, c) - float(whole[r, c])) < 1e-6
                        x, old = value(data, entry, r, c), float(whole[r, c])
                        most = float(whole[r, first:first + group].abs().max()) * 1.01 if entry[1] in (ears.I8, ears.I4) else abs(old)
                        good &= abs(x - old) <= (far[kind] if name in t and isinstance(t[name], tuple) else 0) * most + 1e-7
                        good &= abs(x - float(read[r, c])) <= 1e-6
                        looked += 1
            say(good, f'{kind}: {looked} numbers at five kinds of packing are where FORMAT.md says, and near to the old ones')

        choose = lambda name, *_: (ears.F32, 0, 8, 1) if 'att' in name else (ears.I8, 127, 4, 32)      # one row of pred.embed is all zeros
        convert.write(path, n, t, choose)
        data = open(path, 'rb').read()
        convert.write(path, *small(), choose)
        say(data == open(path, 'rb').read(), 'the same input gives the same bytes')
        sound = (rnd.normal(0, 3000, 24000)).astype(np.int16)
        a, b = ears.Ears(path), ears.Ears(path, whole=True)
        runs = all(isinstance(e.hear(sound, way), str) for e in (a, b) for way in (ears.CTC, ears.TRANSDUCER))
        say(runs, 'the network runs, both ways, with floats and whole numbers')

        say(not refused(path, data), 'the file itself is taken')
        end = 256 + 64 * len(table(data))
        taken = [i for i in range(end) if not refused(path, data[:i] + bytes([data[i] ^ 1 << i % 8]) + data[i + 1:])]
        taken += [i for i in rnd.integers(end, len(data), 200) if not refused(path, data[:i] + bytes([data[i] ^ 64]) + data[i + 1:])]
        say(not taken, f'one wrong bit in any byte of head and table, or somewhere behind them: refused {taken[:5] if taken else ""}')
        cuts = [0, 1, 255, 256, 300, end, len(data) // 2, len(data) - 64, len(data) - 1]
        wrong = [data[:c] for c in cuts] + [data + bytes(64)]
        gone = all(refused(path, w) and (len(w) < 256 or refused(path, right(w))) for w in wrong)
        say(gone, 'a file that is cut or too long is refused, also with a right checksum')
        parts = [e + i for e in range(256, end, 64) for i in (*range(24), *range(32, 40), *range(48, 64))]
        other = lambda i: right(data[:i] + bytes([data[i] ^ 1 << int(rnd.integers(8))]) + data[i + 1:])
        taken = [i for i in rnd.choice(parts, 400, False) if not refused(path, other(i))]
        say(not taken, f'a wrong name, size or place in the table is refused, also with a right checksum {taken[:5] if taken else ""}')
    sys.exit(failed > 0)


if __name__ == '__main__':
    main()
