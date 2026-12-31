#!/usr/bin/env python3
"""Thai text out of public collections, for make-words.py: a paragraph in each line, without what belongs to the web and the wiki.

    plain-text.py IN OUT.txt [--least 40] [--most 900]

IN: a dump of the Thai Wikipedia (thwiki-...-pages-articles.xml.bz2), or a file with a sentence in each line, like CC-100 and
OpenSubtitles; also .gz, .bz2 and .xz, and a file that was cut off somewhere. Lines shorter than --least letters are left out, and those
that are not mostly Thai. Stops after --most million bytes. Works through the file from the beginning and needs little memory.
"""
import argparse
import bz2
import gzip
import html
import lzma
import os
import re
import unicodedata

THAI = re.compile('[\u0e01-\u0e59]')


def lines(path):
    opened = {'.gz': gzip.open, '.bz2': bz2.open, '.xz': lzma.open}.get(os.path.splitext(path)[1], open)
    with opened(path, 'rt', encoding='utf-8', errors='replace') as f:
        try:
            yield from f
        except EOFError:                        # only the first part of a large file was fetched
            pass


def articles(source):
    """The text of each article of a dump, without the wiki's own signs."""
    page = None
    for line in source:
        if '<text' in line:
            page, line = [], line[line.index('>', line.index('<text')) + 1:]
        if page is None:
            continue
        page.append(line)
        if '</text>' in line:
            text, page = ''.join(page).replace('</text>', ''), None
            yield article(text)


def article(t):
    t = html.unescape(t)
    t = re.sub(r'<!--.*?-->', '', t, flags=re.S)
    t = re.sub(r'<ref.*?</ref>', '', re.sub(r'<ref[^>/]*/>', '', t), flags=re.S)
    t = re.sub(r'<(math|gallery|timeline|code|syntaxhighlight|score).*?</\1>', '', t, flags=re.S)
    for _ in range(4):                          # templates stand in templates
        t, found = re.subn(r'\{\{[^{}]*\}\}', '', t)
        if not found:
            break
    t = re.sub(r'\{\|.*?\|\}', '', t, flags=re.S)
    t = re.sub(r'\[\[(?:ไฟล์|ภาพ|File|Image|หมวดหมู่|Category)[^\[\]]*(?:\[\[[^\[\]]*\]\][^\[\]]*)*\]\]', '', t)
    t = re.sub(r'\[\[([^\[\]]*)\]\]', r'\1', re.sub(r'\[\[[^\[\]|]*\|([^\[\]]*)\]\]', r'\1', t))
    t = re.sub(r'\[https?://\S+ ?([^\]]*)\]', r'\1', t)
    return re.sub(r"'{2,}", '', re.sub(r'<[^>]+>', '', re.sub(r'https?://\S+', '', t)))


def paragraphs(path, least):
    if '.xml' in os.path.basename(path):
        for text in articles(lines(path)):
            for p in map(str.strip, text.split('\n')):
                if len(p) >= least and p[0] not in '=*#|!{}:;' and '\ufffd' not in p:      # no headings, lists, tables, #REDIRECT
                    yield re.sub(r'\([^()]*\)', '', p)
    else:
        for line in lines(path):
            if '\ufffd' not in line:
                yield re.sub(r'<[^>]*>|\{[^}]*\}|https?://\S+', ' ', html.unescape(line))


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('old', metavar='IN')
    a.add_argument('new', metavar='OUT.txt')
    a.add_argument('--least', type=int, default=40)
    a.add_argument('--most', type=int, default=900)
    a = a.parse_args()
    size, count, last = 0, 0, ''
    with open(a.new, 'w', encoding='utf-8') as f:
        for p in paragraphs(a.old, a.least):
            p = unicodedata.normalize('NFC', ' '.join(p.split())).strip(' -\u2022*#"')
            if len(p) < a.least or p == last or len(THAI.findall(p)) < 0.6 * len(p.replace(' ', '')):
                continue
            last = p
            f.write(p + '\n')
            size, count = size + len(p.encode()) + 1, count + 1
            if size > a.most * 1_000_000:
                break
    print(f'{a.new}: {size:,} bytes, {count:,} lines')


if __name__ == '__main__':
    main()
