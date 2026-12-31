#!/usr/bin/env python3
# Cuts Thai sentences into words with two cutters, for make-thai-words.c to learn from:
#   uv venv /tmp/cut && uv pip install --python /tmp/cut/bin/python 'pythainlp==5.4.1' onnxruntime numpy
#   /tmp/cut/bin/python tools/cut-thai.py CUTS SENTENCES...
# newmm looks into a dictionary (CC0) and cuts unknown names to pieces; deepcut is a small network (MIT) that has read news. A line may
# best end where both see a new word. deepcut is slow, 35 sentences a second: it gets the first 25000, and newmm alone decides the others.
#
# The table in src/core/thai-words.c was made from server/data/th/{sentence-collector,thsentences,Wannaphong}.txt of
# https://github.com/common-voice/common-voice at commit d932278097c36cfa59dba02834d1b20e1742356b: 63032 sentences, CC0.
import random
import sys
import unicodedata

from pythainlp.tokenize import word_tokenize

SLOW, AT_ONCE = 25000, 3000                                    # sentences for deepcut; letters that it gets in one piece


def begins(text, cutter):
    """For each character whether a word begins there."""
    marks, at = bytearray(len(text)), 0
    for word in word_tokenize(text, engine=cutter, join_broken_num=False):
        marks[at] = 1
        at += len(word)
    if at != len(text):
        sys.exit(f'{cutter} lost something of {text!r}')
    return marks


def main(target, *sources):
    sentences = []
    for name in sources:
        with open(name, encoding='utf-8') as f:
            for line in f:
                line = ' '.join(unicodedata.normalize('NFC', line).split()).strip('"“” ')
                sentences.append(line.replace('\u0e4d\u0e32', '\u0e33'))                  # sara am in two pieces
    random.Random(7).shuffle(sentences)
    sentences = [s for s in dict.fromkeys(sentences) if s and '\t' not in s]
    with open(target, 'w', encoding='utf-8') as f:
        part = []
        for i, sentence in enumerate(sentences):
            one = begins(sentence, 'newmm')
            if i >= SLOW:
                f.write(f'{sentence}\t{"".join("3" if a else "0" for a in one)}\n')
                continue
            part.append((sentence, one))
            if sum(len(s) for s, _ in part) > AT_ONCE or i + 1 in (SLOW, len(sentences)):
                two, at = begins('\n'.join(s for s, _ in part), 'deepcut'), 0
                for s, marks in part:
                    f.write(f'{s}\t{"".join(str(a | two[at + k] << 1) for k, a in enumerate(marks))}\n')
                    at += len(s) + 1
                part = []


if __name__ == '__main__':
    main(*sys.argv[1:])
