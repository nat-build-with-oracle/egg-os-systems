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
"""Writes down what ears.py makes of a few phrases, step after step, for the test of src/core/ears.c. FORMAT.md describes the files.

    golden.py MODEL.ears FOLDER [--whole] SOUND.wav...       --whole: the inputs of the i8 matrices are whole numbers too ("i8x8")
"""
import os
import struct
import sys
import zlib

import numpy as np
import torch

import ears
from convert import packed
from ears import BYTES, ENTRY, F32, HEAD, LINE, U32, up

I16 = 7


def write(path, entries):
    at, table, body = up(HEAD + len(entries) * ENTRY.size, LINE), b'', b''
    for name, values, format in entries:
        if format == I16:
            entry, data = (name.encode(), I16, 0, 1, len(values), 1, 1, 0), values.astype('<i2').tobytes()
            data = data.ljust(up(len(data), LINE), b'\0')
        else:
            entry, data = packed(name, values, format)
        table += ENTRY.pack(*entry, at, len(data))
        body += data
        at += len(data)
    rest = struct.pack('<Q2I', at, len(entries), HEAD) + bytes(HEAD - 32) + table + body
    with open(path, 'wb') as f:
        f.write(b'gold\r\n\x1a\n' + struct.pack('<2I', ears.VERSION, zlib.crc32(rest)) + rest)
    return at


def golden(model, pcm, everything):
    entries = [('pcm', pcm, I16)]

    def see(name, x):
        if name == 'best':
            entries.append((name, np.array([x]), U32))
        elif name == 'trace':
            entries.append((name, np.array(x), U32))
        elif everything or name in ('mel', 'sub', 'scores') or name.startswith(('ctc.', 'join.')) or name.isdigit():
            entries.append((name, x.numpy(), F32))

    with torch.inference_mode():
        x = model.encode(model.mel(pcm, see), see)
        for way, bit in (model.ctc, ears.CTC), (model.transducer, ears.TRANSDUCER):
            if model.n['ways'] & bit:
                tokens = way(x, see)
                text = model.text(tokens)
                entries.append(('tokens', np.array(tokens, np.uint32).reshape(1, -1), U32))
                entries.append(('text', np.frombuffer(text.encode(), np.uint8)[None], BYTES))
    return entries, text


def main():
    whole = '--whole' in sys.argv
    path, folder, *sounds = [a for a in sys.argv[1:] if a != '--whole']
    torch.set_num_threads(1)                    # sums in the same order each time
    model = ears.Ears(path, whole)
    os.makedirs(folder, exist_ok=True)
    for i, sound in enumerate(sounds):
        pcm = ears.sound(sound)
        entries, text = golden(model, pcm, i == 0)
        size = write(f'{folder}/{i:02d}.gold', entries)
        print(f'{folder}/{i:02d}.gold {len(pcm) / 16000:5.2f} s, {len(entries)} entries, {size:,} bytes: {text}')


if __name__ == '__main__':
    main()
