// keys.c against libxkbcommon itself, used as src/input.c of the version for Linux (rpi-vnc-boot) uses it: random typing on up to
// four keyboards, in every layout of the table and in pairs of them. The keysyms, their order, the group and the lights must be
// the same; where keys.c is different on purpose, the reference below says so: look for "On purpose".
// Runs in the tool box: it needs libxkbcommon and the layouts of the release that is named at the top of src/core/keymaps.c.
#include "../src/core/core.h"
#include "../src/core/keymaps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

#define LIST "/usr/share/X11/xkb/rules/evdev.lst"
#define ALWAYS_ALTGR 92                                        // <LVL3>, a key code of XKB that no keyboard sends
#define NOTHING 0
#define COMPOSE_ON_ALTGR "nz(mao)"                             // the one layout where Shift+AltGr is Compose

// hid_keyboard[] of drivers/hid/hid-input.c in Linux 6.18 (GPL-2.0-or-later): the kernel's key codes for the usages of HID page 7
#define unk 0
static const unsigned char hid_keyboard[256] = {
      0,  0,  0,  0, 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38,
     50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44,  2,  3,
      4,  5,  6,  7,  8,  9, 10, 11, 28,  1, 14, 15, 57, 12, 13, 26,
     27, 43, 43, 39, 40, 41, 51, 52, 53, 58, 59, 60, 61, 62, 63, 64,
     65, 66, 67, 68, 87, 88, 99, 70,119,110,102,104,111,107,109,106,
    105,108,103, 69, 98, 55, 74, 78, 96, 79, 80, 81, 75, 76, 77, 71,
     72, 73, 82, 83, 86,127,116,117,183,184,185,186,187,188,189,190,
    191,192,193,194,134,138,130,132,128,129,131,137,133,135,136,113,
    115,114,unk,unk,unk,121,unk, 89, 93,124, 92, 94, 95,unk,unk,unk,
    122,123, 90, 91, 85,unk,unk,unk,unk,unk,unk,unk,111,unk,unk,unk,
    unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,
    unk,unk,unk,unk,unk,unk,179,180,unk,unk,unk,unk,unk,unk,unk,unk,
    unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,unk,
    unk,unk,unk,unk,unk,unk,unk,unk,111,unk,unk,unk,unk,unk,unk,unk,
     29, 42, 56,125, 97, 54,100,126,164,166,165,163,161,115,114,113,
    150,158,159,128,136,177,178,176,142,152,173,140,unk,unk,unk,unk
};

struct sent { uint32_t keysym; bool down; };
struct list { struct sent key[64]; int n, stats, desk; };      // what one report sends

static void add(struct list *l, uint32_t keysym, bool down)
{
    if (l->n < 64) l->key[l->n++] = (struct sent){ keysym, down };
}

static void on_key(void *ctx, uint32_t keysym, bool down) { add(ctx, keysym, down); }
static void on_stats(void *ctx) { ((struct list *)ctx)->stats++; }
static void on_desk(void *ctx) { ((struct list *)ctx)->desk++; }

// ---- the reference

struct reference {
    struct xkb_keymap *map;
    struct xkb_state *state;
    bool strict;                                               // the modifiers are those of XKB, without an exception
    uint32_t pressed[256];                                     // what was sent for a key
    int code[256];
    bool down[256];
};

static struct xkb_context *context;

static void split(const char *name, char layout[32], char variant[32])         // de(nodeadkeys)
{
    *variant = 0;
    if (sscanf(name, "%31[^(](%31[^)]", layout, variant) < 1) *layout = 0;
}

static void reference_start(struct reference *r, const char *first, const char *second)
{
    char layout[2][32], variant[2][32], layouts[70], variants[70];
    split(first, layout[0], variant[0]);
    split(second ? second : "", layout[1], variant[1]);
    snprintf(layouts, sizeof layouts, second ? "%s,%s" : "%s", layout[0], layout[1]);
    snprintf(variants, sizeof variants, second ? "%s,%s" : "%s", variant[0], variant[1]);
    struct xkb_rule_names names = { .rules = "evdev", .model = "pc105", .layout = layouts, .variant = variants,
                                    .options = second ? "grp:alt_shift_toggle" : "" };
    memset(r, 0, sizeof *r);
    r->strict = !second && strcmp(first, COMPOSE_ON_ALTGR);
    r->map = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    r->state = r->map ? xkb_state_new(r->map) : NULL;
    if (!r->state || xkb_keymap_num_layouts(r->map) != (second ? 2 : 1)) {
        printf("FAILED libxkbcommon has no %s with variant \"%s\"\n", layouts, variants);
        exit(1);
    }
    for (int down = 1; down >= 0; down--)                      // Num Lock is on when the Pi starts
        xkb_state_update_key(r->state, hid_keyboard[0x53] + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
}

static void reference_end(struct reference *r)
{
    xkb_state_unref(r->state);
    xkb_keymap_unref(r->map);
}

static bool active(const struct reference *r, const char *modifier)
{
    return xkb_state_mod_name_is_active(r->state, modifier, XKB_STATE_MODS_EFFECTIVE) > 0;
}

static uint32_t alone(const struct reference *r, int code)     // what the key is in the first layout when nothing else is held
{
    const xkb_keysym_t *symbols;
    return xkb_keymap_key_get_syms_by_level(r->map, code, 0, 0, &symbols) == 1 ? *symbols : 0;
}

static uint32_t without(const struct reference *r, int code)    // ... or now, but with neither Shift nor Ctrl nor Alt
{
    xkb_mod_mask_t mods = xkb_state_serialize_mods(r->state, XKB_STATE_MODS_EFFECTIVE);
    for (int i = 0; i < 3; i++)
        mods &= ~(1u << xkb_keymap_mod_get_index(r->map, (const char *[]){ XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_CTRL, XKB_MOD_NAME_ALT }[i]));
    struct xkb_state *state = xkb_state_new(r->map);
    xkb_state_update_mask(state, mods, 0, 0, 0, 0, xkb_state_serialize_layout(r->state, XKB_STATE_LAYOUT_EFFECTIVE));
    uint32_t keysym = xkb_state_key_get_one_sym(state, code);
    xkb_state_unref(state);
    return keysym;
}

static bool is_modifier(uint32_t keysym)                       // IsModifierKey() of Xutil.h
{
    return (keysym >= XKB_KEY_Shift_L && keysym <= XKB_KEY_Hyper_R) || keysym == XKB_KEY_Num_Lock ||
           keysym == XKB_KEY_Mode_switch || (keysym >= XKB_KEY_ISO_Lock && keysym <= XKB_KEY_ISO_Level5_Lock);
}

static void reference_key(struct reference *r, int usage, bool down, struct list *out)
{
    r->down[usage] = down;
    uint32_t *keysym = &r->pressed[usage];
    int *code = &r->code[usage];
    if (!hid_keyboard[usage]) return;
    if (down) {
        *code = hid_keyboard[usage] + 8;
        *keysym = 0;
        if (usage == 0x07 && active(r, XKB_MOD_NAME_CTRL) && active(r, XKB_MOD_NAME_ALT)) {            // the desktop: all keys come up
            r->down[usage] = false, *code = NOTHING;
            for (int u = 0; u < 256; u++) if (r->down[u]) reference_key(r, u, false, out), r->code[u] = NOTHING;
            out->desk++;
            return;
        }
        if (usage == 0x16 && active(r, XKB_MOD_NAME_CTRL) && active(r, XKB_MOD_NAME_ALT)) out->stats++;
        else *keysym = xkb_state_key_get_one_sym(r->state, *code);
        // On purpose: what is a command for the X server at this keyboard, like XF86Switch_VT_2, goes out as the key itself
        if (*keysym >> 8 == 0x1008fe) *keysym = without(r, *code);
        // On purpose: where the right Alt key is AltGr or Hangul, it is not Alt. XKB changes the layout on Shift and that key,
        // if the first of the two layouts has it; but Shift+AltGr is needed for the fourth level
        uint32_t plain = alone(r, *code);
        if (*keysym == XKB_KEY_ISO_Next_Group && (plain == XKB_KEY_ISO_Level3_Shift || plain == XKB_KEY_Hangul)) {
            *keysym = plain;
            if (plain == XKB_KEY_ISO_Level3_Shift) *code = ALWAYS_ALTGR;
        }
        // On purpose: a key is a modifier because of its symbol. To XKB it is one because of its place: in "us,us(colemak)" the
        // BackSpace on the Caps Lock key locks the capitals as well, and so does the Eisu key in "us,jp", but not in "jp"
        if (!r->strict && *keysym && !is_modifier(*keysym)) *code = NOTHING;
    }
    // On purpose: the key that changes the layout is not sent. The version for Linux sends it, as ISO_Next_Group
    if (*keysym && *keysym != XKB_KEY_ISO_Next_Group) add(out, *keysym, down);
    if (*code != NOTHING) xkb_state_update_key(r->state, *code, down ? XKB_KEY_DOWN : XKB_KEY_UP);
    if (!down) *keysym = 0;
}

// ---- random typing

struct typing {
    struct keys k;
    struct reference r;
    struct list got, wanted;
    uint8_t modifiers[KEYBOARDS], down[KEYBOARDS][6];
};

static int random_key(void)
{
    static const uint8_t locks[] = { 0x39, 0x53, 0x47 };
    int n = rand() % 100;
    if (n < 40) return 0xe0 + rand() % 8;
    if (n < 47) return locks[rand() % 3];
    if (n < 52) return rand() % 3 ? 0x16 : 0x07;               // S and D, for Ctrl+Alt+S and Ctrl+Alt+D
    if (n < 85) return 0x04 + rand() % 0x35;                   // the letters, digits and what is around them
    return 2 + rand() % 254;                                   // also what no keyboard has: nothing is sent for it
}

static void change(struct typing *t, int n)                    // a key of keyboard n goes down or comes up
{
    int usage = random_key(), at = rand() % 6;
    if (usage >= 0xe0 && usage < 0xe8 && rand() % 20) t->modifiers[n] ^= 1 << (usage - 0xe0);
    else t->down[n][at] = t->down[n][at] ? 0 : usage;          // it may be in the report already: then it is still one key
}

static void combined(const struct typing *t, bool down[256])
{
    memset(down, 0, 256);
    for (int n = 0; n < KEYBOARDS; n++) {
        for (int i = 0; i < 8; i++) if (t->modifiers[n] & 1 << i) down[0xe0 + i] = true;
        for (int i = 0; i < 6; i++) if (t->down[n][i]) down[t->down[n][i]] = true;
    }
}

static bool same(const struct typing *t, bool all_up)
{
    const struct list *a = &t->got, *b = &t->wanted;
    if (a->n != b->n || a->stats != b->stats || a->desk != b->desk) return false;
    for (int i = 0; i < a->n; i++)
        if (a->key[i].keysym != b->key[i].keysym || a->key[i].down != b->key[i].down) return false;
    if ((unsigned)t->k.group != xkb_state_serialize_layout(t->r.state, XKB_STATE_LAYOUT_EFFECTIVE)) return false;
    return !all_up || keys_lights(&t->k) == ((xkb_state_led_name_is_active(t->r.state, XKB_LED_NAME_NUM) > 0) |
                                             (xkb_state_led_name_is_active(t->r.state, XKB_LED_NAME_CAPS) > 0) << 1);
}

static void show(const char *who, const struct list *l, int group)
{
    printf("    %s:", who);
    for (int i = 0; i < l->n; i++) {
        char name[64];
        xkb_keysym_get_name(l->key[i].keysym, name, sizeof name);
        printf(" %c%s", l->key[i].down ? '+' : '-', name);
    }
    printf(" (stats %d, desk %d, group %d)\n", l->stats, l->desk, group);
}

static bool one_report(struct typing *t, int n, bool gone)     // gone: the keyboard is unplugged
{
    bool before[256], now[256], all_up = true;
    combined(t, before);
    if (gone) t->modifiers[n] = 0, memset(t->down[n], 0, 6);
    else for (int c = rand() % 4 ? 1 : 1 + rand() % 4; c; c--) change(t, n);
    combined(t, now);
    t->got = t->wanted = (struct list){ 0 };
    if (gone) keys_unplugged(&t->k, n);
    else keys_report(&t->k, n, t->modifiers[n], t->down[n], 0);
    // What comes up, then the modifiers that went down, then the keys in the order of the report
    for (int u = 0; u < 256; u++) if (before[u] && !now[u]) reference_key(&t->r, u, false, &t->wanted);
    for (int i = 0; i < 8 + 6; i++) {
        int u = i < 8 ? 0xe0 + i : t->down[n][i - 8];
        if (now[u] && !before[u]) reference_key(&t->r, u, true, &t->wanted);
        before[u] = now[u];
    }
    for (int u = 0; u < 256; u++) all_up &= !now[u];
    return same(t, all_up);
}

static long keysyms;

static bool type(const char *first, const char *second, int reports)
{
    static struct typing t;
    char layout[70];
    snprintf(layout, sizeof layout, second ? "%s,%s" : "%s", first, second);
    memset(&t, 0, sizeof t);
    t.k = (struct keys){ .key = on_key, .stats = on_stats, .desk = on_desk, .ctx = &t.got };
    if (!keys_init(&t.k, layout)) return printf("FAILED %s is in the table, but keys_init does not take it\n", layout), false;
    reference_start(&t.r, first, second);
    bool good = true;
    int keyboards = rand() % 2 ? 1 : 1 + rand() % KEYBOARDS;
    for (int i = 0; i < reports && good; i++) {
        bool last = i >= reports - KEYBOARDS;                  // all of them are unplugged in the end
        good = one_report(&t, last ? reports - 1 - i : rand() % keyboards, last || rand() % 200 == 0);
        keysyms += t.got.n;
        if (good) continue;
        printf("FAILED %s, report %d:\n", layout, i);
        show("got", &t.got, t.k.group);
        show("wanted", &t.wanted, xkb_state_serialize_layout(t.r.state, XKB_STATE_LAYOUT_EFFECTIVE));
    }
    for (int u = 0; u < 256 && good; u++)
        if (t.k.sent[u]) printf("FAILED %s: key 0x%x is still down\n", layout, u), good = false;
    reference_end(&t.r);
    return good;
}

// ---- which layouts there are

static const char not_in_table[] =                             // the reasons stand at the top of keymaps.c
    " custom brai(left_hand) brai(left_hand_invert) mm(zawgyi) mm(zgt) cn(tib) cn(tib_asciinum) cm(qwerty) cm(azerty) cm(dvorak)"
    " cm(mmuock) fr(dvorak) fr(ergol) fr(ergol_iso) ca(multix) de(e1) de(e2) de(T3) de(neo) ie(ogam_is434) lv(apostrophe)"
    " lv(tilde) lv(fkey) lv(modern) lv(modern-cyr) lv(ergonomic) ";

static int check_list(void)
{
    static char line[300], part[20], a[40], b[40], name[90], spaced[100];
    static struct keys k;
    int in = 0, out = 0, wrong = 0;
    FILE *f = fopen(LIST, "r");
    if (!f) return printf("FAILED there is no " LIST "\n"), 1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "! %19s", part) == 1 || sscanf(line, "%39s %39[^: ]", a, b) != 2) continue;
        if (!strcmp(part, "layout")) snprintf(name, sizeof name, "%s", a);
        else if (!strcmp(part, "variant")) snprintf(name, sizeof name, "%s(%s)", b, a);
        else continue;
        snprintf(spaced, sizeof spaced, " %s ", name);
        bool taken = keys_init(&k, name), expected = !strstr(not_in_table, spaced);
        if (taken != expected) printf("FAILED %s: got %d, wanted %d\n", name, taken, expected), wrong++;
        *(taken ? &in : &out) += 1;
    }
    fclose(f);
    if (in != KEYMAPS - 1) printf("FAILED the table has %d layouts, and %d of them are in " LIST "\n", KEYMAPS - 1, in), wrong++;
    if (!wrong) printf("ok %d layouts and variants of " LIST " are there, the %d others are the known ones\n", in, out);
    return wrong;
}

static int result(const char *what, int count, int failed)
{
    if (!failed) printf("ok %d %s: %ld keysyms the same as from libxkbcommon\n", count, what, keysyms);
    else printf("FAILED %s: got %d of %d wrong, wanted 0\n", what, failed, count);
    keysyms = 0;
    return failed;
}

static bool in_pairs(const char *name)                         // XKB mixes up Alt and AltGr in a pair with that one
{
    return strcmp(name, COMPOSE_ON_ALTGR);
}

int main(void)
{
    int failed = check_list(), n = 0, bad = 0;
    context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    xkb_context_set_log_level(context, XKB_LOG_LEVEL_CRITICAL);
    srand(1);
    for (int i = 1; i < KEYMAPS; i++) n++, bad += !type(keymaps[i].name, NULL, 4000);
    failed += result("layouts alone", n, bad);
    n = bad = 0;
    for (int i = 1; i < KEYMAPS; i++)
        if (in_pairs(keymaps[i].name)) n += 2, bad += !type("us", keymaps[i].name, 1000) + !type(keymaps[i].name, "us", 1000);
    failed += result("pairs with us", n, bad);
    n = bad = 0;
    while (n < 3000) {
        const char *first = keymaps[1 + rand() % (KEYMAPS - 1)].name, *second = keymaps[1 + rand() % (KEYMAPS - 1)].name;
        if (in_pairs(first) && in_pairs(second)) n++, bad += !type(first, second, 500);
    }
    failed += result("random pairs", n, bad);
    xkb_context_unref(context);
    return failed > 0;
}
