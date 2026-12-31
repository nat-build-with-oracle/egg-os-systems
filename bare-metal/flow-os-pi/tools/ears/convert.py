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
"""Makes the model file for the Pi (FORMAT.md) out of one of these speech models. The same input always gives the same bytes.

    convert.py MODEL FOLDER OUT.ears [--format i7] [--as f32:sub.out,ctc.score] [--ways ctc,transducer] [--layers 0,1,4]
               [--pack 8] [--deep 1]

MODEL: pathumma, openthai (OpenThai2.1 ASR Edge), edge (Typhoon ASR Edge), ane9, ane17. FOLDER: where get.sh has put the .nemo files; the
last two were trained with private recordings, nobody else has them.
Formats of the matrices (all else is always f32): i7 = whole numbers from -63 to 63, in a byte: with them the engine on the Pi is
fastest; i8 = -127 to 127; i4 = -8 to 7; f32, f16, bf16. Pathumma's join.enc, a small matrix, is f32 if nothing else is said: a few of
its inputs are so large that whole numbers leave little of the others. If pack and deep are not given, the matrices lie the way that the
engine's fast loops want them (src/core/ears-math.c).
"""
import argparse
import math
import os
import shutil
import struct
import tarfile
import tempfile
import zlib

import numpy as np
import sentencepiece
import torch
import yaml

from ears import (ALL, BF16, BYTES, CTC, ENTRY, F16, F32, HEAD, I4, I8, LINE, MAGIC, NUMBERS, OFFSET, TRANSDUCER, U32, VERSION,
                  blocks, names, shape, up)

# A format of the matrices: what the file calls it; the largest whole number; the rows and columns that lie together for the engine
KINDS = {'f32': (F32, 0, 8, 1), 'f16': (F16, 0, 8, 1), 'bf16': (BF16, 0, 8, 1),
         'i8': (I8, 127, 4, 32), 'i7': (I8, 63, 4, 32), 'i4': (I4, 8, 8, 32)}
SOURCES = {
    'edge': ('typhoon_asr_edge.nemo', 'Typhoon ASR Edge by SCB 10X / Typhoon (typhoon-ai/typhoon-asr-edge), CC-BY-SA-4.0. '
             'Changed: another file format, constant factors multiplied into the weights%s.'),
    'openthai': ('OpenThai2.1-ASR-Edge-20261205.nemo', 'Based on OpenThai2.1 ASR Edge made available by iApp Technology Co., Ltd. under '
                 'the OpenThai Community License 1.1 (iapp/OpenThai2.1-ASR-Edge-20261205). Modified by rpi-flow-baremetal: another file '
                 'format, constant factors multiplied into the weights%s.'),
    'pathumma': ('pathumma-stt-th-fastconformer-rnnt-large.nemo', 'Pathumma STT FastConformer-RNNT Large by NECTEC (nectec/Pathumma-stt-th-'
                 'fastconformer-rnnt-large), CC-BY-4.0. Changed: another file format, constant factors multiplied into the weights%s.'),
    'ane9': ('fast/fast9.pt', 'ane9: 9 of the 17 layers of Pathumma STT FastConformer-RNNT Large by NECTEC (CC-BY-4.0), trained again '
             'with a CTC head of our own. Trained with private recordings: this file stays where it is%s.'),
    'ane17': ('fast/fast17.pt', 'ane17ft: Pathumma STT FastConformer-RNNT Large by NECTEC (CC-BY-4.0), trained again with a CTC head '
              'of our own. Trained with private recordings: this file stays where it is%s.'),
}


def nemo(path, place='.'):
    """Settings, weights and tokenizer of a .nemo file, which is a tar. The weights stay in a file (in the folder "place", without a name),
    of which only the parts are in memory that are being worked on."""
    with tarfile.open(path) as tar:
        parts = {os.path.basename(m.name): m for m in tar.getmembers() if m.isfile()}
        part = lambda end: tar.extractfile(next(m for name, m in parts.items() if name.endswith(end)))
        settings = yaml.load(part('model_config.yaml').read(), Loader=getattr(yaml, 'CSafeLoader', yaml.SafeLoader))
        with tempfile.NamedTemporaryFile(dir=place) as f:
            shutil.copyfileobj(part('model_weights.ckpt'), f, 1 << 20)
            f.flush()
            weights = torch.load(f.name, map_location='cpu', weights_only=True, mmap=True)
        return settings, weights, sentencepiece.SentencePieceProcessor(model_proto=part('tokenizer.model').read())


def network(model, folder, place='.', ways=None, layers=None):
    """(numbers, tensors) of a source, all multiplied together that can be: "What is in the weights already" in FORMAT.md."""
    path, about = SOURCES[model]
    own = path.endswith('.pt')
    c, w, words = nemo(os.path.join(folder, SOURCES['pathumma'][0] if own else path), place)
    head, kept = None, list(range(c['encoder']['n_layers']))
    if own:
        checkpoint = torch.load(os.path.join(folder, path), map_location='cpu', weights_only=True)
        ears = {k: v for k, v in w.items() if k.startswith('preprocessor.')}
        w = ears | {'encoder.' + k: v for k, v in checkpoint['enc'].items()}
        head, kept = checkpoint['head'], list(range(len(checkpoint['keep'])))
    layers = kept if layers is None else layers
    e, f = c['encoder'], c['preprocessor']
    assert [e[k] for k in ('self_attention_model', 'xscaling', 'att_context_size', 'subsampling', 'subsampling_factor', 'conv_norm_type')
            ] == ['rel_pos', True, [-1, -1], 'dw_striding', 8, 'batch_norm']
    assert (f['normalize'], f['window'], f['frame_splicing']) == ('per_feature', 'hann', 1)
    have = (CTC if own or 'ctc_decoder.decoder_layers.0.weight' in w else 0) | (0 if own else TRANSDUCER)
    d, heads = e['d_model'], e['n_heads']
    window = w['preprocessor.featurizer.window']
    n = dict(rate=f['sample_rate'], window=len(window), hop=round(f['window_stride'] * f['sample_rate']), fft=f['n_fft'],
             mels=f['features'], emphasis=0.97, guard=2.0 ** -24, spread=1e-5, channels=e['subsampling_conv_channels'], width=d,
             heads=heads, layers=len(layers), inner=d * e['ff_expansion_factor'], taps=e['conv_kernel_size'], left=ALL, right=ALL,
             tokens=words.vocab_size(), ways=ways or have, blocks=checkpoint['n'] if own else 0, memory=0, join=0, steps=0, most=0,
             name=model, about=about % (
                 '' if layers == kept else f'; only its layers {", ".join(map(str, layers))}'))
    assert n['ways'] & ~have == 0, 'the model has no such way'
    t = {}

    side = (n['fft'] - len(window)) // 2
    t['window'] = torch.nn.functional.pad(window, (side, n['fft'] - len(window) - side))[None]
    t['bands'] = w['preprocessor.featurizer.fb'][0]
    p = 'encoder.pre_encode.'
    for name, i in ('sub.0', 0), ('sub.1', 2), ('sub.3', 5):
        t[name] = torch.cat([w[f'{p}conv.{i}.weight'].flatten(1).T, w[f'{p}conv.{i}.bias'][None]])
    for name, i in ('sub.2', 3), ('sub.4', 6):
        t[name] = w[f'{p}conv.{i}.weight'].flatten(1), w[f'{p}conv.{i}.bias']
    out = w[p + 'out.weight']                  # its columns: channels outside, bands inside. Turned around, as the frames lie in memory
    t['sub.out'] = out.view(d, n['channels'], -1).transpose(1, 2).flatten(1) * math.sqrt(d), w[p + 'out.bias'] * math.sqrt(d)

    def batch_norm(weights, name):                             # gains and offsets with the averages of the training
        gain = weights[name + '.weight'] / torch.sqrt(weights[name + '.running_var'] + 1e-5)
        return gain, weights[name + '.bias'] - weights[name + '.running_mean'] * gain

    def deep(weights, name, norm=None):
        taps, offset = weights[name + '.weight'][:, 0].T, weights[name + '.bias']
        if norm:
            gain, add = batch_norm(weights, norm)
            taps, offset = taps * gain, offset * gain + add
        return torch.cat([taps, offset[None]])

    for i, source in enumerate(layers):
        l, s = f'{i:02d}.', f'encoder.layers.{source}.'
        norm = lambda name: torch.stack([w[s + name + '.weight'], w[s + name + '.bias']])
        matrix = lambda name, by=1.0: (w[s + name + '.weight'].flatten(1) * by, w[s + name + '.bias'] * by)
        for half, name in ('ff1', 'feed_forward1'), ('ff2', 'feed_forward2'):
            t[l + half + '.norm'] = norm('norm_' + name)
            t[l + half + '.in'] = matrix(name + '.linear1')
            t[l + half + '.out'] = matrix(name + '.linear2', 0.5)
        t[l + 'att.norm'] = norm('norm_self_att')
        root = 1 / math.sqrt(d // heads)
        t[l + 'att.q'] = matrix('self_attn.linear_q', root)
        t[l + 'att.k'] = matrix('self_attn.linear_k')
        t[l + 'att.v'] = matrix('self_attn.linear_v')
        t[l + 'att.pos'] = w[s + 'self_attn.linear_pos.weight'], None
        t[l + 'att.uv'] = torch.stack([w[s + 'self_attn.pos_bias_u'].flatten(), w[s + 'self_attn.pos_bias_v'].flatten()]) * root
        t[l + 'att.out'] = matrix('self_attn.linear_out')
        t[l + 'conv.norm'] = norm('norm_conv')
        t[l + 'conv.in'] = matrix('conv.pointwise_conv1')
        t[l + 'conv.deep'] = deep(w, s + 'conv.depthwise_conv', s + 'conv.batch_norm')
        t[l + 'conv.out'] = matrix('conv.pointwise_conv2')
        t[l + 'norm'] = norm('norm_out')

    if own:                                                    # the first batch norm of the head goes into the last norm of the encoder
        gain, add = batch_norm(head, 'inn')
        last = f'{len(layers) - 1:02d}.norm'
        t[last] = torch.stack([t[last][0] * gain, t[last][1] * gain + add])
        for i in range(n['blocks']):
            gain, add = batch_norm(head, f'b.{i}.bn')
            m = head[f'b.{i}.p1.weight'].flatten(1)
            t[f'ctc.{i}.in'] = m * gain, m @ add + head[f'b.{i}.p1.bias']
            t[f'ctc.{i}.deep'] = deep(head, f'b.{i}.dw')
            t[f'ctc.{i}.out'] = head[f'b.{i}.p2.weight'].flatten(1), head[f'b.{i}.p2.bias']
        t['ctc.score'] = head['out.weight'].flatten(1), head['out.bias']
    elif n['ways'] & CTC:
        t['ctc.score'] = w['ctc_decoder.decoder_layers.0.weight'].flatten(1), w['ctc_decoder.decoder_layers.0.bias']
    if n['ways'] & TRANSDUCER:
        g = 'decoder.prediction.'
        t['pred.embed'] = w[g + 'embed.weight'], None
        n['memory'] = t['pred.embed'][0].shape[1]
        assert not t['pred.embed'][0][n['tokens']].any(), 'the start has numbers of its own'
        t['pred.x'] = w[g + 'dec_rnn.lstm.weight_ih_l0'], w[g + 'dec_rnn.lstm.bias_ih_l0'] + w[g + 'dec_rnn.lstm.bias_hh_l0']
        t['pred.h'] = w[g + 'dec_rnn.lstm.weight_hh_l0'], None
        t['join.enc'] = w['joint.enc.weight'], w['joint.enc.bias'] + w['joint.pred.bias']
        t['join.pred'] = w['joint.pred.weight'], None
        t['join.score'] = w['joint.joint_net.2.weight'], w['joint.joint_net.2.bias']
        n.update(join=len(t['join.enc'][0]), most=10, steps=c['model_defaults'].get('num_tdt_durations', 0))
        assert n['steps'] in (0, 5) and len(t['join.score'][0]) == n['tokens'] + 1 + n['steps']

    # A token's text: "▁" is a space; those that only steer are empty
    silent = lambda i: words.is_control(i) or words.is_unknown(i)
    n['words'] = ['' if silent(i) else words.id_to_piece(i).replace('▁', ' ') for i in range(n['tokens'])]
    return n, t


# --------------------------------------------------------------------------------------------------------- from numbers to bytes

def packed(name, values, format, most=0, pack=1, deep=1):
    """One tensor as (entry without its place, bytes)."""
    w, offset = values if isinstance(values, tuple) else (values, None)
    w = np.asarray(w)
    rows, cols = w.shape
    if format == I4:
        deep = 32
    group = {I8: cols, I4: 32}.get(format, 0)
    flags = OFFSET if offset is not None else 0
    a, b, size, r, c, g = shape(format, flags, rows, cols, pack, deep, group)
    line = lambda x: x.tobytes().ljust(up(x.nbytes, LINE), b'\0')
    out = b''
    if flags:
        out += line(np.pad(np.asarray(offset, '<f4'), (0, r - rows)))
    if format in (I8, I4):
        w, scale = whole(np.asarray(w, np.float64), group, most)
        out += line(blocks(np.pad(scale.astype('<f4'), ((0, r - rows), (0, 0))), pack, 1))
    w = blocks(np.pad(w, ((0, r - rows), (0, c - cols))), pack, deep)
    if format == I4:
        w = w.astype(np.int8).reshape(-1, 32)
        w = (w[:, :16] & 15 | w[:, 16:] << 4).astype(np.uint8)
    elif format == BF16:
        w = near_bf16(w)
    else:
        w = w.astype({F32: '<f4', F16: '<f2', I8: 'i1', BYTES: 'u1', U32: '<u4'}[format])
    out += line(w)
    assert len(out) == a + b + size, name
    return (name.encode(), format, flags, rows, cols, pack, deep, group), out


def near_bf16(w):
    """The upper half of a float32, rounded to the nearest, to even when both are as near."""
    bits = np.ascontiguousarray(w, '<f4').view('<u4').astype(np.uint64)
    return ((bits + 0x7fff + (bits >> 16 & 1)) >> 16).astype('<u2')


def whole(w, group, most):
    """Whole numbers from -most to most, and for each "group" of columns of a row the scale that makes the old numbers of them again.
    8 means -8 to 7: there the largest number of a group becomes -8 and its scale gets the other sign if need be, so all sixteen
    values are used."""
    rows, cols = w.shape
    g = -(-cols // group)
    w = np.pad(w, ((0, 0), (0, g * group - cols))).reshape(rows, g, group)
    largest = np.take_along_axis(w, np.abs(w).argmax(2)[:, :, None], 2)[:, :, 0]
    scale = (largest / -8 if most == 8 else np.abs(largest) / most).astype(np.float32).astype(np.float64)
    scale[scale == 0] = 1
    q = np.clip(np.rint(w / scale[:, :, None]), -most, 7 if most == 8 else most)
    return q.reshape(rows, -1)[:, :cols], scale


def write(path, n, tensors, choose):
    """choose(name, rows, columns) -> (format, largest whole number, pack, deep) for every matrix. One tensor after the other goes to the
    file, so that little more memory is needed than for the weights themselves."""
    letters = [word.encode() for word in n['words']]
    words = np.concatenate([[0], np.cumsum([len(x) for x in letters])]).astype('<u4')
    row = lambda b: np.frombuffer(b, np.uint8)[None]
    special = {'about': (row(n['about'].encode()), BYTES), 'words': (words[None], U32), 'letters': (row(b''.join(letters)), BYTES)}
    expected, entries = list(names(n)), []
    at = up(HEAD + len(expected) * ENTRY.size, LINE)
    with open(path, 'wb+') as f:
        f.seek(at)
        for name, rows, cols, allowed, offset in expected:
            if name in special:
                entry, data = packed(name, *special[name])
            else:
                entry, data = packed(name, tensors[name], *(choose(name, rows, cols) if len(allowed) > 1 else (F32,)))
                assert entry[3:5] == (rows, cols) and entry[1] in allowed and bool(entry[2]) == offset, (name, entry, rows, cols)
            entries.append(ENTRY.pack(*entry, at, len(data)))
            f.write(data)
            at += len(data)
        numbers = struct.pack('<' + ''.join(f for _, f in NUMBERS), *(n[name] for name, _ in NUMBERS)).ljust(96, b'\0')
        f.seek(0)
        f.write(MAGIC + struct.pack('<2IQ2I', VERSION, 0, at, len(entries), HEAD))
        f.write(numbers + n['name'].encode().ljust(64, b'\0') + bytes(64) + b''.join(entries))
        f.seek(16)
        crc = 0
        while part := f.read(1 << 20):
            crc = zlib.crc32(part, crc)
        f.seek(12)
        f.write(struct.pack('<I', crc))
    return at


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('model', choices=SOURCES)
    a.add_argument('folder')
    a.add_argument('out')
    a.add_argument('--format', default='i7', choices=KINDS)
    a.add_argument('--as', dest='other', action='append', default=[], metavar='FORMAT:PART,PART',
                   help='another format for matrices with such parts in their names')
    a.add_argument('--ways', help='ctc, transducer or both; if nothing is given, all that the model has')
    a.add_argument('--layers', help='only these layers of the encoder')
    a.add_argument('--pack', type=int, help='so many rows lie together')
    a.add_argument('--deep', type=int, help='so many columns of each row lie together')
    a = a.parse_args()
    ways = sum({'ctc': CTC, 'transducer': TRANSDUCER}[x] for x in a.ways.split(',')) if a.ways else None
    layers = [int(x) for x in a.layers.split(',')] if a.layers else None
    n, tensors = network(a.model, a.folder, os.path.dirname(os.path.abspath(a.out)), ways, layers)
    other = [(kind, parts.split(',')) for kind, parts in (x.split(':') for x in a.other)]
    if a.model == 'pathumma' and a.format[0] == 'i':
        other.append(('f32', ['join.enc']))

    def choose(name, rows, cols):
        format, most, pack, deep = KINDS[next((kind for kind, parts in other if any(p in name for p in parts)), a.format)]
        return format, most, a.pack or pack, a.deep or deep
    n['name'] = f'{a.model} {a.format}'
    print(f'{a.out}: {write(a.out, n, tensors, choose):,} bytes')


if __name__ == '__main__':
    main()
