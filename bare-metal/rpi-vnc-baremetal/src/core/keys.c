// From what USB keyboards say (which keys are down) to what VNC wants (keysyms of X11, down and up). It follows XKB, the keyboard
// logic of a Linux desktop, with its layouts in keymaps.c.
#include "core.h"
#include "keymaps.h"
#include <string.h>
#include <strings.h>

#define TOO_MANY_KEYS 0x01                                     // usages of HID page 7
#define KEY_S 0x16
#define KEY_D 0x07
#define LEFT_CTRL 0xe0                                         // the first of the eight modifiers
#define WAIT 400                                               // ms until a key repeats, and then for each time
#define AGAIN 40

// ---- layouts

static const struct keymap *named(const char *name, size_t n)
{
    while (n && *name == ' ') name++, n--;
    while (n && name[n - 1] == ' ') n--;
    for (int i = 1; i < KEYMAPS; i++)
        if (strlen(keymaps[i].name) == n && !strncasecmp(keymaps[i].name, name, n)) return &keymaps[i];
    return NULL;
}

bool keys_init(struct keys *k, const char *layout)
{
    const char *comma = strchr(layout, ',');
    const struct keymap *first = named(layout, comma ? (size_t)(comma - layout) : strlen(layout));
    const struct keymap *second = comma ? named(comma + 1, strlen(comma + 1)) : NULL;
    if (!first || (comma && !second)) return false;
    *k = (struct keys){ .key = k->key, .stats = k->stats, .desk = k->desk, .ctx = k->ctx, .map = { first, second }, .num = true };
    return true;
}

static const struct keymap_key *find(const struct keymap *m, uint8_t usage, int skip)
{
    const struct keymap_key *found = NULL;
    for (; m && !found; m = m->like)
        for (const struct keymap_key *key = m->keys; key < m->keys + m->count; key++)
            if (key->usage == usage && (!found || skip-- > 0)) found = key;    // or the last one, if there are fewer
    return found;
}

static uint32_t symbol(const struct keys *k, uint8_t usage, int on)            // 0: none
{
    const struct keymap *first = k->map[0];
    const struct keymap_key *key = k->group ? find(k->map[1], usage, first->letters) : NULL;
    if (!key) key = find(first, usage, 0);                     // a key that the second layout does not have is that of the first
    if (!key) key = find(keymaps, usage, 0);
    if (!key) return 0;
    uint32_t keysym = keymap_symbols[key->symbols + keymap_columns[key->columns][on] - '0'];
    if (keysym >> 8 != 0x1008fe) return keysym;
    // A command for the X server at this keyboard, like Ctrl+Alt+F2 (XF86Switch_VT_2): the one that we show needs the key itself
    return keymap_symbols[key->symbols + keymap_columns[key->columns][on & ~(SHIFT | CTRL | ALT)] - '0'];
}

// ---- modifiers

enum { OTHER = 64 };                                           // nothing that matters here, but it does not repeat either

static int effect(uint32_t keysym)                             // of a key that is down. 0: an ordinary one
{
    switch (keysym) {
    case 0xffe1: case 0xffe2: return SHIFT;                    // Shift_L, Shift_R
    case 0xffe3: case 0xffe4: return CTRL;                     // Control_L, Control_R
    case 0xffe7: case 0xffe8: case 0xffe9: case 0xffea: return ALT;            // Meta_L, Meta_R, Alt_L, Alt_R
    case 0xfe03: return ALTGR;                                 // ISO_Level3_Shift
    case 0xffe5: return CAPS;                                  // Caps_Lock
    case 0xff7f: return NUM;                                   // Num_Lock
    case 0xffeb: case 0xffec: case 0xff14: case 0xff30: return OTHER;          // Super_L, Super_R, Scroll_Lock, Eisu_toggle
    }
    return 0;
}

static int active(const struct keys *k)                        // what is on now: a column of the tables
{
    int on = (k->caps ? CAPS : 0) | (k->num ? NUM : 0);        // as in XKB, a lock that goes off still counts until its key is up
    for (int i = 0; i < 256; i++) on |= effect(k->sent[i]);
    return on & ~OTHER;
}

// ---- keys

static void press(struct keys *k, uint8_t usage, uint32_t ms)
{
    int on = active(k);
    uint32_t keysym = symbol(k, usage, on);
    int is = effect(keysym);
    k->held = 0;
    if (usage == KEY_S && on & CTRL && on & ALT) {
        k->stats(k->ctx);
    } else if (usage == KEY_D && on & CTRL && on & ALT) {
        keys_let_go(k);
        k->desk(k->ctx);
    } else if (k->map[1] && ((is == SHIFT && on & ALT) || (is == ALT && on & SHIFT))) {
        k->group ^= 1;
    } else if (keysym && (is || !k->early)) {                  // too early: this finger does nothing until it has been up
        k->sent[usage] = keysym;
        k->caps ^= is == CAPS;
        k->num ^= is == NUM;
        if (!is) k->held = usage, k->next = ms + WAIT;
        k->key(k->ctx, keysym, true);
    }
}

static void release(struct keys *k, uint8_t usage)
{
    uint32_t keysym = k->sent[usage];
    k->sent[usage] = 0;
    if (k->held == usage) k->held = 0;
    if (keysym) k->key(k->ctx, keysym, false);
}

void keys_let_go(struct keys *k)                               // a finger that stays down does nothing more until it has been up
{
    for (int u = 0; u < 256; u++) release(k, u);
}

static void which_are_down(const struct keys *k, bool down[256])               // on any of the keyboards
{
    memset(down, 0, 256 * sizeof *down);
    for (int n = 0; n < KEYBOARDS; n++) {
        for (int i = 0; i < 8; i++) down[LEFT_CTRL + i] |= k->modifiers[n] >> i & 1;
        for (int i = 0; i < 6; i++) down[k->down[n][i]] = true;
    }
    down[0] = false;                                           // an empty place in a report
}

void keys_go_on(struct keys *k, uint32_t ms, unsigned pause)
{
    bool down[256];
    which_are_down(k, down);
    for (int u = LEFT_CTRL; u < LEFT_CTRL + 8; u++) {
        uint32_t keysym = symbol(k, u, active(k));
        if (!down[u] || k->sent[u] || !effect(keysym)) continue;               // in some layouts one of them is an ordinary key
        k->sent[u] = keysym;
        k->key(k->ctx, keysym, true);
    }
    k->early = pause;
    k->from = ms + pause;
}

void keys_report(struct keys *k, int keyboard, uint8_t modifiers, const uint8_t usages[6], uint32_t ms)
{
    bool before[256], now[256];
    if (keyboard < 0 || keyboard >= KEYBOARDS) return;
    for (int i = 0; i < 6; i++)
        if (usages[i] == TOO_MANY_KEYS) return;
    which_are_down(k, before);
    k->modifiers[keyboard] = modifiers;
    memcpy(k->down[keyboard], usages, 6);
    which_are_down(k, now);
    for (int u = 0; u < 256; u++)
        if (before[u] && !now[u]) release(k, u);
    for (int u = LEFT_CTRL; u < LEFT_CTRL + 8; u++)
        if (now[u] && !before[u]) press(k, u, ms), before[u] = true;
    for (int i = 0; i < 6; i++)
        if (now[usages[i]] && !before[usages[i]]) press(k, usages[i], ms), before[usages[i]] = true;
}

void keys_repeat(struct keys *k, uint32_t ms)
{
    if (k->early && (int32_t)(ms - k->from) >= 0) k->early = false;            // here, and not in press(): the next key may come in a month
    if (!k->held || (int32_t)(ms - k->next) < 0) return;
    k->next += AGAIN;
    if ((int32_t)(ms - k->next) >= 0) k->next = ms + AGAIN;    // somebody was busy: what was missed does not come in a burst
    k->key(k->ctx, k->sent[k->held], true);
}

void keys_unplugged(struct keys *k, int keyboard)
{
    keys_report(k, keyboard, 0, (const uint8_t[6]){ 0 }, 0);
}

uint8_t keys_lights(const struct keys *k)
{
    return (k->num ? 1 : 0) | (k->caps ? 2 : 0);
}
