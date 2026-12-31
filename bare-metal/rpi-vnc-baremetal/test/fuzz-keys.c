// Random reports from all keyboards, in one or two random layouts: every key that went down must come up again with the same
// keysym, and nothing may be down any more when all keyboards are gone. The first 40 bytes are the layout, then reports and time.
#include "../src/core/core.h"
#include "../src/core/keymaps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAMES 40
#define MOST (KEYBOARDS * 14)                                  // keys that can be down

static struct keys k, before;
static uint8_t last[KEYBOARDS][7];                             // reports
static uint32_t down[MOST];                                    // keysyms; one can be there more than once: many keys type "1"
static uint32_t now, pressed;                                  // in ms: the clock, and when the last key went down
static uint32_t paused;                                        // ... and when the monitor changed the last time
static int calls;
static bool repeating, again;                                  // again: that key has been repeated already

static void must(bool holds)
{
    if (!holds) abort();
}

static uint32_t *find(uint32_t keysym)
{
    for (int i = 0; i < MOST; i++) if (down[i] == keysym) return &down[i];
    return NULL;
}

static bool counts_always(uint32_t keysym)                     // Shift, Ctrl, Alt, the locks and their relatives
{
    return (keysym >= 0xffe1 && keysym <= 0xffec) || keysym == 0xfe03 || keysym == 0xff7f || keysym == 0xff14 || keysym == 0xff30;
}

static void on_key(void *ctx, uint32_t keysym, bool goes_down)
{
    must(!goes_down || !k.early || counts_always(keysym));
    uint32_t *place = find(goes_down && !repeating ? 0 : keysym);
    must(ctx == &k && keysym && place && keysym >> 8 != 0x1008fe);                                     // no command for an X server
    if (repeating) must(goes_down && (again || now - pressed >= 400));
    else *place = goes_down ? keysym : 0;
    if (goes_down && !repeating) pressed = now;
    if (goes_down) again = repeating;
    calls++;
}

static void on_stats(void *ctx)
{
    must(ctx == &k && (find(0xffe3) || find(0xffe4)));                                                 // Control_L, Control_R
    must(find(0xffe7) || find(0xffe8) || find(0xffe9) || find(0xffea));                                // Meta_L ... Alt_R
}

static void on_desk(void *ctx)
{
    must(ctx == &k && !k.held);
    for (int i = 0; i < MOST; i++) must(!down[i]);             // all of them have been let go
}

static bool held(int usage)
{
    for (int i = 0; i < KEYBOARDS; i++)
        if (memchr(last[i] + 1, usage, 6) || (usage >= 0xe0 && usage < 0xe8 && last[i][0] >> (usage - 0xe0) & 1)) return true;
    return false;
}

static void nothing_is_wrong(void)
{
    int keys = 0;
    for (int u = 0; u < 256; u++) must(!k.sent[u] || (held(u) && find(k.sent[u]))), keys += k.sent[u] != 0;
    for (int i = 0; i < MOST; i++) keys -= down[i] != 0;
    must(!keys && (!k.held || k.sent[k.held]) && !(k.group & ~1) && keys_lights(&k) < 4);
}

static void report(int keyboard, const uint8_t *bytes)
{
    memcpy(&before, &k, sizeof k);
    calls = 0;
    keys_report(&k, keyboard, bytes[0], bytes + 1, now);
    if (memchr(bytes + 1, 1, 6)) must(!calls && !memcmp(&before, &k, sizeof k));                       // too many keys
    else memcpy(last[keyboard], bytes, 7);
}

static void unplug(int keyboard)
{
    keys_unplugged(&k, keyboard);
    memset(last[keyboard], 0, 7);
}

static void repeat(void)
{
    calls = 0, repeating = true;
    const bool early = k.early;
    keys_repeat(&k, now);
    must(!early || k.early || now - paused >= 500);            // the pause does not end too early
    repeating = false;
    must(calls <= 1);
}

static void change(void)                                       // the monitor shows something else
{
    keys_let_go(&k);
    for (int i = 0; i < MOST; i++) must(!down[i]);
    keys_go_on(&k, now, 500);
    must(k.early && !k.held);
    paused = now;
}

static bool start(const uint8_t *data)
{
    const char *first = keymaps[(data[1] | data[2] << 8) % KEYMAPS].name;
    const char *second = keymaps[(data[3] | data[4] << 8) % KEYMAPS].name;                             // [0] has no name
    char layout[2 * NAMES];
    if (data[0] < ' ') snprintf(layout, sizeof layout, data[0] & 1 ? "%s,%s" : "%s", first, second);
    else snprintf(layout, sizeof layout, "%.*s", NAMES, (const char *)data);
    memset(&k, 0xa5, sizeof k);
    k.key = on_key, k.stats = on_stats, k.desk = on_desk, k.ctx = &k;
    memcpy(&before, &k, sizeof k);
    if (keys_init(&k, layout)) return true;
    must(!memcmp(&before, &k, sizeof k) && (data[0] >= ' ' || !*first || (data[0] & 1 && !*second)));
    return false;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const uint32_t steps[16] = { 0, 1, 8, 39, 40, 41, 100, 399, 400, 401, 1000, 5000, 1u << 30, 0x7fffffff, 1u << 31, -1 };
    const uint8_t *end = data + size;
    if (size < NAMES || !start(data)) return 0;
    memset(down, 0, sizeof down);
    memset(last, 0, sizeof last);
    now = data[5] * 0x01010101u;
    for (data += NAMES; data < end; nothing_is_wrong()) {
        int what = *data++, keyboard = what & 3;
        now += steps[what >> 4];
        if (what & 8 && end - data >= 7) report(keyboard, data), data += 7;
        else if (what & 4) unplug(keyboard);
        else if (keyboard == 3) change();
        else repeat();
    }
    for (int i = 0; i < KEYBOARDS; i++) unplug(i);
    nothing_is_wrong();
    for (int i = 0; i < MOST; i++) must(!down[i]);
    must(!k.held);
    return 0;
}
