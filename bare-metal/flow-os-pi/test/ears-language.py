#!/usr/bin/env python3
"""The tool that makes the language file (tools/ears/make-words.py), with a small text of random tokens: against counting with plain
dictionaries, and against the sum of all probabilities. Then the one that finds the text in public collections (plain-text.py). Runs
in the tool box in a few seconds, where gcc also builds src/core/ears-words.c, which has to read the same file: python3 -B
/lab/test/ears-language.py. Elsewhere it needs numpy."""
import bz2
import collections
import ctypes
import importlib.util
import math
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import types
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', 'tools', 'ears')
spec = importlib.util.spec_from_file_location('make_words', os.path.join(TOOLS, 'make-words.py'))
make = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make)
TOKENS, START = 6, 6
failed = 0


def say(good, what):
    global failed
    failed += not good
    print('ok' if good else 'FAILED', what, flush=True)


def text(lines, seed):
    """Lines of tokens that do not follow each other by pure chance, each with the beginning before it."""
    rnd, out = random.Random(seed), []
    for _ in range(lines):
        out.append(START)
        for _ in range(rnd.randint(0, 12)):
            out.append(rnd.choice([1, 2, 3]) if out[-1] in (4, 5) else rnd.randint(0, TOKENS - 1))
    return np.array(out, '<u2')


class File:
    """Reads the bytes as FORMAT.md says it, one after the other."""

    def __init__(self, f):
        assert struct.unpack_from('<8s2IQ', f) == (b'word\r\n\x1a\n', 1, zlib.crc32(f[16:]), len(f))
        self.tokens, self.orders, self.crc, self.weight, self.bonus, _, *counts = struct.unpack_from('<3I2fI4I', f, 24)
        value, back = np.frombuffer(f, '<f4', 256, 64), np.frombuffer(f, '<f4', 256, 1088)
        at, self.p, self.back = 2112, {}, {}

        def part(kind, count):
            nonlocal at
            a = np.frombuffer(f, kind, count, at)
            at += -(-a.nbytes // 64) * 64
            return a
        before = [()]
        for n, count in enumerate(counts[:self.orders], 1):
            token = part('<u2', count) if n > 1 else range(count)
            histories = before if n == 1 else [h for h, a, b in zip(before, begin, begin[1:]) for _ in range(b - a)]
            grams = [(*(h if n > 1 else ()), int(t)) for h, t in zip(histories if n > 1 else [()] * count, token)]
            begin = part('<u4', count + 1) if n < self.orders else None
            self.p.update(zip(grams, value[part('u1', count)].tolist()))
            if n < self.orders:
                self.back.update(zip(grams, back[part('u1', count)].tolist()))
            before = grams
        assert at == len(f), 'something is left over'

    def ln(self, history, token):
        history = tuple(history[-(self.orders - 1):])
        less = 0
        while history + (token,) not in self.p:
            less += self.back.get(history, 0)
            history = history[1:]
        return self.p[history + (token,)] + less


def plain(t, least):
    """Absolute discounting with dictionaries: {n-gram: p}, and p of any token after any history."""
    lines, line = [], []
    for x in t.tolist():
        if x == START and line:
            lines.append(line)
            line = []
        line.append(x)
    lines.append(line)
    count = [collections.Counter(tuple(l[i:i + n]) for l in lines for i in range(len(l) - n + 1)) for n in (1, 2, 3, 4)]
    del count[0][(START,)]
    all_ = sum(count[0].values()) + 0.1 * (TOKENS + 1)
    known = {(x,): (count[0][(x,)] + 0.1) / all_ for x in range(TOKENS + 1)}
    off = {}
    for n in (2, 3, 4):
        c, l = count[n - 1], least[n - 2]
        one, two = (sum(v == k for v in c.values()) for k in (l, l + 1))
        off[n] = min(l - 1 + one / max(one + 2 * two, 1), l - 0.05)

    def p(gram):
        n = len(gram)
        if n == 1:
            return known[gram]
        c, h = count[n - 1], gram[:-1]
        after = {g: v for g, v in c.items() if g[:-1] == h and v >= least[n - 2]}
        total = sum(v for g, v in c.items() if g[:-1] == h)
        if not after:
            return p(gram[1:])
        sure = sum(v - off[n] for v in after.values()) / total
        return (after[gram] - off[n]) / total * (gram in after) + (1 - sure) * p(gram[1:]) if gram in after else (1 - sure) * p(gram[1:])
    return p


def public():
    """A page of a wiki with everything that has to go, and lines of the web; the second file ends in the middle."""
    long = 'กรุงเทพมหานครเป็นเมืองหลวงและนครที่มีประชากรมากที่สุดของประเทศไทย'
    page = ('<mediawiki><page><title>ก</title><revision><text bytes="9" xml:space="preserve">{{กล่อง|{{ใน}}|LONG}}\n'
            "'''LONG''' (อังกฤษ: Bangkok) [[ไฟล์:a.jpg|thumb|LONG [[ข]] ค]]เป็น&lt;ref b /&gt;[[เมือง|นคร]]ของ{{ก|{{ข}}|ค}}[[ไทย]]"
            '&lt;ref name="a"&gt;LONG&lt;/ref&gt; [http://a.b/c ดู]\n== LONG ==\n* LONG\n{| class="x"\n| LONG\nLONG\n|}\nสั้น\n'
            'Half of this line is English, กรุงเทพมหานครเป็นเมืองหลวง\n</text></revision></page>\n'
            '<page><text>#REDIRECT [[LONG]]</text></page>\n<page><text x="y">LONG &lt;b&gt;สอง&lt;/b&gt;</text></page></mediawiki>')
    with tempfile.TemporaryDirectory() as folder:
        def made(name, data, *options):
            open(f'{folder}/{name}', 'wb').write(data)
            command = [sys.executable, '-B', os.path.join(TOOLS, 'plain-text.py'), f'{folder}/{name}', f'{folder}/out.txt', *options]
            subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
            return open(f'{folder}/out.txt', encoding='utf-8').read().splitlines()
        got = made('wiki.xml.bz2', bz2.compress(page.replace('LONG', long).encode()))
        seen = [x.replace(long, '...') for x in got]
        say(seen == ['... เป็นนครของไทย ดู', '... สอง'], f'the articles of a wiki without its signs {seen}')
        some = f'- {long}\n{long}\nhttp://a.b {long} &quot;ก&quot;\nสั้น\n' + ''.join(f'{long} {i}\n' for i in range(20000))
        whole, cut = made('a.bz2', bz2.compress(some.encode())), made('b.bz2', bz2.compress(some.encode(), 1)[:-3000])
        say(whole[:3] == [long, f'{long} "ก', f'{long} 0'] and len(whole) == 20002, 'lines of the web')
        say(100 < len(cut) < len(whole) and cut == whole[:len(cut)], f'a file that was cut off gives its first part ({len(cut)} lines)')
        few = made('c.txt', some.encode(), '--least', '4', '--most', '1')
        say(few[:3] == [long, f'{long} "ก', 'สั้น'] and len(few) < 10000, 'short lines too if they are wanted, and not more than wanted')


def main():
    model = lambda t, least, limit, folder: (lambda m: (make.thin(m, limit), m)[1])(make.learn(t, TOKENS, least, folder))
    with tempfile.TemporaryDirectory() as folder:
        path = folder + '/words.bin'
        sys.stdout, screen = open(os.devnull, 'w'), sys.stdout             # what the tool says about its work
        worst = sums = far = 0
        count = gone = full = 0
        key = lambda gram: np.array([sum(x << 12 * i for i, x in enumerate(reversed(gram)))], np.uint64)
        grams = lambda m, n: [tuple(int(k) >> 12 * i & 4095 for i in range(n - 1, -1, -1)) for k in m.K[n]]
        for seed, least in ((1, [1, 1, 1]), (2, [1, 2, 2]), (3, [1, 2, 3])):
            t = text(60, seed)
            half = int(np.flatnonzero(t == START)[30])  # two texts, small pieces and parts: nothing may get lost where they meet
            make.CHUNK, make.PART = 37, (20, 70, 150)[seed - 1]
            m, p = model([t[:half], t[half:]], least, 0, folder), plain(t, least)
            for n in (1, 2, 3, 4):
                for gram, ln in zip(grams(m, n), m.P[n]):
                    worst, count = max(worst, abs(float(ln) - math.log(p(gram)))), count + 1
            for limit in (0, 0.003, 0.03):
                m = model([t], least, limit, folder)
                size = sum(map(len, m.K.values()))
                full = full if limit else size
                gone += full - size
                make.write(path, m, 77, 0.5, 1.5)
                f = File(open(path, 'rb').read())
                step = max(np.ptp(np.concatenate(list(x.values()))) for x in (m.P, {n: m.B[n] for n in range(1, f.orders)})) / 255
                for n in range(1, f.orders):
                    for h in grams(m, n) + [(START, 1, 9)[-n:], (3, 3, 3)[-n:]]:
                        all_ = [float(m.prob(n + 1, key((*h, x)))[0]) for x in range(TOKENS + 1)]
                        sums = max(sums, abs(sum(map(math.exp, all_)) - 1))
                        far = max(far, max(abs(f.ln(h, x) - all_[x]) for x in range(TOKENS + 1)) / step)
        first = open(path, 'rb').read()
        make.write(path, model([t], least, 0.03, folder), 77, 0.5, 1.5)
        same = first == open(path, 'rb').read()
        sys.stdout = screen
        say(worst < 1e-4 and count > 500, f'{count} n-grams have the probability that plain counting gives them (at most {worst:.0e} off)')
        say(sums < 1e-4 and gone > 50, f'after every history all tokens together have the probability 1 (at most {sums:.0e} off), '
            f'also when {gone} n-grams were left out')
        say(far <= 2.1, f'the file gives the same values, read byte by byte as FORMAT.md says it (at most {far:.1f} steps of its 256 off)')
        say(same and (f.tokens, f.crc, f.weight, f.bonus) == (TOKENS, 77, 0.5, 1.5), 'the same input gives the same bytes')

        # the tokens of a model file, and the reader in C
        letters = [b'', b' a', b'b', 'ก'.encode(), 'ข'.encode(), 'ค่ะ'.encode()]
        words, text_ = np.cumsum([0] + [len(x) for x in letters]).astype('<u4').tobytes(), b''.join(letters)
        head = bytearray(256 + 64 * 3 + 64 * 3)
        head[:8], head[24:28], head[96:100] = b'ears\r\n\x1a\n', struct.pack('<I', 3), struct.pack('<I', TOKENS)
        parts = (b'about', 5, b'hello'), (b'words', TOKENS + 1, words), (b'letters', len(text_), text_)
        for i, (name, columns, data) in enumerate(parts):
            struct.pack_into('<24s4I2HI2Q', head, 256 + 64 * i, name, 0, 0, 1, columns, 1, 1, 0, 448 + 64 * i, 64)
            head[448 + 64 * i:448 + 64 * i + len(data)] = data
        open(folder + '/m.ears', 'wb').write(head)
        tokens, crc = make.made_for(folder + '/m.ears')
        say((tokens, crc) == (TOKENS, zlib.crc32(words + text_)), 'it finds out for which tokens the file is')
        if shutil.which('gcc'):
            sys.stdout = open(os.devnull, 'w')
            size = make.write(path, model([t], least, 0, folder), crc, 0.5, 1.5)
            sys.stdout = screen
            source = os.path.join(HERE, '..', 'src', 'core', 'ears-words.c')
            subprocess.run(['gcc', '-O1', '-shared', '-fPIC', '-o', folder + '/words.so', source, '-lm'], check=True)
            c, where = ctypes.CDLL(folder + '/words.so'), ctypes.c_void_p
            c.words_size.restype, c.words_size.argtypes = ctypes.c_size_t, (where, ctypes.c_size_t, ctypes.c_int, ctypes.c_int)
            c.words_start.restype, c.words_start.argtypes = where, (where, where, ctypes.c_size_t, ctypes.c_int, ctypes.c_int)
            c.words_fit.restype, c.words_fit.argtypes = ctypes.c_bool, (where, ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p)
            room = np.zeros(size + 64, np.uint8)
            room = room[-room.ctypes.data % 64:][:size]
            room[:] = np.fromfile(path, np.uint8)
            need = c.words_size(room.ctypes.data, size, 10, 4)
            memory = np.zeros(need + 64, np.uint8)
            memory = memory[-memory.ctypes.data % 64:]
            w = need and c.words_start(memory.ctypes.data, room.ctypes.data, size, 10, 4)
            fits = bool(w) and c.words_fit(w, TOKENS, words, text_) and not c.words_fit(w, TOKENS, words, text_[::-1])
            say(fits, 'src/core/ears-words.c takes the file and knows its tokens')

    examples = {'0': 'ศูนย์', '10': 'สิบ', '11': 'สิบเอ็ด', '21': 'ยี่สิบเอ็ด', '101': 'หนึ่งร้อยเอ็ด',
                '1978': 'หนึ่งพันเก้าร้อยเจ็ดสิบแปด', '2,500,000': 'สองล้านห้าแสน',
                '3.14': 'สามจุดหนึ่งสี่', '12000001': 'สิบสองล้านหนึ่ง', '1000000': 'หนึ่งล้าน'}
    said = {k: make.spoken(make.re.match(r'[\d,.]+', k)) for k in examples}
    wrong = {k: v for k, v in said.items() if v != examples[k]}
    say(not wrong, f'numbers in words {wrong or ""}')
    ways = {'openthai': 'ปีหนึ่งพันเก้าร้อยเจ็ดสิบแปดสิ่งใหม่ๆต่างๆของ NHK Hello World',
            'edge': 'ปี หนึ่งพันเก้าร้อยเจ็ดสิบแปด สิ่งใหม่ ใหม่ ต่าง ต่างของ NHK Hello World',
            'pathumma': 'ปี 1978 สิ่งใหม่ ๆ ต่าง ๆ ของ nhk hello world'}
    for like, right in ways.items():
        got = []
        encode = lambda lines, num_threads: got.extend(lines) or [[1, 0, 2] for _ in lines]
        tokenizer = types.SimpleNamespace(vocab_size=lambda: 6, encode=encode)
        with tempfile.TemporaryDirectory() as folder:
            open(folder + '/t.txt', 'w', encoding='utf-8').write('ปี 1978, (สิ่งใหม่ ๆ) ต่างๆของ NHK  Hello-World!\nกัน\n')
            with open(folder + '/t.u16', 'wb') as f:
                make.tokens_of(folder + '/t.txt', tokenizer, like, f)
            said = np.fromfile(folder + '/t.u16', '<u2').tolist()
        say(got == [right, 'กัน'] and said == [6, 1, 2] * 2, f'a text in the way that {like} writes: {got[0]}')
    public()
    sys.exit(failed > 0)


if __name__ == '__main__':
    main()
