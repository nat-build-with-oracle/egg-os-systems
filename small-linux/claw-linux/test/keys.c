// Is src/thai.h the Thai keyboard? Asks libxkbcommon, which reads the layouts of every Linux desktop: each key of the layout "us", without and with shift, and the same key in "th".
// Prints what "th" writes for ! to ~. Exit code 1 if one of ours is another
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>
#include "../src/thai.h"

int main(void)
{
    struct xkb_context *c = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *us = xkb_keymap_new_from_names(c, &(struct xkb_rule_names){ .rules = "evdev", .model = "pc105", .layout = "us" }, 0);
    struct xkb_keymap *th = xkb_keymap_new_from_names(c, &(struct xkb_rule_names){ .rules = "evdev", .model = "pc105", .layout = "th" }, 0);
    if (!us || !th) return fprintf(stderr, "no layouts\n"), 2;
    int seen = 0, bad = 0;
    char all[95][8] = { "" };
    for (xkb_keycode_t k = 10; k <= 61; k++)                   // the block of letters: 1 to /
        for (xkb_level_index_t level = 0; level < 2; level++) {
            const xkb_keysym_t *a, *b;
            if (xkb_keymap_key_get_syms_by_level(us, k, 0, level, &a) != 1 || xkb_keymap_key_get_syms_by_level(th, k, 0, level, &b) != 1) continue;
            const uint32_t from = xkb_keysym_to_utf32(*a);
            if (from <= ' ' || from > '~' || *all[from - '!']) continue;
            xkb_keysym_to_utf8(*b, all[from - '!'], 8), seen++;
            if (strcmp(all[from - '!'], kedmanee[from - '!'])) bad++, fprintf(stderr, "the key %c: th has %s, we have %s\n", (int)from, all[from - '!'], kedmanee[from - '!']);
        }
    for (int i = 0; i < 94; i++) printf("%s", all[i]);
    puts("");
    if (seen != 94) return fprintf(stderr, "only %d keys of 94\n", seen), 2;
    return bad != 0;
}
