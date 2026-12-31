#!/usr/bin/env python3
"""Makes another format of a model file (FORMAT.md): from float32 to whole numbers, or only another order of rows and columns. It needs
numpy alone and holds one matrix in memory at a time.

    repack.py IN.ears OUT.ears [--format i8] [--most 63] [--pack 4] [--deep 32] [--as i8/127:sub,score] [--as f32:join]

--most: the largest whole number. With 63 the engine can use its fastest way (HALVES, src/core/ears-math.c), with 127 the second (WHOLE).
--as FORMAT[/MOST]:PARTS: something else for the matrices with one of these parts in their names; the last one that fits counts.
"""
import argparse
import struct
import zlib

import numpy as np

F32, F16, BF16, I8, I4, BYTES, U32 = range(7)
FORMATS = {'f32': F32, 'f16': F16, 'bf16': BF16, 'i8': I8, 'i4': I4}
BITS = {F32: 32, F16: 16, BF16: 16, I8: 8, I4: 4, BYTES: 8, U32: 32}
ENTRY = struct.Struct('<24s4I2HI2Q')
SMALL = ('about', 'words', 'letters', 'window', 'bands')          # everything else that is no matrix: 0 offsets in rows 2, 10 or taps + 1


def up(n, to):
    return -(-n // to) * to


def line(x):
    return x.tobytes().ljust(up(x.nbytes, 64), b'\0')


def matrix(name):
    end = name.split('.')[-1]
    return end in ('in', 'out', 'q', 'k', 'v', 'pos', 'score', 'embed', 'x', 'h', 'enc', 'pred') or name in ('sub.2', 'sub.4')


def load(data, entry):
    """(weights as float32, offsets or None)"""
    _, format, flags, rows, cols, pack, deep, group, at, size = entry
    r, c, g = up(rows, pack), up(cols, deep), -(-cols // group) if group else 0
    offsets = up(4 * r, 64) if flags else 0
    scales = up(4 * r * g, 64)
    block = data[at:at + size]
    v, n = block[offsets + scales:], r * c
    if format == F32:
        v = v[:4 * n].view('<f4')
    elif format == F16:
        v = v[:2 * n].view('<f2').astype('f4')
    elif format == BF16:
        v = (v[:2 * n].view('<u2').astype('u4') << 16).view('f4')
    elif format == I8:
        v = v[:n].view('i1').astype('f4')
    else:
        two = v[:n // 2].reshape(-1, 16)
        v = np.concatenate([(two << 4).view('i1') >> 4, two.view('i1') >> 4], 1).reshape(-1).astype('f4')
    order = lambda a, wide, deep: a.reshape(r // pack, wide // deep, pack, deep).transpose(0, 2, 1, 3).reshape(r, wide)
    w = order(v, c, deep)[:rows, :cols]
    if g:
        w = w * np.repeat(order(block[offsets:offsets + 4 * r * g].view('<f4'), g, 1)[:rows], group, 1)[:, :cols]
    return w, block[:4 * rows].view('<f4') if flags else None


def store(w, offset, format, most, pack, deep):
    """(flags, pack, deep, group, bytes)"""
    rows, cols = w.shape
    deep = 32 if format == I4 else deep
    group = {I8: cols, I4: 32}.get(format, 0)
    r, c = up(rows, pack), up(cols, deep)
    blocks = lambda a, deep: a.reshape(r // pack, pack, a.shape[1] // deep, deep).transpose(0, 2, 1, 3)
    out = line(np.pad(offset, (0, r - rows)).astype('<f4')) if offset is not None else b''
    if group:
        g = -(-cols // group)
        w = np.pad(w.astype('f8'), ((0, 0), (0, g * group - cols))).reshape(rows, g, group)
        scale = (np.abs(w).max(2) / most).astype('f4').astype('f8')
        scale[scale == 0] = 1
        w = np.clip(np.rint(w / scale[:, :, None]), -most, most).reshape(rows, -1)[:, :cols]
        out += line(blocks(np.pad(scale.astype('<f4'), ((0, r - rows), (0, 0))), 1))
    w = blocks(np.pad(w, ((0, r - rows), (0, c - cols))), deep)
    if format == I4:
        w = w.astype('i1').reshape(-1, 32)
        w = (w[:, :16] & 15 | w[:, 16:] << 4).astype('u1')
    elif format == BF16:
        bits = np.ascontiguousarray(w, '<f4').view('<u4').astype('u8')
        w = ((bits + 0x7fff + (bits >> 16 & 1)) >> 16).astype('<u2')
    else:
        w = w.astype({F32: '<f4', F16: '<f2', I8: 'i1'}[format])
    return int(offset is not None), pack, deep, group, out + line(w)


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('old')
    a.add_argument('new')
    a.add_argument('--format', default='i8', choices=FORMATS)
    a.add_argument('--most', type=int, default=0)
    a.add_argument('--pack', type=int, default=4)
    a.add_argument('--deep', type=int, default=32)
    a.add_argument('--as', dest='other', action='append', default=[], metavar='FORMAT[/MOST]:PARTS')
    a = a.parse_args()
    largest = {I8: 127, I4: 7}
    usual = (FORMATS[a.format], a.most or largest.get(FORMATS[a.format], 0))
    other = []
    for x in a.other:
        kind, parts = x.split(':')
        kind, _, most = kind.partition('/')
        other.append((FORMATS[kind], int(most or largest.get(FORMATS[kind], 0)), parts.split(',')))

    data = np.memmap(a.old, 'u1', 'r')
    count = struct.unpack_from('<I', data, 24)[0]
    table = [list(ENTRY.unpack_from(data, 256 + i * 64)) for i in range(count)]
    at = up(256 + 64 * count, 64)
    with open(a.new, 'wb+') as f:
        f.seek(at)
        for e in table:
            name = e[0].rstrip(b'\0').decode()
            if name not in SMALL and matrix(name):
                format, most = usual
                for f_, m_, parts in other:
                    if any(p in name for p in parts):
                        format, most = f_, m_
                # only the loops for i8 know rows in fours of 32 columns; those for floats like eights
                pack, deep = (a.pack, a.deep) if format == I8 else (8, 1)
                e[2], e[5], e[6], e[7], block = store(*load(data, e), format, most, pack, deep)
                e[1] = format
            else:
                block = data[e[8]:e[8] + e[9]].tobytes()
            e[8:10] = at, len(block)
            f.write(block)
            at += len(block)
        head = bytearray(data[:256].tobytes())
        struct.pack_into('<Q', head, 16, at)
        f.seek(0)
        f.write(head + b''.join(ENTRY.pack(*e) for e in table))
        f.seek(16)
        crc = 0
        while part := f.read(1 << 20):
            crc = zlib.crc32(part, crc)
        f.seek(12)
        f.write(struct.pack('<I', crc))
    print(f'{a.new}: {at:,} bytes')


if __name__ == '__main__':
    main()
