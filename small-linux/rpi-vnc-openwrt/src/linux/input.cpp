// Keyboards, mice, tablets and touch screens. Linux has read their reports already, and says what has changed (evdev). ../core wants to
// hear of a keyboard what the bare Pi gets from it: the numbers of the keys that are down, as USB counts them.
#include "linux.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define KNOWN 32                                               // files in /dev/input, also of things that are no use here
#ifndef FOLDER                                                 // the tests have their own
#define FOLDER "/dev/input"
#endif

struct input {
    char file[24];                                             // empty: this place is free
    ino_t node;                                                // another one: something else was plugged in, and got the same name
    int line;                                                  // -1: no use here
    char name[80];
    bool here, lost;                                           // still in the folder; Linux had to drop some of its events
    int keyboard, pointer;                                     // its numbers for keys.c and mouse.c, or -1
    uint8_t modifiers, down[6];
    int lights;
    bool absolute, glass;                                      // it points at a place; it is the glass of a monitor
    bool moved, changed;                                       // since the last report: went there, or anything else
    struct input_absinfo x, y;
    int dx, dy, wheel, sideways, buttons;
};
static struct input all[KNOWN];
static const struct keys *keyboard_lights;

// The keys in the order of USB (HID usage tables, chapter 10), from 4 on, in the words of Linux
static const uint8_t usb_keys[] = {
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S,
    KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,
    KEY_ENTER, KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_SPACE, KEY_MINUS, KEY_EQUAL, KEY_LEFTBRACE, KEY_RIGHTBRACE, KEY_BACKSLASH, KEY_BACKSLASH,
    KEY_SEMICOLON, KEY_APOSTROPHE, KEY_GRAVE, KEY_COMMA, KEY_DOT, KEY_SLASH, KEY_CAPSLOCK,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12, KEY_SYSRQ, KEY_SCROLLLOCK, KEY_PAUSE,
    KEY_INSERT, KEY_HOME, KEY_PAGEUP, KEY_DELETE, KEY_END, KEY_PAGEDOWN, KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP, KEY_NUMLOCK,
    KEY_KPSLASH, KEY_KPASTERISK, KEY_KPMINUS, KEY_KPPLUS, KEY_KPENTER, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4, KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8,
    KEY_KP9, KEY_KP0, KEY_KPDOT, KEY_102ND, KEY_COMPOSE, KEY_POWER, KEY_KPEQUAL,
    KEY_F13, KEY_F14, KEY_F15, KEY_F16, KEY_F17, KEY_F18, KEY_F19, KEY_F20, KEY_F21, KEY_F22, KEY_F23, KEY_F24,
};
static const uint8_t usb_modifiers[8] = {
    KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA, KEY_RIGHTCTRL, KEY_RIGHTSHIFT, KEY_RIGHTALT, KEY_RIGHTMETA,
};
static const struct { uint16_t code; uint8_t button; } usb_buttons[] = {                 // as VNC counts them
    { BTN_LEFT, 1 }, { BTN_TOUCH, 1 }, { BTN_MIDDLE, 2 }, { BTN_RIGHT, 4 }, { BTN_STYLUS, 4 },
};

static bool has(const uint8_t *bits, int n) { return bits[n / 8] >> n % 8 & 1; }

// ---- what one of them says

static void key(struct input *in, int code, bool down)
{
    for (size_t i = 0; i < sizeof usb_buttons / sizeof *usb_buttons; i++) {
        if (usb_buttons[i].code != code) continue;
        in->buttons = down ? in->buttons | usb_buttons[i].button : in->buttons & ~usb_buttons[i].button;
        in->changed = true;
    }
    for (int i = 0; i < 8; i++) {
        if (usb_modifiers[i] != code) continue;
        in->modifiers = down ? in->modifiers | 1 << i : in->modifiers & ~(1 << i);
        in->changed = true;
    }
    for (size_t i = 0; i < sizeof usb_keys; i++) {
        if (usb_keys[i] != code) continue;
        uint8_t *place = (uint8_t *)memchr(in->down, i + 4, sizeof in->down);
        if (down && !place) place = (uint8_t *)memchr(in->down, 0, sizeof in->down);     // the seventh key at the same time does nothing
        if (place) *place = down ? i + 4 : 0;
        in->changed = true;
        break;
    }
}

static void look_again(struct input *in)                       // which keys are down right now
{
    uint8_t bits[KEY_MAX / 8 + 1] = { 0 };
    ioctl(in->line, EVIOCGKEY(sizeof bits), bits);
    in->modifiers = in->buttons = 0;
    memset(in->down, 0, sizeof in->down);
    for (int code = 1; code <= KEY_MAX; code++)
        if (has(bits, code)) key(in, code, true);
    in->changed = true;
}

static void report(struct input *in, struct keys *k, struct mouse *m)                  // that was all for this moment
{
    if (in->lost) look_again(in);
    in->lost = false;
    if (in->keyboard >= 0 && in->changed) keys_report(k, in->keyboard, in->modifiers, in->down, now());
    if (in->pointer >= 0 && (in->moved || in->changed || in->dx || in->dy || in->wheel || in->sideways)) {
        m->device = in->pointer;
        int x = in->x.value - in->x.minimum, y = in->y.value - in->y.minimum, w = in->x.maximum - in->x.minimum, h = in->y.maximum - in->y.minimum;
        if (in->glass) turn_place(m->turn, &x, &w, &y, &h);
        if (in->absolute) mouse_placed(m, x, w, y, h, in->buttons, in->wheel, in->sideways);
        else mouse_moved(m, in->dx, in->dy, in->buttons, in->wheel, in->sideways);
    }
    in->moved = in->changed = false;
    in->dx = in->dy = in->wheel = in->sideways = 0;
}

static void take(struct input *in, const struct input_event *e, struct keys *k, struct mouse *m)
{
    if (e->type == EV_SYN && e->code == SYN_DROPPED) in->lost = true;
    else if (e->type == EV_SYN && e->code == SYN_REPORT) report(in, k, m);
    else if (in->lost) return;
    else if (e->type == EV_KEY && e->value != 2) key(in, e->code, e->value);           // 2: it stays down. keys.c repeats by itself
    else if (e->type == EV_REL && e->code == REL_X) in->dx += e->value;
    else if (e->type == EV_REL && e->code == REL_Y) in->dy += e->value;
    else if (e->type == EV_REL && e->code == REL_WHEEL) in->wheel += e->value;
    else if (e->type == EV_REL && e->code == REL_HWHEEL) in->sideways += e->value;
    else if (e->type == EV_ABS && e->code == ABS_X) in->x.value = e->value, in->moved = true;
    else if (e->type == EV_ABS && e->code == ABS_Y) in->y.value = e->value, in->moved = true;
}

// ---- plugged in, and out

static int free_number(int input::*which, int size)
{
    for (int n = 0; n < size; n++) {
        bool taken = false;
        for (const struct input &in : all) taken |= *in.file && in.line >= 0 && in.*which == n;
        if (!taken) return n;
    }
    return -1;
}

static void gone(struct input *in, struct keys *k, struct mouse *m)
{
    if (in->line >= 0) {
        close(in->line);
        say("input: %s is gone", in->name);
        if (in->keyboard >= 0) keys_unplugged(k, in->keyboard);                       // whatever is down goes up: nobody else would tell us
        if (in->pointer >= 0) mouse_unplugged(m, in->pointer);
    }
    *in->file = 0;
}

static void open_it(struct input *in)                          // and see what it is
{
    char file[64];
    text(file, sizeof file, FOLDER "/%s", in->file);
    const int line = open(file, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    in->line = in->keyboard = in->pointer = in->lights = -1;
    if (line < 0) {
        if (errno == ENODEV || errno == ENXIO || errno == ENOENT) *in->file = 0;       // not yet, or not any more: ask again
        return;
    }
    uint8_t keys[KEY_MAX / 8 + 1] = { 0 }, places[ABS_MAX / 8 + 1] = { 0 }, moves[REL_MAX / 8 + 1] = { 0 }, is[INPUT_PROP_MAX / 8 + 1] = { 0 };
    ioctl(line, EVIOCGBIT(EV_KEY, sizeof keys), keys);
    ioctl(line, EVIOCGBIT(EV_ABS, sizeof places), places);
    ioctl(line, EVIOCGBIT(EV_REL, sizeof moves), moves);
    ioctl(line, EVIOCGPROP(sizeof is), is);
    if (ioctl(line, EVIOCGNAME(sizeof in->name - 1), in->name) < 0 || !*in->name) text(in->name, sizeof in->name, "input device");
    const bool typed = has(keys, KEY_A) || has(keys, KEY_KP1);
    const bool mouse = has(moves, REL_X) && has(moves, REL_Y) && has(keys, BTN_LEFT);
    in->absolute = has(places, ABS_X) && has(places, ABS_Y) && (has(keys, BTN_LEFT) || has(keys, BTN_TOUCH)) && !has(is, INPUT_PROP_POINTER) &&
                   !ioctl(line, EVIOCGABS(ABS_X), &in->x) && !ioctl(line, EVIOCGABS(ABS_Y), &in->y);       // the last one is for touch pads
    in->glass = in->absolute && has(is, INPUT_PROP_DIRECT) && has(keys, BTN_TOUCH);
    if (typed) in->keyboard = free_number(&input::keyboard, KEYBOARDS);
    if (mouse || in->absolute) in->pointer = free_number(&input::pointer, POINTERS);
    if (in->keyboard < 0 && in->pointer < 0) {
        if (typed || mouse || in->absolute) say("input: %s is one too many", in->name);
        close(line);
        return;
    }
    in->line = line;
    ioctl(line, EVIOCGRAB, 1);                                 // what somebody types is for us alone
    look_again(in);
    if (in->keyboard >= 0) say("input: %s (keyboard)", in->name);
    if (in->pointer >= 0) say("input: %s %s", in->name, in->glass ? "(touch screen)" : in->absolute ? "(points at a place)" : "(mouse)");
}

static void look_around(struct keys *k, struct mouse *m)       // twice a second
{
    struct stat s;
    DIR *folder = opendir(FOLDER);
    for (struct input &in : all) in.here = false;
    while (struct dirent *e = folder ? readdir(folder) : NULL) {
        if (strncmp(e->d_name, "event", 5) || strlen(e->d_name) >= sizeof all->file || fstatat(dirfd(folder), e->d_name, &s, 0)) continue;
        struct input *in = NULL, *room = NULL;
        for (struct input &one : all) {
            if (*one.file && !strcmp(one.file, e->d_name) && one.node == s.st_ino) in = &one;
            if (!*one.file && !room) room = &one;
        }
        if (!in && room) {
            int lines = 0;
            for (const struct input &one : all) lines += *one.file && one.line >= 0;
            if (lines == INPUTS) continue;
            in = room;
            *in = { };
            text(in->file, sizeof in->file, "%s", e->d_name);
            in->node = s.st_ino;
            open_it(in);
        }
        if (in) in->here = true;
    }
    if (folder) closedir(folder);
    for (struct input &in : all)
        if (*in.file && !in.here) gone(&in, k, m);
}

static void show_lights(void)                                  // on the keyboards: Num Lock, Caps Lock
{
    const uint8_t want = keys_lights(keyboard_lights);
    for (struct input &in : all) {
        if (!*in.file || in.line < 0 || in.keyboard < 0 || in.lights == want) continue;
        struct input_event e[3] = { };
        e[0].type = e[1].type = EV_LED, e[0].code = LED_NUML, e[1].code = LED_CAPSL;
        e[0].value = want & 1, e[1].value = want >> 1 & 1;
        in.lights = want;
        if (write(in.line, e, sizeof e) < 0) { }               // it has none
    }
}

// ---- for the main loop

void usb_start(const struct keys *k) { keyboard_lights = k; }

int input_lines(struct pollfd *to)
{
    int n = 0;
    for (const struct input &in : all)
        if (*in.file && in.line >= 0) to[n++] = { in.line, POLLIN, 0 };
    return n;
}

bool usb_events(struct keys *k, struct mouse *m)
{
    static uint32_t looked;
    bool any = false;
    if (!looked || now() - looked > 500) {
        look_around(k, m);
        looked = (now() - 1) | 1;
    }
    for (struct input &in : all) {
        struct input_event e[64];
        ssize_t n;
        if (!*in.file || in.line < 0) continue;
        while ((n = read(in.line, e, sizeof e)) > 0) {
            for (size_t i = 0; i < n / sizeof *e; i++) take(&in, &e[i], k, m);
            any = true;
            if (n < (ssize_t)sizeof e) break;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR) {
            gone(&in, k, m);
            any = true;
        }
    }
    show_lights();
    return any;
}
