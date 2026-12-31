#include "special.h"
#include "shared.h"
#include "wasi.h"
#include <stdbool.h>
#include <string.h>

enum { ACCESS = 2, FAULT = 21, INVAL = 28, MSGSIZE = 35, NODEV = 43 };         // errors, by the numbers of WASI
static struct shared *const s = (struct shared *)SHARED_AT;
static uint8_t *memory;
static size_t size;
typedef uint32_t __attribute__((aligned(1), may_alias)) pixel; // a program may have them anywhere

static void *piece(uint64_t at, uint64_t n) { return at <= size && n <= size - at ? memory + at : NULL; }

// ---- pictures. There are three pages: one is on the monitor, one may be on its way there, and the third is for the next picture

static void wait_for_last(void)                                // until the last picture is on the monitor
{
    while (s->shown != s->show || outside_now() < s->shown_at) outside_wait(s->shown != s->show ? UINT64_MAX : s->shown_at);
}

static uint32_t screen(uint64_t width, uint64_t height)
{
    uint32_t *const w = piece(width, 4), *const h = piece(height, 4);
    if (!w || !h) return FAULT;
    memcpy(w, (const void *)&s->width, 4), memcpy(h, (const void *)&s->height, 4);
    return s->pages ? 0 : NODEV;
}

static uint32_t show(uint64_t at, uint32_t w, uint32_t h)
{
    static uint32_t line[4096], was[8];                        // was: the size of the picture that lies in each page
    const uint32_t width = s->width, height = s->height, pages = s->pages, last = s->show, page = ((last & 255) + 1) % (pages ? pages : 1);
    if (!pages) return NODEV;
    if (!w || !h || w > width || h > height || width > 4096 || page >= 8) return INVAL;
    const pixel *from = piece(at, (uint64_t)w * h * 4);
    if (!from) return FAULT;
    const uint32_t by = width / w < height / h ? width / w : height / h, left = (width - w * by) / 2, top = (height - h * by) / 2;
    char *const to = (char *)PIXELS_AT + (size_t)page * height * s->pitch;
    if (pages < 3) wait_for_last();
    if (was[page] != (w << 16 | h)) {
        for (uint32_t y = 0; y < height; y++) memset(to + (size_t)y * s->pitch, 0, (size_t)width * 4);
        was[page] = w << 16 | h;
    }
    for (uint32_t y = 0; y < h; y++, from += w) {
        const void *row = from;
        if (by > 1) {
            uint32_t *p = line;
            for (uint32_t x = 0; x < w; x++) for (uint32_t i = 0; i < by; i++) *p++ = from[x];
            row = line;
        }
        for (uint32_t i = 0; i < by; i++) memcpy(to + (size_t)(top + y * by + i) * s->pitch + left * 4, row, (size_t)w * by * 4);
    }
    if (pages >= 3) wait_for_last();
    __atomic_store_n(&s->show, ((last >> 8) + 1) << 8 | page, __ATOMIC_RELEASE);
    return 0;
}

static uint64_t frame(void)                                    // when the picture that comes next will be on the monitor, if it is ready by then
{
    if (s->pages) wait_for_last();
    const uint64_t from = s->turn_from, length = s->turn_length ? s->turn_length : 16666667, now = outside_now();
    return from + (now > from ? (now - from) / length + 1 : 0) * length;
}

// ---- the network: one request at a time, and the kernel makes it

static uint32_t get(uint64_t url, uint64_t length, uint64_t to, uint64_t room, uint64_t answer)
{
    const char *const from = piece(url, length);
    char *const put = piece(to, room), *const says = piece(answer, 8);
    if (!from || !put || !says) return FAULT;
    if (!length || length >= PATH_ROOM) return INVAL;
    memcpy(s->get_path, from, length), s->get_path[length] = 0;
    const uint32_t mine = s->get + 1;
    __atomic_store_n(&s->get, mine, __ATOMIC_RELEASE);
    while (__atomic_load_n(&s->get_done, __ATOMIC_ACQUIRE) != mine) outside_wait(UINT64_MAX);
    if (s->get_error) return s->get_error;
    const uint32_t n = s->get_size;
    memcpy(put, s->get_bytes, n < room ? n : room);
    memcpy(says, (const uint32_t[]){ s->get_status, n }, 8);
    return n > room ? MSGSIZE : 0;
}

void special_call(int number, uint8_t *of, size_t n, uint64_t *a)
{
    memory = of, size = n;
    switch (number) {
    case 0: a[0] = screen((uint32_t)a[0], (uint32_t)a[1]); break;
    case 1: a[0] = show((uint32_t)a[0], (uint32_t)a[1], (uint32_t)a[2]); break;
    case 2: a[0] = frame(); break;
    case 3: a[0] = s->button; break;
    case 4: a[0] = get((uint32_t)a[0], (uint32_t)a[1], (uint32_t)a[2], (uint32_t)a[3], (uint32_t)a[4]); break;
    }
}
