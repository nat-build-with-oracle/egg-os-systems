// USB mice, tablets and touch screens. A report descriptor (HID 1.11, chapter 6.2.2) says what each bit of a device's reports is;
// this finds the bits that matter for pointing, and then reads them. Both come from whatever somebody plugged in.
#include "core.h"

// The items of a descriptor, without their size
enum { INPUT = 0x80, COLLECTION = 0xa0, END_COLLECTION = 0xc0, USAGE = 0x08, USAGE_MIN = 0x18, USAGE_MAX = 0x28,
       USAGE_PAGE = 0x04, LOGICAL_MIN = 0x14, LOGICAL_MAX = 0x24, REPORT_SIZE = 0x74, REPORT_ID = 0x84, REPORT_COUNT = 0x94,
       PUSH = 0xa4, POP = 0xb4 };
enum { CONSTANT = 1, VARIABLE = 2, RELATIVE = 4, NULL_STATE = 64 };            // flags of an Input item

// Usages, from the HID Usage Tables: their page is in the upper half
enum { POINTER = 0x00010001, MOUSE = 0x00010002, X = 0x00010030, Y = 0x00010031, WHEEL = 0x00010038,
       BUTTON = 0x00090001,                                    // the left one; the right one and the middle one follow
       AC_PAN = 0x000c0238,                                    // the wheel turned sideways
       DIGITIZER = 0x000d0001,                                 // up to WHITE_BOARD: a pen, a light pen, and these
       TOUCH_SCREEN = 0x000d0004, TOUCH_PAD = 0x000d0005, WHITE_BOARD = 0x000d0006, TIP_SWITCH = 0x000d0042,
       CONTACT = 0x000d0051 };                                 // the number of a finger, for as long as it touches

#define LONGEST (16384 * 8)                                    // bits of a report: as many as Linux takes
#define OTHERS 60                                              // reports of other fingers until the one that we follow has gone. A
                                                               // finger that lies still is skipped: up to 19 were recorded (eGalax)

struct item { int tag, bits; uint32_t data; };
struct globals {                                               // what holds from item to item until it changes
    uint32_t page, size, count, report, high;
    int32_t low;
    int high_bits;                                             // only "low" tells whether "high" has a sign
};
struct usages { uint32_t first, last; bool whole; };           // whole: it was written with its page
struct parser {
    const uint8_t *at;
    size_t left;
    struct globals now, saved[4];                              // as many as Linux has room for
    int saves, depth;                                          // depth: how many collections are open
    uint32_t thing;                                            // what the outermost of them is, or 0
    struct usages usage[32];                                   // of the values in the next main item
    int usages;
    uint32_t from, flags;                                      // from: the last USAGE_MIN; flags: of the Input item we are at,
    int bit, bits[256];                                        // whose values begin at this bit; bits: of each report, so far
};

static int32_t with_sign(uint32_t v, int bits)                 // a number of so many bits; 0 bits: it has no sign
{
    uint32_t sign = bits ? 1u << (bits - 1) : 0;
    return (int32_t)((v ^ sign) - sign);
}

static bool next_item(struct parser *p, struct item *i)
{
    static const uint8_t sizes[] = { 0, 1, 2, 4 };
    if (!p->left) return false;
    int head = *p->at;
    size_t size = sizes[head & 3];
    if (head == 0xfe) size = p->left > 1 ? 2u + p->at[1] : p->left;            // a "long item": nobody has given it a use yet
    if (size >= p->left) return false;
    *i = (struct item){ .tag = head & 0xfc, .bits = (int)size * 8 };
    for (size_t n = 0; n < size && n < 4; n++) i->data |= (uint32_t)p->at[1 + n] << 8 * n;
    p->at += 1 + size;
    p->left -= 1 + size;
    return true;
}

static uint32_t with_page(const struct parser *p, uint32_t usage) { return p->now.page << 16 | (usage & 0xffff); }

static void add_usages(struct parser *p, uint32_t first, uint32_t last, bool whole)
{
    if (!whole) first = with_page(p, first), last = with_page(p, last);
    if (first > last || p->usages == sizeof p->usage / sizeof *p->usage) return;
    p->usage[p->usages++] = (struct usages){ first, last, whole };
}

static void last_page(struct parser *p)                        // a page that comes after its usages counts for them, too
{
    for (int i = p->usages - 1; i >= 0; i--) {
        struct usages *u = &p->usage[i];
        if (u->whole) continue;
        if (u->first == with_page(p, u->first)) return;
        u->first = with_page(p, u->first);
        u->last = with_page(p, u->last);
    }
}

static bool remember(struct parser *p, const struct item *i)   // what is said about the next main items. false: it makes no sense
{
    struct globals *g = &p->now;
    switch (i->tag) {
    case USAGE_PAGE: g->page = i->data; break;
    case LOGICAL_MIN: g->low = with_sign(i->data, i->bits); break;
    case LOGICAL_MAX: g->high = i->data, g->high_bits = i->bits; break;
    case REPORT_SIZE: g->size = i->data; break;
    case REPORT_COUNT: g->count = i->data; break;
    case REPORT_ID: g->report = i->data; return i->data <= 255;
    case PUSH:
        if (p->saves == sizeof p->saved / sizeof *p->saved) return false;
        p->saved[p->saves++] = *g;
        break;
    case POP:
        if (!p->saves) return false;
        *g = p->saved[--p->saves];
        break;
    case USAGE: add_usages(p, i->data, i->data, i->bits > 16); break;
    case USAGE_MIN: p->from = i->data; break;
    case USAGE_MAX: add_usages(p, p->from, i->data, i->bits > 16); break;
    }
    return true;
}

static bool add_bits(struct parser *p)                         // to the report that has these values. false: it is too long
{
    int *bits = &p->bits[p->now.report];
    if (p->now.count > LONGEST / p->now.size) return false;
    int more = (int)(p->now.size * p->now.count);
    p->bit = *bits ? *bits : p->now.report ? 8 : 0;            // it begins with its number, if it has one
    if (p->bit + more > LONGEST) return false;
    *bits = p->bit + more;
    return true;
}

static int which(const struct parser *p, uint32_t usage)       // of the values has this usage? -1: none
{
    uint32_t n = 0;
    for (int i = 0; i < p->usages; i++) {
        uint32_t first = p->usage[i].first, more = p->usage[i].last - first, room = p->now.count - 1 - n;
        if (usage >= first && usage - first <= more) return usage - first <= room ? (int)(n + usage - first) : -1;
        if (more >= room) return -1;                           // more usages than values: the rest means nothing
        n += more + 1;
    }
    return -1;
}

static bool next_input(struct parser *p)                       // on to the next values in a report. false: there are no more
{
    struct item i;
    p->usages = 0, p->from = 0;
    while (next_item(p, &i)) {
        if (i.tag & 0x0c) {                                    // not a main item
            if (!remember(p, &i)) return false;
            continue;
        }
        last_page(p);
        if (i.tag == INPUT && p->now.size && p->now.count) {
            p->flags = i.data;
            return add_bits(p);
        }
        if (i.tag == COLLECTION && !p->depth++) p->thing = p->usages ? p->usage[0].first : 0;
        if (i.tag == END_COLLECTION && p->depth && !--p->depth) p->thing = 0;
        p->usages = 0, p->from = 0;
    }
    return false;
}

static bool is_mouse(const struct parser *p) { return p->thing == POINTER || p->thing == MOUSE; }

// Are these values more than padding, and do they belong to something that points? A touch pad does not: its places are not those
// of the screen, and until somebody asks for them it says that it is a mouse.
static bool points(const struct parser *p)
{
    bool digitizer = p->thing >= DIGITIZER && p->thing <= WHITE_BOARD && p->thing != TOUCH_PAD;
    return (is_mouse(p) || digitizer) && (p->flags & (CONSTANT | VARIABLE)) == VARIABLE && p->now.size <= 32;
}

static int position(const struct parser *p, int n) { return p->bit + n * (int)p->now.size; }     // of the n-th of the values

static bool take(struct hid_field *f, const struct parser *p, uint32_t usage)
{
    int n = which(p, usage);
    if (f->bits || n < 0) return false;                        // the first one counts: of ten fingers, too
    *f = (struct hid_field){ .bit = position(p, n), .bits = (int)p->now.size, .count = 1, .low = p->now.low,
                             .high = with_sign(p->now.high, p->now.low < 0 ? p->now.high_bits : 0) };
    return true;
}

static void take_all(struct hid_pointer *h, const struct parser *p)
{
    struct hid_field *b = &h->buttons;
    bool relative = p->flags & RELATIVE;
    if (take(&h->x, p, X)) h->absolute = !relative, h->null = p->flags & NULL_STATE;
    take(&h->y, p, Y);
    take(&h->touch, p, TIP_SWITCH);
    if (take(&h->contact, p, CONTACT)) h->contact.count = (int)p->now.count;
    else if (which(p, CONTACT) >= 0) h->contact.count = 2;     // or more
    if (relative) take(&h->wheel, p, WHEEL), take(&h->sideways, p, AC_PAN);
    take(b, p, BUTTON);
    for (int n; b->bits && b->count < 32 && (n = which(p, BUTTON + b->count)) >= 0; b->count++)
        if (b->bits != (int)p->now.size || b->bit + b->count * b->bits != position(p, n)) break;
}

int hid_parse(struct hid_pointer *list, int max, const uint8_t *descriptor, size_t n)
{
    struct parser p = { .at = descriptor, .left = n };
    int found = 0, good = 0, longest = 0;
    for (int i = 0; i < max; i++) list[i] = (struct hid_pointer){ 0 };
    while (next_input(&p)) {
        int i = 0, report = (int)p.now.report;
        while (i < found && list[i].report != report) i++;
        if (!points(&p) || i == max) continue;
        if (i == found) list[found++] = (struct hid_pointer){
            .report = report, .kind = is_mouse(&p) ? HID_MOUSE : p.thing == TOUCH_SCREEN ? HID_FINGER : HID_PEN };
        take_all(&list[i], &p);
    }
    for (int i = 0; i < 256; i++)
        if (p.bits[i] > longest) longest = p.bits[i];
    for (int i = 0; i < found; i++) {
        struct hid_pointer *h = &list[i];
        bool moves = h->x.bits && h->y.bits, clicks = h->buttons.bits || h->wheel.bits || h->sideways.bits;
        if (!moves && (h->kind != HID_MOUSE || h->x.bits || h->y.bits || h->touch.bits || !clicks)) continue;
        if (h->contact.count != 1 || !h->touch.bits) h->contact.bits = h->contact.count = 0;           // the first finger is enough
        list[good] = *h;
        list[good++].bytes = (longest + 7) / 8;                // a USB request has to be that long, whatever comes
    }
    return good;
}

struct report {
    const uint8_t *at;
    size_t n;
    bool cut;                                                  // it ends before something that we want from it
};

static int64_t value(struct report *r, const struct hid_field *f, int n)           // the n-th in a row; 0 if there is none
{
    uint32_t v = 0;
    size_t bit = (size_t)(f->bit + n * f->bits);
    for (int i = 0; i < f->bits; i++, bit++) {
        if (bit / 8 < r->n) v |= (uint32_t)(r->at[bit / 8] >> bit % 8 & 1) << i;
        else r->cut = true;
    }
    return f->low < 0 ? with_sign(v, f->bits) : (int64_t)v;
}

static bool place(struct report *r, const struct hid_field *f, bool null, int *at, int *end)     // at: 0 to end. false: nowhere
{
    int64_t v = value(r, f, 0), low = f->low, high = low < 0 ? f->high : (int64_t)(uint32_t)f->high;
    if (high <= low || (null && (v < low || v > high))) return false;
    v = v < low ? low : v > high ? high : v;
    int half = high - low > INT32_MAX;                         // the whole range of 32 bits does not fit into an int
    *at = (int)((v - low) >> half);
    *end = (int)((high - low) >> half);
    return true;
}

// Some screens tell of one finger in each report, in turn. The first one that touches is the pointer, until it goes. Its last report
// may have got lost: when only others came for a while, it is let go of.
static bool another(struct mouse *m, uint32_t finger, bool touches)
{
    struct held *d = &m->held[m->device];
    if (d->touches && d->finger != finger) {
        if (++d->others == OTHERS) mouse_unplugged(m, m->device);
        return true;
    }
    d->finger = finger, d->touches = touches, d->others = 0;
    return false;
}

bool hid_read(const struct hid_pointer *h, const uint8_t *report, size_t n, struct mouse *m)
{
    static const uint8_t vnc[] = { 1, 4, 2 };                  // USB counts left, right, middle
    if (!h->bytes || !n || (h->report && *report != h->report)) return false;
    struct report r = { .at = report, .n = n };
    bool clicks = h->buttons.bits || h->touch.bits, touch = value(&r, &h->touch, 0);       // another report may tell the buttons

    int buttons = clicks ? touch : m->held[m->device].buttons;
    int wheel = (int)value(&r, &h->wheel, 0), sideways = (int)value(&r, &h->sideways, 0);
    for (int i = 0; i < 3 && i < h->buttons.count; i++)
        if (value(&r, &h->buttons, i)) buttons |= vnc[i];
    if (!h->absolute) {
        int dx = (int)value(&r, &h->x, 0), dy = (int)value(&r, &h->y, 0);
        if (!r.cut) mouse_moved(m, dx, dy, buttons, wheel, sideways);
        return !r.cut;
    }
    int x = 0, end_x = 0, y = 0, end_y = 0;
    bool has_x = place(&r, &h->x, h->null, &x, &end_x), has_y = place(&r, &h->y, h->null, &y, &end_y);
    uint32_t finger = (uint32_t)value(&r, &h->contact, 0);
    if (r.cut) return false;
    if (h->contact.bits && another(m, finger, touch)) return true;
    // A finger that has gone is nowhere. A pen hovers before it touches, and may say 0, 0 when it goes away. There is a bit for
    // that, "In Range", but some tablets use it the other way round.
    bool gone = h->touch.bits && !touch && (h->kind == HID_FINGER || (!x && !y));
    if (h->kind == HID_FINGER) turn_place(m->turn, &x, &end_x, &y, &end_y);
    if (has_x && has_y && !gone) mouse_placed(m, x, end_x, y, end_y, buttons, wheel, sideways);
    else mouse_moved(m, 0, 0, buttons, wheel, sideways);
    return true;
}
