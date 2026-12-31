/*
 * The three wires between this QEMU and the web page around it: the picture, the keyboard and mouse, the network cable.
 *
 * The functions marked KEEPALIVE are called by the page, on the browser's main thread. QEMU itself runs in a worker, and nothing here
 * may wait: so each direction is a ring with one writer and one reader, and a timer inside QEMU looks at them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/atomic.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/display/bcm2835_fb.h"
#include "hw/input/hid.h"
#include "net/net.h"
#include "system/system.h"
#include "ui/console.h"
#include "ui/input.h"
#include "hub.h"
#include <emscripten.h>

#pragma GCC diagnostic ignored "-Wmissing-prototypes"      /* only the page calls them */

/* ---- the picture: the page reads the memory that the Pi's firmware shows */

static struct { const uint32_t *px; uint32_t w, h, pitch; } monitor;
static uint32_t shown[1920 * 1080];         /* as a canvas wants it: red in the lowest byte */

void page_monitor(BCM2835FBState *s)        /* the Pi has asked for another size */
{
    BCM2835FBConfig *c = &s->config;
    qatomic_store_release(&monitor.px, NULL);
    if (c->bpp != 32 || c->pixo || c->xres * c->yres > ARRAY_SIZE(shown)) {
        return;                             /* only what Cat Lab OS uses: 0x00RRGGBB */
    }
    MemoryRegionSection part = memory_region_find(s->dma_mr, c->base, bcm2835_fb_get_size(c));
    if (!part.mr) {
        return;
    }
    monitor.w = c->xres;
    monitor.h = c->yres;
    monitor.pitch = bcm2835_fb_get_pitch(c) / 4;
    qatomic_store_release(&monitor.px, (uint32_t *)((uint8_t *)memory_region_get_ram_ptr(part.mr) + part.offset_within_region));
    memory_region_unref(part.mr);
}

EMSCRIPTEN_KEEPALIVE int page_width(void) { return monitor.w; }
EMSCRIPTEN_KEEPALIVE int page_height(void) { return monitor.h; }
EMSCRIPTEN_KEEPALIVE uint32_t *page_picture(void) { return shown; }

EMSCRIPTEN_KEEPALIVE int page_look(void)    /* the picture since the last look: 0 the same, 1 changed but still (nearly) black, 2 changed; -1: there is none */
{
    const uint32_t *px = qatomic_load_acquire(&monitor.px);
    uint32_t *to = shown, changed = 0, light = 0;
    if (!px) {
        return -1;
    }
    for (uint32_t y = 0; y < monitor.h; y++, px += monitor.pitch, to += monitor.w) {
        for (uint32_t x = 0; x < monitor.w; x++) {
            uint32_t p = px[x];
            uint32_t q = 0xff000000 | (p & 0xff) << 16 | (p & 0xff00) | (p >> 16 & 0xff);
            changed |= q ^ to[x];
            light += (p & 0xc0c0c0) != 0;
            to[x] = q;
        }
    }
    return !changed ? 0 : light > 1000 ? 2 : 1;
}

/* ---- keyboard and mouse */

enum { KEY, POINT, BUTTON };                /* KEY: Linux's number, down?  POINT: x, y, width, height  BUTTON: 0 left 1 middle 2 right 3 up 4 down, down? */
static struct { int what, a, b, c, d; } events[256];
static unsigned events_in, events_out;

EMSCRIPTEN_KEEPALIVE int page_event(int what, int a, int b, int c, int d)      /* 0: no room now, come again */
{
    if (events_in - qatomic_load_acquire(&events_out) == ARRAY_SIZE(events)) {
        return 0;
    }
    events[events_in % ARRAY_SIZE(events)] = (typeof(events[0])){ what, a, b, c, d };
    qatomic_store_release(&events_in, events_in + 1);
    return 1;
}

/*
 * QEMU's keyboard and tablet remember 16 events, and silently lose what comes when they are full: also that a key went up, and the Pi then
 * repeats it for ever. And a movement is put on top of an unread click, which then happens at another place. This Pi may read nothing for a
 * second, so keys and clicks wait here for room, and a movement until all is read; of movements in a row only the last one counts.
 */
static HIDState *hid[HID_KEYBOARD + 1];
void page_hid(HIDState *hs) { hid[hs->kind] = hs; }            /* from hw/input/hid.c: a new keyboard or tablet */

static bool has_room(int what)
{
    HIDState *hs = hid[what == KEY ? HID_KEYBOARD : HID_TABLET];
    return !hs || hs->n < (what == POINT ? 1 : QUEUE_LENGTH - 3);     /* one key is up to 3 codes */
}

static void take_events(void)
{
    unsigned in = qatomic_load_acquire(&events_in);
    while (events_out != in) {
        typeof(events[0]) e = events[events_out % ARRAY_SIZE(events)];
        if (e.what == POINT && events_out + 1 != in && events[(events_out + 1) % ARRAY_SIZE(events)].what == POINT) {
            qatomic_store_release(&events_out, events_out + 1);
            continue;
        }
        if (!has_room(e.what)) {
            return;                         /* in their order: a click stays behind the key before it */
        }
        qatomic_store_release(&events_out, events_out + 1);
        if (e.what == KEY) {
            qemu_input_event_send_key_linux(NULL, e.a, e.b);
            continue;
        }
        if (e.what == POINT) {
            qemu_input_queue_abs(NULL, INPUT_AXIS_X, e.a, 0, e.c);
            qemu_input_queue_abs(NULL, INPUT_AXIS_Y, e.b, 0, e.d);
        } else {
            qemu_input_queue_btn(NULL, e.a, e.b);   /* InputButton begins with these five, in this order */
        }
        qemu_input_event_sync();
    }
}

/* ---- the network cable: whole Ethernet frames */

typedef struct { uint32_t len; uint8_t data[1532]; } Frame;
typedef struct { Frame at[128]; unsigned in, out; } Cable;
static Cable from_pi, to_pi;
static NetClientState *plug;

static Frame *frame_free(Cable *c)
{
    return c->in - qatomic_load_acquire(&c->out) == ARRAY_SIZE(c->at) ? NULL : &c->at[c->in % ARRAY_SIZE(c->at)];
}

static Frame *frame_next(Cable *c)
{
    return c->out == qatomic_load_acquire(&c->in) ? NULL : &c->at[c->out % ARRAY_SIZE(c->at)];
}

/* The page reads a frame from here (length in the first 4 bytes), then says that it is done; or writes one here, then sends it */
EMSCRIPTEN_KEEPALIVE Frame *page_frame_from_pi(void) { return frame_next(&from_pi); }
EMSCRIPTEN_KEEPALIVE void page_frame_done(void) { qatomic_store_release(&from_pi.out, from_pi.out + 1); }
EMSCRIPTEN_KEEPALIVE Frame *page_frame_to_pi(void) { return frame_free(&to_pi); }
EMSCRIPTEN_KEEPALIVE void page_frame_send(void) { qatomic_store_release(&to_pi.in, to_pi.in + 1); }

static ssize_t pi_sends(NetClientState *nc, const uint8_t *data, size_t len)
{
    Frame *f = frame_free(&from_pi);
    if (f && len <= sizeof f->data) {       /* otherwise it is lost, as on a real cable */
        f->len = len;
        memcpy(f->data, data, len);
        qatomic_store_release(&from_pi.in, from_pi.in + 1);
    }
    return len;
}

static NetClientInfo info = {
    .type = NET_CLIENT_DRIVER_SOCKET,       /* the hub only wants to hear that this is not a network card */
    .size = sizeof(NetClientState),
    .receive = pi_sends,
};

/* ---- */

static QEMUTimer *timer;
static unsigned ticks, pi_ms;

EMSCRIPTEN_KEEPALIVE unsigned page_ticks(void) { return qatomic_read(&ticks); }   /* does QEMU still run? When it ends by itself, nothing else tells the page */
EMSCRIPTEN_KEEPALIVE unsigned page_clock(void) { return qatomic_read(&pi_ms); }   /* the Pi's clock, in ms: with -icount it goes slower than the visitor's */

static void tick(void *opaque)
{
    Frame *f;
    qatomic_set(&ticks, ticks + 1);
    qatomic_set(&pi_ms, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL));
    take_events();
    while (plug && (f = frame_next(&to_pi)) && qemu_can_send_packet(plug)) {
        qemu_send_packet(plug, f->data, MIN(f->len, sizeof f->data));
        qatomic_store_release(&to_pi.out, to_pi.out + 1);
    }
    timer_mod(timer, qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 4);
}

static void ready(Notifier *n, void *opaque)        /* the machine is built, and has not started */
{
    if (qemu_find_netdev("cable")) {                /* -netdev hubport,id=cable,hubid=0 */
        plug = qemu_new_net_client(&info, NULL, "page", "page");
        net_hub_add_port(0, NULL, plug);
    }
    timer = timer_new_ms(QEMU_CLOCK_REALTIME, tick, NULL);
    tick(NULL);
}

static Notifier notifier = { .notify = ready };
static void page_init(void) { qemu_add_machine_init_done_notifier(&notifier); }
type_init(page_init)
