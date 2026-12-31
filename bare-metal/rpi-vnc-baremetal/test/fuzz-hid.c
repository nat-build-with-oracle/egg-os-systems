// Anything that somebody may plug in: a report descriptor, and then reports for it. The input is 2 bytes, the length of the
// descriptor; the descriptor; and each report after one byte with its length. An empty one: another device goes on, which was
// unplugged before; what the others hold stays down. Seeds: "hid DIRECTORY", the program made of
// test/hid.c, writes real devices in this form.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 3                                                 // reports: some devices have more, so that the list is full
#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

static struct { int count, x, y, buttons; } last;              // what the server knows; count: messages for this report

static void note(void *ctx, int x, int y, int buttons)
{
    const struct mouse *m = ctx;
    MUST(x >= 0 && x < m->w && y >= 0 && y < m->h);
    MUST(!(buttons & ~0x7f));
    MUST((x == last.x && y == last.y) || buttons == last.buttons);                 // it moves, or it presses
    MUST(++last.count <= 42);                                  // a move, the buttons, and 20 steps of the wheel
    last.x = x, last.y = y, last.buttons = buttons;
}

static void check_field(const struct hid_pointer *p, const struct hid_field *f, int most)
{
    MUST(f->bits >= 0 && f->bits <= 32 && f->count >= 0 && f->count <= most);
    if (!f->bits) return;
    MUST(f->count && f->bit + f->bits * f->count <= p->bytes * 8);
    MUST(f->bit >= (p->report ? 8 : 0));                       // the first byte is the number of the report
}

static void check(const struct hid_pointer *p)
{
    MUST(p->report >= 0 && p->report <= 255 && p->bytes > 0 && p->bytes <= 16384);
    MUST(!p->x.bits == !p->y.bits && (p->x.bits || p->buttons.bits || p->wheel.bits || p->sideways.bits));
    MUST(!p->buttons.bits == !p->buttons.count);
    check_field(p, &p->buttons, 32);
    check_field(p, &p->x, 1);
    check_field(p, &p->y, 1);
    check_field(p, &p->wheel, 1);
    check_field(p, &p->sideways, 1);
    check_field(p, &p->touch, 1);
    check_field(p, &p->contact, 1);
    MUST(!p->contact.bits || p->touch.bits);
}

static uint8_t *copy(const uint8_t *from, size_t n) { return memcpy(malloc(n), from, n); }     // one byte too far is noticed

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2) return 0;
    size_t n = data[0] << 8 | data[1];
    if (n > size - 2) n = size - 2;
    struct hid_pointer list[MOST];
    uint8_t *descriptor = copy(data + 2, n);
    int count = hid_parse(list, MOST, descriptor, n);
    MUST(count >= 0 && count <= MOST);
    for (int i = 0; i < count; i++) check(&list[i]);
    free(descriptor);

    struct mouse m = { .send = note, .ctx = &m };
    mouse_monitor(&m, size % 4 ? 1920 : 1, size % 3 ? 1080 : 1);
    last.x = m.x, last.y = m.y, last.buttons = 0;
    for (data += 2 + n, size -= 2 + n; size; data += n, size -= n) {
        n = *data++, size--;
        if (n > size) n = size;
        struct mouse before = m;
        uint8_t *report = copy(data, n);
        last.count = 0;
        bool ok = false;
        for (int i = 0; i < count && !ok; i++) ok = hid_read(&list[i], report, n, &m);
        free(report);
        MUST(m.x >= 0 && m.x < m.w && m.y >= 0 && m.y < m.h && !(m.buttons & ~7));
        MUST(ok || (!last.count && m.x == before.x && m.y == before.y && m.buttons == before.buttons && m.moved == before.moved));
        MUST(!ok || n);
        if (!n) mouse_unplugged(&m, (m.device + 1) % POINTERS);
        int held = 0;
        for (int i = 0; i < POINTERS; i++) held |= m.held[i].buttons;
        MUST(m.buttons == held && (n || !m.held[m.device].buttons));
        if (n % 2) continue;                                   // the main loop flushes only now and then
        mouse_flush(&m);
        MUST(!m.moved && last.x == m.x && last.y == m.y && last.buttons == m.buttons);
    }
    last.count = 0;
    for (int i = 0; i < POINTERS; i++) mouse_unplugged(&m, i);
    MUST(!m.buttons && !last.buttons);
    return 0;
}
