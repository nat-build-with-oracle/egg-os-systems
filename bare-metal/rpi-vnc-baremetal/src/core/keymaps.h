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

#define KEYMAPS 565
extern const char keymap_columns[][65];
extern const uint32_t keymap_symbols[];
extern const struct keymap keymaps[KEYMAPS];
