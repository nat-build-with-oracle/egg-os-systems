// From rpi-vnc-baremetal. Anything that somebody may plug in: a report descriptor, and then reports for it. The input is 2 bytes, the length of the
// descriptor; the descriptor; and each report after one byte with its length. Seeds: "hid DIRECTORY", the program made of
// test/hid.c, writes real devices in this form.
#include "../src/core/core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 3                                                 // reports: some devices have more, so that the list is full
#define MUST(what) do { if (!(what)) { fprintf(stderr, "line %d: not true: %s\n", __LINE__, #what); abort(); } } while (0)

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
    int longest = hid_longest(descriptor, n), up, down;
    MUST(longest >= 0 && (!count || longest == list->bytes));
    int report = hid_volume(descriptor, n, &up, &down);
    MUST(report >= 0 && report <= 256);
    MUST(!report || (up >= 0 && down >= 0 && up < 8 * longest && down < 8 * longest));
    free(descriptor);

    struct pointer m = { .w = size % 4 ? 1920 : 1, .h = size % 3 ? 1080 : 1 };
    for (data += 2 + n, size -= 2 + n; size; data += n, size -= n) {
        n = *data++, size--;
        if (n > size) n = size;
        struct pointer before = m;
        uint8_t *report = copy(data, n);
        bool ok = false;
        for (int i = 0; i < count && !ok; i++) ok = hid_read(&list[i], report, n, &m);
        free(report);
        MUST(m.x >= 0 && m.x < m.w && m.y >= 0 && m.y < m.h && !(m.buttons & ~7));
        MUST(m.wheel - before.wheel <= 20 && before.wheel - m.wheel <= 20);
        bool other = m.x != before.x || m.y != before.y || m.buttons != before.buttons || m.wheel != before.wheel;
        MUST(m.moves == before.moves + other && (ok || !other));
        MUST(!ok || n);
    }
    return 0;
}
