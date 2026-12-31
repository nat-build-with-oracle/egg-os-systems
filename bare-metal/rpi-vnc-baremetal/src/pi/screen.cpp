// The monitor. Its connector belongs to the firmware, which gives us memory and shows what is in it. We draw into other memory, where
// reading is fast and nobody sees half of a picture, and copy from there what has changed.
#include "pi.h"
#include <circle/armv8mmu.h>
#include <circle/bcmpropertytags.h>
#include <circle/translationtable64.h>
#include <stdlib.h>
#include <string.h>

struct canvas screen;
int screen_turned;
static uintptr_t shown;                                        // the memory that the firmware shows
static size_t pitch;                                           // bytes from one of its rows to the next
static int rows;

static bool ask(int w, int h, int rotate)                      // for a picture of this size
{
    uint32_t m[] = {                                           // each question: its number, room for the answer, length; values
        0x48003, 8, 8, (uint32_t)w, (uint32_t)h,               //  0: the size of the picture
        0x48004, 8, 8, (uint32_t)w, (uint32_t)h,               //  5: and of its memory
        0x48009, 8, 8, 0, 0,                                   // 10: starting in the corner
        0x48005, 4, 4, 32,                                     // 15: bits of a pixel
        0x48006, 4, 4, 0,                                      // 19: blue in the lowest byte: 0x00RRGGBB
        0x48007, 4, 4, 2,                                      // 23: the highest byte means nothing
        0x40001, 8, 4, 4096, 0,                                // 27: where its memory is, and how much
        0x40008, 4, 0, 0,                                      // 32: the pitch
    };
    CBcmPropertyTags firmware;
    if (!firmware.GetTags(m, sizeof m)) return false;
    uintptr_t at = m[30] & 0x3FFFFFFF;                         // as the ARM sees it
    size_t size = m[31];
    w = m[3];
    h = m[4];
    pitch = m[35];
    if (!at || w < 1 || h < 1 || m[18] != 32 || pitch < (size_t)w * 4 || size < pitch * h) return false;
    shown = at;
    rows = h;
    screen_turned = rotate < 0 ? (h > w) * 90 : rotate;
    const bool side = screen_turned % 180;
    screen = { (uint32_t *)calloc((size_t)w * h, 4), side ? h : w, side ? w : h };
    return screen.px;
}

// Circle treats this memory like the registers of a chip: each write waits for the one before. As "normal memory without a cache" the
// processor may collect them, which is many times faster.
static void collect_writes(void)
{
    uint64_t kinds, table;
    asm volatile("mrs %0, mair_el1; mrs %1, ttbr0_el1" : "=r"(kinds), "=r"(table));
    asm volatile("msr mair_el1, %0; isb" : : "r"(kinds | 0x44ul << 24));                // kind 3: Circle has only 0 to 2
    auto level2 = (TARMV8MMU_LEVEL2_DESCRIPTOR *)table;
    for (uint64_t page = shown >> 16; page <= (shown + pitch * rows - 1) >> 16; page++) {
        auto entry = (TARMV8MMU_LEVEL3_DESCRIPTOR *)((uint64_t)level2[page / 8192].Table.TableAddress << 16) + page % 8192;
        TARMV8MMU_LEVEL3_DESCRIPTOR changed = *entry;
        if (changed.Page.AttrIndx != ATTRINDX_DEVICE) continue;
        changed.Page.AttrIndx = 3;
        *(volatile uint64_t *)entry = 0;                       // a page may not change while the processor remembers how it was
        asm volatile("dsb ish; tlbi vaae1is, %0; dsb ish; isb" : : "r"(page << 4));
        memcpy(entry, &changed, sizeof changed);
        asm volatile("dsb ish; isb");
    }
}

bool screen_open(int w, int h, int rotate)
{
    if (!w || !h) {
        uint32_t m[] = { 0x40003, 8, 0, 0, 0 };                // the size of what the monitor gets now
        CBcmPropertyTags firmware;
        bool known = firmware.GetTags(m, sizeof m) && m[3] >= 400 && m[4] >= 400 && (m[3] >= 640 || m[4] >= 640);
        w = known ? m[3] : 1920;
        h = known ? m[4] : 1080;
        turn_fit(&w, &h);                                      // the firmware makes it larger again
    }
    if (!ask(w, h, rotate) && !ask(1920, 1080, rotate) && !ask(1280, 720, rotate)) return false;
    collect_writes();
    return true;
}

void screen_show(struct rect r)
{
    typedef uint64_t __attribute__((may_alias)) two;           // pixels
    r = turn_rect(r, screen_turned, screen.w, screen.h);
    for (int y = r.y; y < r.y + r.h; y++) {
        int n = r.w, step;
        const uint32_t *from = turn_row(&screen, screen_turned, r.x, y, &step);
        volatile uint32_t *to = (volatile uint32_t *)(shown + y * pitch) + r.x;
        for (; step != 1 && n; n--, from += step) *to++ = *from;
        if (n && (uintptr_t)to & 4) *to++ = *from++, n--;
        for (; n >= 2; n -= 2, from += 2, to += 2) *(volatile two *)to = *(const two *)from;
        if (n) *to = *from;
    }
}
