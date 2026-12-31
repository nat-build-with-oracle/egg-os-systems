// keys.c with short pieces of typing: first what the fingers do, then what goes out. Everybody can check them on a keyboard; the
// keysyms are also what libxkbcommon 1.7.0 with xkeyboard-config 2.42 gives for these keys. All layouts: keys-xkb.c
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LENGTH(list) (sizeof (list) / sizeof *(list))

static int failed;

static void expect(const char *what, const char *got, const char *wanted)
{
    if (!strcmp(got, wanted)) printf("ok %s\n", what);
    else printf("FAILED %s: got \"%s\", wanted \"%s\"\n", what, got, wanted), failed++;
}

// ---- names

static const struct { const char *name; uint8_t usage; } usages[] = {          // as printed on a US keyboard, on HID page 7
    { "Full", 0x01 }, { "0", 0x27 }, { "Enter", 0x28 }, { "Tab", 0x2b }, { "=", 0x2e }, { "[", 0x2f }, { ";", 0x33 },
    { "'", 0x34 }, { "Caps", 0x39 }, { "F1", 0x3a }, { "Print", 0x46 }, { "Pause", 0x48 }, { "Up", 0x52 }, { "Num", 0x53 },
    { "KP/", 0x54 }, { "KP*", 0x55 }, { "KP-", 0x56 }, { "KP+", 0x57 }, { "F2", 0x3b }, { "F12", 0x45 },
    { "KP1", 0x59 }, { "KP.", 0x63 }, { "102nd", 0x64 }, { "Mute", 0x7f }, { "Ro", 0x87 }, { "Yen", 0x89 }, { "Henkan", 0x8a },
    { "Hangul", 0x90 }, { "Unknown", 0xa7 }, { "Ctrl", 0xe0 }, { "Shift", 0xe1 }, { "Alt", 0xe2 }, { "Win", 0xe3 },
    { "RCtrl", 0xe4 }, { "RShift", 0xe5 }, { "RAlt", 0xe6 }, { "RWin", 0xe7 },
};
static const struct { const char *name; uint32_t keysym; } keysyms[] = {       // as in X11; what is in ASCII stands for itself
    { "sterling", 0xa3 }, { "acute", 0xb4 }, { "Udiaeresis", 0xdc }, { "agrave", 0xe0 }, { "eth", 0xf0 }, { "eacute", 0xe9 }, { "division", 0xf7 },
    { "udiaeresis", 0xfc }, { "Cyrillic_yeru", 0x6d9 }, { "Cyrillic_ze", 0x6da }, { "Greek_OMEGA", 0x7d9 },
    { "Thai_kokai", 0xda1 }, { "Thai_khorakhang", 0xda6 }, { "Thai_fofan", 0xdbf }, { "Thai_ru", 0xdc4 },
    { "Thai_hohip", 0xdcb }, { "EuroSign", 0x20ac }, { "AltGr", 0xfe03 }, { "ISO_Left_Tab", 0xfe20 }, { "dead_acute", 0xfe51 },
    { "Tab", 0xff09 }, { "Return", 0xff0d }, { "Pause", 0xff13 }, { "Sys_Req", 0xff15 }, { "Henkan", 0xff23 },
    { "Eisu_toggle", 0xff30 }, { "Hangul", 0xff31 }, { "Up", 0xff52 }, { "Print", 0xff61 }, { "Break", 0xff6b },
    { "Num_Lock", 0xff7f }, { "KP_End", 0xff9c }, { "KP_Delete", 0xff9f }, { "KP_Separator", 0xffac }, { "KP_1", 0xffb1 },
    { "KP_Divide", 0xffaf }, { "KP_Multiply", 0xffaa }, { "KP_Subtract", 0xffad }, { "KP_Add", 0xffab }, { "F2", 0xffbf },
    { "F12", 0xffc9 },
    { "F1", 0xffbe }, { "Shift_L", 0xffe1 }, { "Shift_R", 0xffe2 }, { "Control_L", 0xffe3 }, { "Control_R", 0xffe4 },
    { "Caps_Lock", 0xffe5 }, { "Meta_L", 0xffe7 }, { "Alt_L", 0xffe9 }, { "Alt_R", 0xffea }, { "Super_L", 0xffeb },
    { "Super_R", 0xffec }, { "long_s", 0x100017f }, { "AudioMute", 0x1008ff12 },
};

static uint8_t usage_of(const char *name)
{
    if (!name[1] && *name >= 'A' && *name <= 'Z') return 0x04 + *name - 'A';
    if (!name[1] && *name >= '1' && *name <= '9') return 0x1e + *name - '1';
    for (size_t i = 0; i < LENGTH(usages); i++) if (!strcmp(usages[i].name, name)) return usages[i].usage;
    printf("FAILED this test knows no key \"%s\"\n", name);
    exit(1);
}

// ---- typing

struct typing {
    struct keys k;
    uint8_t modifiers[KEYBOARDS], down[KEYBOARDS][6];
    uint32_t start, ms;                                        // the clock when the typing began, and the time since then
    char out[1000];
};

static void say(struct typing *t, const char *word)
{
    size_t n = strlen(t->out);
    snprintf(t->out + n, sizeof t->out - n, "%s%s", n ? " " : "", word);
}

static void on_key(void *ctx, uint32_t keysym, bool down)
{
    char word[40];
    snprintf(word, sizeof word, keysym > ' ' && keysym < 0x7f ? "%c%c" : "%c0x%x", down ? '+' : '-', (int)keysym);
    for (size_t i = 0; i < LENGTH(keysyms); i++)
        if (keysyms[i].keysym == keysym) snprintf(word + 1, sizeof word - 1, "%s", keysyms[i].name);
    say(ctx, word);
}

static void on_stats(void *ctx) { say(ctx, "stats"); }
static void on_desk(void *ctx) { say(ctx, "desk"); }

static bool begin(struct typing *t, const char *layout, uint32_t start)
{
    *t = (struct typing){ .k = { .key = on_key, .stats = on_stats, .desk = on_desk, .ctx = t }, .start = start };
    return keys_init(&t->k, layout);
}

static void change(struct typing *t, int n, uint8_t usage, bool down)          // in the next report of keyboard n
{
    int bit = usage >= 0xe0 ? 1 << (usage - 0xe0) : 0;
    if (bit) t->modifiers[n] = down ? t->modifiers[n] | bit : t->modifiers[n] & ~bit;
    for (int i = 0; i < 6 && !bit; i++)
        if (t->down[n][i] == (down ? 0 : usage)) { t->down[n][i] = down ? usage : 0; break; }
}

// "A" goes down, "-A" comes up, "-A,B" does both in one report, "same" is the last report once more, "2:A" is on the second
// keyboard, "2:gone" unplugs it, and "@400" is what is sent again when 400 ms have passed. "change500": the monitor shows something else,
// and what goes down in the next 500 ms does not count
static void one(struct typing *t, char *word)
{
    int n = word[1] == ':' ? word[0] - '1' : 0;
    if (word[1] == ':') word += 2;
    if (*word == '@') {
        size_t before = strlen(t->out), after;
        say(t, word);
        after = strlen(t->out);
        t->ms = strtoul(word + 1, NULL, 10);
        keys_repeat(&t->k, t->start + t->ms);
        if (strlen(t->out) == after) t->out[before] = 0;       // nothing
    } else if (!strncmp(word, "change", 6)) {
        keys_let_go(&t->k);
        say(t, "|");
        keys_go_on(&t->k, t->start + t->ms, atoi(word + 6));
    } else if (!strcmp(word, "gone")) {
        keys_unplugged(&t->k, n);
        t->modifiers[n] = 0;
        memset(t->down[n], 0, 6);
    } else {
        for (char *next; word && strcmp(word, "same"); word = next) {
            next = strchr(word, ',');
            if (next) *next++ = 0;
            bool up = word[0] == '-';
            change(t, n, usage_of(word + up), !up);
        }
        keys_report(&t->k, n, t->modifiers[n], t->down[n], t->start + t->ms);
    }
}

static void at(uint32_t start, const char *layout, const char *fingers, const char *wanted)
{
    static struct typing t;
    char words[300], what[400];
    bool known = begin(&t, layout, start);
    snprintf(words, sizeof words, "%s", fingers);
    for (char *word = strtok(words, " "); word && known; word = strtok(NULL, " ")) one(&t, word);
    snprintf(what, sizeof what, "%s: %s", layout, fingers);
    expect(what, known ? t.out : "there is no such layout", wanted);
}

static void types(const char *layout, const char *fingers, const char *wanted) { at(0, layout, fingers, wanted); }

// ---- the tests

static void layouts(void)
{
    types("us", "A -A Shift A -A -Shift", "+a -a +Shift_L +A -A -Shift_L");
    types("us", "Shift 2 -Shift -2", "+Shift_L +@ -Shift_L -@");               // the release is that of what went down
    types("us", "A Shift -A -Shift", "+a +Shift_L -a -Shift_L");
    types("us", "Tab -Tab Shift Tab -Tab", "+Tab -Tab +Shift_L +ISO_Left_Tab -ISO_Left_Tab");
    types("us", "Enter -Enter Up -Up Mute -Mute", "+Return -Return +Up -Up +AudioMute -AudioMute");
    types("us", "Ctrl C -C -Ctrl", "+Control_L +c -c -Control_L");
    types("us", "Win RWin RCtrl RAlt RShift", "+Super_L +Super_R +Control_R +Alt_R +Shift_R");
    types("us", "Pause -Pause Ctrl Pause", "+Pause -Pause +Control_L +Break");
    types("us", "Print -Print Alt Print", "+Print -Print +Alt_L +Sys_Req");
    types("us", "Ctrl Alt F1 F2 F12", "+Control_L +Alt_L +F1 +F2 +F12");      // to X11 they are Switch_VT_1 and so on
    types("us", "Ctrl Alt F2 -Ctrl -F2 F2", "+Control_L +Alt_L +F2 -Control_L -F2 +F2");
    types("us", "Alt Ctrl KP/ KP* KP- KP+", "+Alt_L +Control_L +KP_Divide +KP_Multiply +KP_Subtract +KP_Add");
    types("ir(pes_keypad)", "Shift KP/", "+Shift_L +division");                // here Shift alone is enough
    types("us", "Unknown -Unknown", "");
    types("gb", "Shift 2 -2 3 -3 ' -' -Shift 102nd", "+Shift_L +\" -\" +sterling -sterling +@ -@ -Shift_L +\\");
    types("de", "RAlt Q -Q -RAlt", "+AltGr +@ -@ -AltGr");
    types("de", "Y -Y Z -Z [ -[ RAlt E", "+z -z +y -y +udiaeresis -udiaeresis +AltGr +EuroSign");
    types("de", "= -=", "+dead_acute -dead_acute");
    types("de(nodeadkeys)", "= -=", "+acute -acute");
    types("fr", "1 -1 2 -2 0 -0 Shift 1 -1 2 -2 0 -0", "+& -& +eacute -eacute +agrave -agrave +Shift_L +1 -1 +2 -2 +0 -0");
    types("fr", "Q -Q A -A ; -; RAlt 0", "+a -a +q -q +m -m +AltGr +@");
    types("th", "A -A D -D", "+Thai_fofan -Thai_fofan +Thai_kokai -Thai_kokai");
    types("th", "Shift A -A S -S", "+Shift_L +Thai_ru -Thai_ru +Thai_khorakhang -Thai_khorakhang");
    types("jp", "Shift 2 -2 -Shift Ro -Ro Yen -Yen", "+Shift_L +\" -\" -Shift_L +\\ -\\ +\\ -\\");
    types("jp", "Caps -Caps Henkan", "+Eisu_toggle -Eisu_toggle +Henkan");
    types("kr", "Hangul -Hangul", "+Hangul -Hangul");
    types("br", "Ro -Ro Shift Ro -Ro -Shift KP.", "+/ -/ +Shift_L +? -? -Shift_L +KP_Separator");
    types("us(dvorak)", "S -S D -D", "+o -o +e -e");
}

static void locks(void)
{
    static struct typing t;
    char order[] = "same Caps -Caps Num -Num Caps -Caps", lights[20] = "";
    types("us", "Caps -Caps A -A 2 -2 Shift A", "+Caps_Lock -Caps_Lock +A -A +2 -2 +Shift_L +a");
    types("us", "Caps -Caps Caps -Caps A", "+Caps_Lock -Caps_Lock +Caps_Lock -Caps_Lock +a");
    types("de", "Caps -Caps [", "+Caps_Lock -Caps_Lock +Udiaeresis");
    types("us", "KP1 -KP1 Shift KP1", "+KP_1 -KP_1 +Shift_L +KP_End");         // Num Lock is on at the start
    types("us", "Num -Num KP1 -KP1 KP.", "+Num_Lock -Num_Lock +KP_End -KP_End +KP_Delete");
    begin(&t, "us", 0);
    for (char *word = strtok(order, " "); word; word = strtok(NULL, " ")) {
        one(&t, word);
        snprintf(lights + strlen(lights), sizeof lights - strlen(lights), "%d", keys_lights(&t.k));
    }
    expect("the lights: first Num Lock; then Caps Lock on, Num Lock off, Caps Lock off", lights, "1332200");
}

static void special(void)
{
    types("us", "Ctrl Alt S -S A", "+Control_L +Alt_L stats +a");
    types("us", "RAlt RCtrl S -RAlt -S S", "+Alt_R +Control_R stats -Alt_R +s");
    types("us", "Ctrl,Alt,S -S -Ctrl,-Alt", "+Control_L +Alt_L stats -Control_L -Alt_L");
    types("us", "S Ctrl Alt -S", "+s +Control_L +Alt_L -s");
    types("us(dvorak)", "Ctrl Alt S", "+Control_L +Alt_L stats");              // the key with S on it, whatever it types
    types("de", "Ctrl RAlt S", "+Control_L +AltGr +long_s");                   // AltGr is not Alt
    types("us", "Ctrl Alt D -D A", "+Control_L +Alt_L -Control_L -Alt_L desk +a");          // the other computer hears that all is up ...
    types("us", "X Ctrl Alt D @500 -X -Ctrl -Alt -D D", "+x +Control_L +Alt_L -x -Control_L -Alt_L desk +d");       // ... and no more of it
    types("us", "RCtrl,RAlt,D same -D D", "+Control_R +Alt_R -Control_R -Alt_R desk +d");
    types("us(dvorak)", "Ctrl Alt D", "+Control_L +Alt_L -Control_L -Alt_L desk");
    types("de", "Ctrl RAlt D", "+Control_L +AltGr +eth");
    types("us", "D Ctrl Alt -D", "+d +Control_L +Alt_L -d");
    types("us,th", "Alt Shift -Shift -Alt A -A", "+Alt_L -Alt_L +Thai_fofan -Thai_fofan");
    types("us,th", "Alt Shift -Shift -Alt Alt Shift -Shift -Alt A", "+Alt_L -Alt_L +Alt_L -Alt_L +a");
    types("us,th", "Shift Alt -Alt -Shift A -A", "+Shift_L -Shift_L +Thai_fofan -Thai_fofan");
    types("us,th", "RAlt RShift -RAlt -RShift S", "+Alt_R -Alt_R +Thai_hohip");
    types("us,th", "RShift RAlt -RShift -RAlt S", "+Shift_R -Shift_R +Thai_hohip");
    types("us,th", "Alt RShift -RShift RShift -RShift -Alt A", "+Alt_L -Alt_L +a");                    // there and back
    types("us,th", "Shift,Alt -Shift,-Alt Enter A", "+Shift_L -Shift_L +Return +Thai_fofan");
    types("us,th", "A Alt Shift -A -Shift -Alt A", "+a +Alt_L -a -Alt_L +Thai_fofan");                 // the "a" is from before
    types("us", "Alt Shift A", "+Alt_L +Shift_L +A");
    types("de,us", "Shift RAlt Q", "+Shift_L +AltGr +Greek_OMEGA");
    types("us,ru(phonetic)", "Alt Shift -Alt -Shift Y -Y Z", "+Alt_L -Alt_L +Cyrillic_yeru -Cyrillic_yeru +Cyrillic_ze");
    types("de,ru(phonetic)", "Alt Shift -Alt -Shift Y -Y Z", "+Alt_L -Alt_L +Cyrillic_ze -Cyrillic_ze +Cyrillic_yeru");
}

static void reports(void)
{
    static struct typing t;
    types("us", "B A -B,-A,D,Shift,C", "+b +a -a -b +Shift_L +D +C");          // releases, modifiers, keys
    types("us", "A,B,C,D,E,F -C -F", "+a +b +c +d +e +f -c -f");
    types("us", "A same same -A same", "+a -a");
    types("us", "A,A -A -A", "+a -a");                                         // twice in one report is still one key
    types("us", "A Full,-A,Shift -Full,A,-Shift -A", "+a -a");                 // "Full": more keys than fit into a report
    types("us", "A 2:A -A 2:-A", "+a -a");                                     // down is down, on whichever keyboard
    types("us", "2:Shift A 3:B 2:gone C -A", "+Shift_L +A +B -Shift_L +c -A");
    types("us", "Shift 2:Shift 2:gone A gone", "+Shift_L +A -A -Shift_L");
    types("us", "4:Q 4:Ctrl 4:W 4:gone", "+q +Control_L +w -q -w -Control_L");
    begin(&t, "us", 0);
    keys_report(&t.k, -1, 0xff, (const uint8_t[6]){ 4 }, 0);
    keys_report(&t.k, KEYBOARDS, 0xff, (const uint8_t[6]){ 4 }, 0);
    keys_unplugged(&t.k, KEYBOARDS);
    expect("there is no keyboard -1 and no keyboard 4", t.out, "");
}

static void repeating(void)
{
    static const uint32_t starts[] = { 0, 0x7ffffe00, 0xfffffe00, 0xffffffff };                        // after 49 days, 0 follows
    for (size_t i = 0; i < LENGTH(starts); i++) {
        at(starts[i], "us", "A @399 @400 @439 @440 @480 -A @900", "+a @400 +a @440 +a @480 +a -a");
        at(starts[i], "us", "A @300 B @500 @699 @700 -B @800 @900", "+a +b @700 +b -b");
        at(starts[i], "us", "A @2000 @2001 @2039 @2040", "+a @2000 +a @2040 +a");                      // too late: no burst
        at(starts[i], "us", "Shift @999 Caps @1999 Num @2999", "+Shift_L +Caps_Lock +Num_Lock");
    }
    types("us", "A B -A @400 -B @800", "+a +b -a @400 +b -b");
    types("us", "Shift A @400 -Shift @440", "+Shift_L +A @400 +A -Shift_L @440 +A");
    types("us", "A @300 Shift @400 @800", "+a +Shift_L");
    types("us", "A @300 same @400 gone @440", "+a @400 +a -a");
    types("us", "A 2:B 2:gone @400", "+a +b -b");
    types("us", "Ctrl Alt S @400 @800", "+Control_L +Alt_L stats");
}

static void changes(void)
{
    static const uint32_t starts[] = { 0, 0x7ffffe00, 0xfffffe00, 0xffffffff };
    for (size_t i = 0; i < LENGTH(starts); i++) {
        at(starts[i], "us", "change500 A -A @499 B -B @500 C", "| +c");
        at(starts[i], "us", "change500 A @1000 @2000 -A A", "| +a");           // a finger that was too early: nothing until it has been up
        at(starts[i], "us", "change500 @500 @2500000000 A", "| +a");           // four weeks without a key
    }
    types("us", "A change500 @600 @1100 -A A", "+a -a | +a");
    types("us", "change0 A", "| +a");
    types("us", "Ctrl change500 @500 C", "+Control_L -Control_L | +Control_L +c");                    // held since before
    types("us", "change500 Ctrl @500 C -C -Ctrl", "| +Control_L +c -c -Control_L");
    types("us", "change500 Shift A -A -Shift", "| +Shift_L -Shift_L");
    types("us", "change500 Caps -Caps @500 A", "| +Caps_Lock -Caps_Lock +A");
    types("us", "change500 Ctrl Alt S -S D", "| +Control_L +Alt_L stats -Control_L -Alt_L desk");      // these are for the Pi
    types("us,th", "Alt Shift change0 -Shift -Alt A", "+Alt_L -Alt_L | +Shift_L +Meta_L -Shift_L -Meta_L +Thai_fofan");
}

static void names(void)
{
    static const char *const good[] = { "us", "US", "Th", "us,th", " us , th ", "US,Th", "de(nodeadkeys)", "CH(FR)", "th,th",
                                        "   us", "us(intl),us(dvorak)" };
    static const char *const bad[] = { "", " ", ",", "us,", ",us", "us,th,de", "us,th,", "us,,th", "xx", "us,xx", "xx,us",
                                       "us th", "u", "uss", "de(nodeadkeys", "de(xx)", "us;th" };
    static struct keys k, before;
    char what[80];
    for (size_t i = 0; i < LENGTH(good); i++) {
        memset(&k, 0xa5, sizeof k);
        bool taken = keys_init(&k, good[i]), two = strchr(good[i], ',');
        snprintf(what, sizeof what, "\"%s\" is a layout, or two", good[i]);
        expect(what, taken && k.map[0] && !!k.map[1] == two && !k.group && k.num && !k.caps && !k.held ? "yes" : "no", "yes");
    }
    for (size_t i = 0; i < LENGTH(bad); i++) {
        memset(&k, 0xa5, sizeof k);
        memcpy(&before, &k, sizeof k);
        bool taken = keys_init(&k, bad[i]);
        snprintf(what, sizeof what, "\"%s\" is refused, and nothing has changed", bad[i]);
        expect(what, taken ? "taken" : memcmp(&k, &before, sizeof k) ? "changed" : "refused", "refused");
    }
}

int main(void)
{
    layouts();
    locks();
    special();
    reports();
    repeating();
    changes();
    names();
    return failed > 0;
}
