#!/usr/bin/env python3
# Writes keymaps.c and keymaps.h: which keysym each key of a USB keyboard gives, in every layout of xkeyboard-config. It asks
# libxkbcommon itself and runs in the tool box, which has both: tools/make-keymaps.py src/core
import ctypes
import subprocess
import sys
import textwrap
from ctypes import c_char_p, c_int, c_uint32, c_void_p

LAYOUTS = '/usr/share/X11/xkb/rules/evdev.lst'
LICENCE = '/usr/share/doc/xkb-data/copyright'
WIDTH = 130

# The Linux key code of each usage on HID page 7, 0 for "unknown". From hid_keyboard[] in drivers/hid/hid-input.c of Linux 6.18
# (GPL-2.0-or-later)
KEY_CODES = [
    0, 0, 0, 0, 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44, 2, 3,
    4, 5, 6, 7, 8, 9, 10, 11, 28, 1, 14, 15, 57, 12, 13, 26, 27, 43, 43, 39, 40, 41, 51, 52, 53, 58, 59, 60, 61, 62, 63, 64,
    65, 66, 67, 68, 87, 88, 99, 70, 119, 110, 102, 104, 111, 107, 109, 106, 105, 108, 103, 69, 98, 55, 74, 78, 96, 79, 80, 81,
    75, 76, 77, 71, 72, 73, 82, 83, 86, 127, 116, 117, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 134, 138,
    130, 132, 128, 129, 131, 137, 133, 135, 136, 113, 115, 114, 0, 0, 0, 121, 0, 89, 93, 124, 92, 94, 95, 0, 0, 0,
    122, 123, 90, 91, 85, 0, 0, 0, 0, 0, 0, 0, 111, *[0] * 25, 179, 180, *[0] * 32, 111, *[0] * 7,
    29, 42, 56, 125, 97, 54, 100, 126, 164, 166, 165, 163, 161, 115, 114, 113, 150, 158, 159, 128, 136, 177, 178, 176, 142, 152,
    173, 140, 0, 0, 0, 0]
KEYS = [usage for usage in range(256) if KEY_CODES[usage]]

# Shift, Caps Lock, Ctrl, Alt, Num Lock and AltGr as libxkbcommon counts modifiers; bit n of a column stands for the n-th of them
MODIFIERS = [1, 2, 4, 8, 16, 128]
COLUMNS = [sum(m for n, m in enumerate(MODIFIERS) if column >> n & 1) for column in range(64)]

# A layout with QWERTY, one with QWERTZ and one with AZERTY: phonetic layouts have their letters where the first of two has them
FIRSTS = [('us', ''), ('de', ''), ('fr', '')]

HEADER = '''\
// Keyboard layouts as tables. Made by tools/make-keymaps.py, together with keymaps.c: do not edit.
#pragma once
#include <stdint.h>

enum { SHIFT = 1, CAPS = 2, CTRL = 4, ALT = 8, NUM = 16, ALTGR = 32 };          // what is on: the sum is a column

struct keymap_key {
    uint8_t usage;                  // on HID page 7
    uint8_t columns;                // the row of keymap_columns: which of its symbols, "0" to "9", the key gives in each column
    uint16_t symbols;               // where its symbols begin in keymap_symbols
};

// A key is in the list up to four times: for the layout alone or as the first of two, then for the layout as the second of two,
// behind one with QWERTY, behind one with QWERTZ, behind one with AZERTY. The last one is also for the cases that are missing
struct keymap {
    const char *name;
    const struct keymap *like;      // a key that is not in the list is as in that one; NULL: as in keymaps[0], common to all
    const struct keymap_key *keys;  // sorted by usage
    int count;
    int letters;                    // 1 as on QWERTY, 2 as on QWERTZ, 3 as on AZERTY: phonetic layouts behind it do the same
};

#define KEYMAPS %d
extern const char keymap_columns[][65];
extern const uint32_t keymap_symbols[];
extern const struct keymap keymaps[KEYMAPS];
'''

xkb = ctypes.CDLL('libxkbcommon.so.0')


def function(name, result, *arguments):
    f = getattr(xkb, name)
    f.restype, f.argtypes = result, arguments
    return f


class Names(ctypes.Structure):
    _fields_ = [(field, c_char_p) for field in ('rules', 'model', 'layout', 'variant', 'options')]


context_new = function('xkb_context_new', c_void_p, c_int)
set_log_level = function('xkb_context_set_log_level', None, c_void_p, c_int)
keymap_new = function('xkb_keymap_new_from_names', c_void_p, c_void_p, ctypes.POINTER(Names), c_int)
keymap_free = function('xkb_keymap_unref', None, c_void_p)
layouts_of_key = function('xkb_keymap_num_layouts_for_key', c_uint32, c_void_p, c_uint32)
state_new = function('xkb_state_new', c_void_p, c_void_p)
state_free = function('xkb_state_unref', None, c_void_p)
state_set = function('xkb_state_update_mask', c_int, c_void_p, *[c_uint32] * 6)
keysym = function('xkb_state_key_get_one_sym', c_uint32, c_void_p, c_uint32)


def ask(context, layout, variant, place):
    """For each key its keysyms in all columns, place 1: only the keys of the second of two layouts. None: no such layout"""
    names = Names(b'evdev', b'pc105', layout.encode(), variant.encode(), b'')
    keymap = keymap_new(context, ctypes.byref(names), 0)
    if not keymap:
        return None
    state = state_new(keymap)
    rows = {usage: [] for usage in KEYS if layouts_of_key(keymap, KEY_CODES[usage] + 8) > place}
    for modifiers in COLUMNS:
        state_set(state, modifiers, 0, 0, 0, 0, place)
        for usage, row in rows.items():
            row.append(keysym(state, KEY_CODES[usage] + 8))
    state_free(state)
    keymap_free(keymap)
    return {usage: tuple(row) for usage, row in rows.items()}


def listed():
    """(layout, variant) of the whole list, first the layouts alone"""
    layouts, variants, part = [], [], ''
    for words in map(str.split, open(LAYOUTS, encoding='utf-8')):
        if words[:1] == ['!']:
            part = words[1]
        elif words and part == 'layout':
            layouts.append((words[0], ''))
        elif words and part == 'variant':
            variants.append((words[1].rstrip(':'), words[0]))
    return layouts + variants


def beyond_us(symbol):
    """Keys that need more than our six modifiers: a fifth level, a latch or a lock of another level, another group"""
    return 0xfe01 <= symbol <= 0xfe1f and symbol != 0xfe03 or symbol in (0xffe6, 0xff7e)


def behind(context, first, second):
    """The keys of the second layout, as (name, variant), behind the first one"""
    return ask(context, f'{first[0]},{second[0]}', f'{first[1]},{second[1]}', 1)


def read_layouts():
    """name: {usage: rows}, with up to four rows for the cases that keymaps.h names; and name: letters. What all layouts have in
    common comes first and has no name"""
    context = context_new(0)
    set_log_level(context, 10)
    phonetic = [behind(context, first, ('ru', 'phonetic')) for first in FIRSTS]
    common, keymaps, letters, left_out = {}, {'': {}}, {'': 0}, []
    for layout, variant in listed():
        name = f'{layout}({variant})' if variant else layout
        alone = ask(context, layout, variant, 0)
        if alone is None or any(beyond_us(symbol) for row in alone.values() for symbol in row):
            left_out.append(name)
            continue
        cases = [alone] + [behind(context, first, (layout, variant)) for first in FIRSTS]
        others = {usage: alone.get(usage) for usage in KEYS if usage not in cases[1]}
        if any(common.setdefault(usage, row) != row for usage, row in others.items()):
            left_out.append(name)
            continue
        keymaps[name] = {usage: without_end([case[usage] for case in cases]) for usage in sorted(cases[1])}
        letters[name] = 1 + phonetic.index(behind(context, (layout, variant), ('ru', 'phonetic')))
    keymaps[''] = {usage: (row,) for usage, row in sorted(common.items()) if row}
    return keymaps, letters, left_out


def without_end(rows):
    """... that only repeats the row before"""
    while len(rows) > 1 and rows[-1] == rows[-2]:
        rows.pop()
    return tuple(rows)


def nearest(name, keymaps):
    """The one before it in the table that has the most keys in common, and the keys that are not as there"""
    keys, best = keymaps[name], (None, keymaps[name])
    for other in keymaps:
        if other == name:
            break
        if other and keymaps[other].keys() <= keys.keys():
            rest = {usage: rows for usage, rows in keys.items() if keymaps[other].get(usage) != rows}
            if len(rest) < len(best[1]):
                best = other, rest
    return best


def share(lists):
    """One long list with all the lists in it, and where each of them begins"""
    pool, start = b'', {}
    for symbols in sorted(lists, key=lambda s: (-len(s), s)):
        data = b''.join(symbol.to_bytes(4, 'big') for symbol in symbols)
        at = pool.find(data)
        while at % 4 and at >= 0:
            at = pool.find(data, at + 1)
        if at < 0:
            at = len(pool)
            pool += data
        start[symbols] = at // 4
    return [int.from_bytes(pool[i:i + 4], 'big') for i in range(0, len(pool), 4)], start


def fill(items):
    lines = ['    ']
    for item in items:
        if len(lines[-1] + item) > WIDTH:
            lines.append('    ')
        lines[-1] += item
    return '\n'.join(lines)


def head(left_out):
    versions = subprocess.run(['dpkg-query', '-W', '-f', '${Package} ${Version}, ', 'xkb-data', 'libxkbcommon0'],
                              capture_output=True, check=True, text=True).stdout.rstrip(', ')
    licence = open(LICENCE, encoding='utf-8').read().split('following licenses:\n', 1)[1].strip()
    about = [
        f'Keyboard layouts as tables. Made by tools/make-keymaps.py from Debian\'s {versions}: do not edit.',
        '',
        'In here: the layouts of rules/evdev.lst, also with their variants, like de(nodeadkeys). Not in here, because they need '
        'a file that does not exist, or more than Shift, Caps Lock, AltGr and Num Lock (a fifth level, keys that hold a level '
        'until the next one, a Num Lock that is something else): ' + ', '.join(left_out) +
        '. Nor what stands in evdev.extras.xml only.',
        '',
        'The layouts are those of xkeyboard-config. What was changed: libxkbcommon has worked out which symbol each key gives, '
        'and only that is here. Their licence:',
        '']
    lines = [line for part in about for line in textwrap.wrap(part, WIDTH - 3) or ['']] + licence.split('\n')
    return ''.join(f'// {line}'.rstrip() + '\n' for line in lines)


def source(keymaps, letters, left_out):
    like, keys = {}, {}
    for name in keymaps:
        like[name], keys[name] = nearest(name, keymaps)
    symbols, start = share({tuple(dict.fromkeys(row)) for part in keys.values() for rows in part.values() for row in rows})
    columns, key_lists, table, count = {}, [], [], 0
    for name, part in keys.items():
        entries = []
        for usage, rows in part.items():
            for row in rows:
                own = tuple(dict.fromkeys(row))
                which = columns.setdefault(''.join(str(own.index(symbol)) for symbol in row), len(columns))
                entries.append(f'{{{usage},{which},{start[own]}}},')
        key_lists.append(f'    // {name or "in all layouts"}{", like " + like[name] if like[name] else ""}\n')
        key_lists.append(fill(entries) + '\n' if entries else '')
        table.append(f'    {{"{name}", {f"&keymaps[{list(keymaps).index(like[name])}]" if like[name] else 0}, keys + {count}, '
                     f'{len(entries)}, {letters[name]}}},\n')
        count += len(entries)
    assert {len(row) for row in columns} == {64} and len(columns) <= 256 and len(symbols) <= 65536
    return (head(left_out) + '#include "keymaps.h"\n\nconst char keymap_columns[][65] = {\n' +
            ''.join(f'    "{row}",\n' for row in columns) + '};\n\nconst uint32_t keymap_symbols[] = {\n' +
            fill([f'0x{symbol:x},' for symbol in symbols]) + '\n};\n\nstatic const struct keymap_key keys[] = {\n' +
            ''.join(key_lists) + '};\n\nconst struct keymap keymaps[KEYMAPS] = {\n' + ''.join(table) + '};\n')


def main():
    keymaps, letters, left_out = read_layouts()
    with open(sys.argv[1] + '/keymaps.h', 'w', encoding='utf-8') as f:
        f.write(HEADER % len(keymaps))
    with open(sys.argv[1] + '/keymaps.c', 'w', encoding='utf-8') as f:
        f.write(source(keymaps, letters, left_out))
    print(f'{len(keymaps) - 1} layouts; left out: {", ".join(left_out)}')


main()
