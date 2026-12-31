// Two commands that find out what the graphics hardware of a real Raspberry Pi does for us. The picture needs none of it, and an emulated Pi
// has none of it: there both say so and leave everything as it was.
//
// "layer": the display hardware can lay pictures over each other and enlarge them while the monitor gets them. Does the firmware let us do that
// beside our own page? The message is described here by facts from Linux (vc4_firmware_kms.c: which field is where), none of its code.
// "gpu": the 3D part of a Raspberry Pi 3 fills a page and draws a triangle. The lists for it are made in ../core/v3d.c, which names its sources.
#include "shell.h"
#include "../core/v3d.h"
#include <circle/bcm2835.h>
#include <circle/bcmpropertytags.h>
#include <circle/memio.h>
#include <circle/synchronize.h>
#include <string.h>

static uint32_t bus(const volatile void *p) { return (uint32_t)BUS_ADDRESS((uintptr_t)p); }
static void pass_on(const void *p, size_t n) { CleanAndInvalidateDataCacheRange((uintptr_t)p, n); }     // out of the cache of the processor

// One question to the firmware. to: its answer. false: it did not even look at it. bytes: how many came back; for a question that it does not
// know that is 0
static bool ask(uint32_t what, uint32_t *to, unsigned words, unsigned *bytes = NULL)
{
    uint32_t m[3 + 16] = { what, words * 4, words * 4 };
    memcpy(m + 3, to, words * 4);
    CBcmPropertyTags firmware;
    if (bytes) *bytes = 0;
    if (!firmware.GetTags(m, (3 + words) * 4)) return false;
    memcpy(to, m + 3, words * 4);
    if (bytes && m[2] & 0x80000000) *bytes = m[2] & 0x7fffffff;
    return true;
}

// ---- layer

struct plane {                                                 // what the firmware wants to know about a layer
    uint8_t display, number, kind;                             // number: it can be changed or taken away by that. All else 0: it is gone
    int8_t layer;                                              // the higher ones cover the others. Our page is on -127
    uint16_t w, h, pitch, vpitch;
    uint32_t from_x, from_y, from_w, from_h;                   // the part that is shown, in 1/65536 pixels
    int16_t x, y;                                              // where, on the monitor, and how large
    uint16_t to_w, to_h;
    uint8_t alpha, parts, swapped, coding;
    uint32_t at[4];
    uint32_t turned;
};
static_assert(sizeof(struct plane) == 60);
enum { WITH_ALPHA = 43, WITHOUT_ALPHA = 44 };                  // kinds of pictures, 0xAARRGGBB and 0x00RRGGBB

enum { SMALL_W = 160, SMALL_H = 90, LINE_W = 512, LINE_H = 32, LAYER_SECONDS = 60 };
static uint32_t small[3][SMALL_H][SMALL_W] __attribute__((aligned(64)));       // like the pages of the screen: one is shown, one is on its way
static uint32_t line[LINE_H][LINE_W] __attribute__((aligned(64)));

static struct { bool real; uint32_t display; int w, h; } monitor;              // real: a firmware that knows about displays, so there is one
static struct spent asked;                                     // messages with a new picture
static volatile bool layer_wanted, layer_there;

static bool put_plane(const struct plane *p, unsigned *bytes)
{
    uint32_t m[sizeof *p / 4];
    memcpy(m, p, sizeof m);
    return ask(0x48015, m, sizeof m / 4, bytes);
}

static void take_away(void)
{
    for (int i = 1; i <= 2; i++) {
        struct plane p = { };
        p.display = (uint8_t)monitor.display, p.number = (uint8_t)i;
        put_plane(&p, NULL);
    }
}

static bool put_small(int page, unsigned *bytes)
{
    struct plane p = { };
    p.display = (uint8_t)monitor.display, p.number = 1, p.kind = WITHOUT_ALPHA, p.layer = 1;
    p.w = SMALL_W, p.h = SMALL_H, p.pitch = SMALL_W * 4;
    p.from_w = SMALL_W << 16, p.from_h = SMALL_H << 16;
    p.to_w = (uint16_t)(monitor.w / 2), p.to_h = (uint16_t)(p.to_w * SMALL_H / SMALL_W);
    p.x = (int16_t)(monitor.w / 4), p.y = (int16_t)(monitor.h / 7);                // below our lines of text, above what was said
    p.alpha = 255, p.parts = 1, p.at[0] = bus(small[page]);
    return put_plane(&p, bytes);
}

static bool put_line(unsigned *bytes)
{
    struct plane p = { };
    p.display = (uint8_t)monitor.display, p.number = 2, p.kind = WITH_ALPHA, p.layer = 2;
    p.w = LINE_W, p.h = LINE_H, p.pitch = LINE_W * 4;
    p.from_w = LINE_W << 16, p.from_h = LINE_H << 16;
    p.to_w = LINE_W, p.to_h = LINE_H;
    p.x = (int16_t)(monitor.w / 2 - LINE_W / 2), p.y = (int16_t)(monitor.h / 7 + 16);
    p.alpha = 255, p.parts = 1, p.at[0] = bus(line);
    return put_plane(&p, bytes);
}

static void draw_small(uint32_t (*to)[SMALL_W], int t)         // colours that wander, a frame that shows where it ends, and a square that jumps about
{
    const int side = 12, ways_x = 2 * (SMALL_W - side), ways_y = 2 * (SMALL_H - side), a = 2 * t % ways_x, b = t % ways_y;
    const int left = a < ways_x / 2 ? a : ways_x - a, top = b < ways_y / 2 ? b : ways_y - b;
    for (int y = 0; y < SMALL_H; y++)
        for (int x = 0; x < SMALL_W; x++) {
            const bool edge = !x || !y || x == SMALL_W - 1 || y == SMALL_H - 1;
            const bool square = x >= left && x < left + side && y >= top && y < top + side;
            const uint32_t wave = (uint32_t)(x * 2 + t * 3) & 255, up = wave < 128 ? wave : 255 - wave;
            to[y][x] = edge || square ? 0xffffff : (32 + up) << 16 | (uint32_t)(y * 2) << 8 | (160 - up);
        }
    pass_on(to, sizeof small[0]);
}

static void draw_line(void)                                    // letters of full size. What is not a letter lets everything below through
{
    memset(line, 0, sizeof line);
    letters_draw(line[0], LINE_W * 4, LINE_W, 0, LINE_H, &letters_large, 32, 2, "THESE LETTERS ARE A SECOND LAYER", 0xffffff, 255);
    for (int y = 0; y < LINE_H; y++)
        for (int x = 0; x < LINE_W; x++)
            if (line[y][x]) line[y][x] = line[y][x] << 24 | 0xffffff;
    pass_on(line, sizeof line);
}

// What the display hardware is showing now, from its own lists (Linux: vc4_regs.h, for the numbers). Only looks. The answer of the firmware is a
// promise, this is the proof
struct shown { int w, h, layers; bool small, line; };

static bool look_at_display(struct shown *s)
{
    *s = { };
#if RASPPI == 3
    const uintptr_t display = ARM_IO_BASE + 0x400000;
    enum { WORDS = 4096 };
    if (!monitor.real) return false;
    for (int channel = 0; channel < 3 && !s->w; channel++) {
        const uint32_t control = read32(display + 0x40 + 16 * channel);
        if (!(control >> 31)) continue;
        const int w = control >> 12 & 0xfff, h = control & 0xfff;
        if (w < 320 || h < 200) continue;
        s->w = w, s->h = h;
        unsigned at = read32(display + 0x30 + 4 * channel) & 0xffff;
        for (int i = 0; i < 64 && at < WORDS; i++) {
            const uint32_t head = read32(display + 0x2000 + 4 * at);
            const unsigned size = head >> 24 & 63;
            if (head >> 31 || !size || at + size > WORDS) break;
            s->layers++;
            for (unsigned k = 1; k < size; k++) {
                const uint32_t v = read32(display + 0x2000 + 4 * (at + k)) & 0x3fffffff;
                const uint32_t a = bus(small) & 0x3fffffff, b = bus(line) & 0x3fffffff;
                s->small |= v >= a && v < a + sizeof small;
                s->line |= v >= b && v < b + sizeof line;
            }
            at += size;
        }
    }
#endif
    return s->w;
}

static void find_monitor(void)
{
    uint32_t number = 0, timing[9] = { }, m[16] = { };
    unsigned a, b, c;
    ask(0x40016, &number, 1, &a);                              // which display is the first one. fails: 0
    monitor.display = a >= 4 && number < 16 ? number : 0;
    timing[0] = monitor.display;
    ask(0x40017, timing, 9, &b);                               // how many pixels it has. The firmware enlarges our page if that is smaller
    ask(0x40014, m, 16, &c);
    monitor.real = a || b || c;
    monitor.w = screen.w, monitor.h = screen.h;
    int w = (int)(timing[2] & 0xffff), h = (int)(timing[4] >> 16);
    if (b >= 20 && w >= 320 && h >= 200 && w <= 4096 && h <= 4096) monitor.w = w, monitor.h = h;
    struct shown s;
    if (look_at_display(&s)) monitor.w = s.w, monitor.h = s.h;
}

class Layer : public CTask
{
public:
    Layer(void) { SetName("layer"); }
    void Run(void) override
    {
        const uint32_t start = now();
        for (int t = 1; layer_wanted && now() - start < LAYER_SECONDS * 1000; t++) {
            draw_small(small[t % 3], t);
            const uint64_t at = clock_us();
            put_small(t % 3, NULL);
            const uint32_t us = (uint32_t)(clock_us() - at);
            asked.n++, asked.us += us;
            if (us > asked.most) asked.most = us;
            let_others(33);
        }
        take_away();
        if (layer_wanted) say("layer: gone again after %d seconds", LAYER_SECONDS);
        layer_wanted = layer_there = false;
    }
};

static void tell_shown(Shell *s)
{
    struct shown d;
    if (!look_at_display(&d)) return s->print("what the display hardware shows: nobody knows on this board\n");
    s->print("the display hardware shows %d layer%s on %dx%d. Our picture is %s of them, our letters are %s\n", d.layers, d.layers == 1 ? "" : "s", d.w, d.h,
             d.small ? "one" : "NONE", d.line ? "another" : "NOT");
    if (asked.n) s->print("%u pictures so far, a message to the firmware took %u us (the longest %u)\n", asked.n, (unsigned)(asked.us / asked.n), asked.most);
}

void gpu_layer(Shell *s, char **w)
{
    if (!strcmp(w[1], "off")) {
        if (!layer_there) return s->print("there is none\n");
        layer_wanted = false;
        for (int i = 0; i < 100 && layer_there; i++) let_others(10);
        let_others(100);                                       // the monitor has begun its next picture
        return tell_shown(s);
    }
    if (*w[1] && strcmp(w[1], "on")) return s->print("layer, or: layer off\n");
    if (!screen.w) return s->print("there is no picture to put it on\n");
    if (layer_there) return tell_shown(s);
    layer_wanted = layer_there = true;                         // no other shell begins as well
    find_monitor();
    draw_small(small[0], 0);
    draw_line();
    asked = { };
    unsigned one = 0, two = 0;
    const bool taken = put_small(0, &one) && put_line(&two);
    if (!taken || (!monitor.real && !one)) {
        take_away();                                           // it may have taken only the first one
        layer_wanted = layer_there = false;
        return s->print("the firmware %s: there is no layer, and nothing has changed\n", taken ? "does not know layers (in an emulated Pi it never does)" : "refuses the message");
    }
    s->print("the firmware took both messages (its answers: %u and %u bytes). Display %u, %dx%d\n", one, two, monitor.display, monitor.w, monitor.h);
    new Layer;
    let_others(300);
    tell_shown(s);
    s->print("On the monitor: a small picture of %dx%d, enlarged to %dx%d, a white square moves in it, and there are sharp letters on it. Behind it the orb goes on.\n"
             "\"layer off\" takes it away. After %d seconds it goes by itself\n", SMALL_W, SMALL_H, monitor.w / 2, monitor.w / 2 * SMALL_H / SMALL_W, LAYER_SECONDS);
}

// ---- gpu: the 3D part. The numbers of its registers are from section 10 of Broadcom's guide

#if RASPPI == 3

enum {
    IDENTITY = 0x000, PARTS = 0x004, L2_CACHE = 0x020, CACHES = 0x024, NO_INTERRUPTS = 0x038, LIST_STATE = 0x100, LIST_END = 0x108, LIST_AT = 0x110,
    PIPELINE = 0x130, BINNED = 0x134, DRAWN = 0x138, POOL_AT = 0x300, FOR_PROGRAMS = 0x504, DEBUG = 0xf00, ERRORS = 0xf20,
    TIMES = 20, LIMIT = 100000,                                // pictures of each kind, and us for one of them at most
};
static const uint32_t IT_IS = 0x02443356;                      // "V3D", version 2

static uint32_t get(unsigned r) { return read32(ARM_IO_BASE + 0xC00000 + r); }
static void set(unsigned r, uint32_t v) { write32(ARM_IO_BASE + 0xC00000 + r, v); }

static struct v3d_work work __attribute__((aligned(4096)));    // far below the first multiple of 256 MB, as all of our program
static uint32_t *room;                                         // for the page, with GUARD more pixels at both ends that nobody may touch
static struct v3d_page page;
enum { GUARD = 16384, UNTOUCHED = 0x5afe5afe };

static int power(int on)                                       // of the 3D part. Returns how it is afterwards: 0, 1, or -1: the firmware does not say
{
    uint32_t m[2] = { 11, (uint32_t)on };
    if (on >= 0) ask(0x38030, m, 2);
    m[0] = 11, m[1] = 0xffffffff;
    ask(0x30030, m, 2);
    return m[1] <= 1 ? (int)m[1] : -1;
}

static unsigned mhz(uint32_t what)
{
    uint32_t m[2] = { 5, 0 };
    ask(what, m, 2);
    return (m[1] + 500000) / 1000000;
}

// Lets the hardware work through one list: 0 finds out which tiles are touched, 1 draws. false: it did not come to the end in time
static bool run(int which, const uint8_t *list, size_t n, uint32_t *us)
{
    const unsigned done = which ? DRAWN : BINNED, before = get(done) & 255;
    const uint32_t at = bus(list);
    set(LIST_STATE + 4 * which, 1 << 15);
    DataSyncBarrier();
    const uint64_t start = clock_us();
    set(LIST_AT + 4 * which, at);
    set(LIST_END + 4 * which, at + (uint32_t)n);               // that starts it
    for (;;) {
        const bool finished = (get(done) & 255) != before;
        const uint64_t took = clock_us() - start;
        *us = (uint32_t)took;
        if (finished) return true;
        if (took > LIMIT || get(LIST_STATE + 4 * which) & 1 << 3) return false;
        if (took > 10000) let_others();                        // it should be done by now: the microphone and the network have to go on
    }
}

static void sort_in(uint32_t *us, int n, uint32_t v)           // the n + 1 so far, the shortest first
{
    for (; n > 0 && us[n - 1] > v; n--) us[n] = us[n - 1];
    us[n] = v;
}

static unsigned look_at_page(bool triangle, uint32_t colour)           // at each pixel of the page. How many are wrong
{
    const uint32_t *px = room + GUARD;
    unsigned wrong = 0;
    pass_on(room, ((size_t)page.w * page.h + 2 * GUARD) * 4);  // the hardware wrote past the cache
    for (int y = 0, end; y < page.h; y = end) {
        end = y + 32 < page.h ? y + 32 : page.h;
        wrong += triangle ? v3d_triangle_wrong(px, &page, colour, y, end) : v3d_fill_wrong(px, &page, colour, y, end);
        let_others();
    }
    return wrong;
}

static bool tell_stuck(Shell *s, int which, const uint8_t *list, const char *what)
{
    // Each of these registers says something to somebody who has the guide. The place is the record in the list where it is now
    s->print("%s took more than %d ms, or stopped with an error: list 0x%x at byte %d, pipeline 0x%x, errors 0x%x and 0x%x\n", what, LIMIT / 1000,
             get(LIST_STATE + 4 * which), (int)(get(LIST_AT + 4 * which) - bus(list)), get(PIPELINE), get(ERRORS), get(DEBUG));
    set(LIST_STATE, 1 << 15);
    set(LIST_STATE + 4, 1 << 15);
    let_others(10);
    return false;
}

static bool draw(Shell *s, bool triangle)                      // false: the hardware got stuck, and that has been said
{
    uint32_t binned[TIMES], drawn[TIMES], pool = 0;
    unsigned wrong = 0;
    for (int i = 0; i < TIMES; i++) {
        const uint32_t colour = triangle ? 0xff102040 : 0xff000000 | (uint32_t)(i + 1) * 0x0b1707;                 // another one each time
        size_t first = 0;
        const size_t n = triangle ? v3d_triangle(&work, bus(&work), &page, colour, &first) : v3d_fill(&work, &page, colour);
        pass_on(&work, sizeof work);
        pass_on(room, ((size_t)page.w * page.h + 2 * GUARD) * 4);
        DataSyncBarrier();
        set(L2_CACHE, 1 << 2);
        set(CACHES, 0x0f0f0f0f);                               // it may remember an older list, or the shader
        uint32_t us = 0;
        if (triangle && !run(0, work.binning, first, &us)) return tell_stuck(s, 0, work.binning, "looking for the tiles of the triangle");
        sort_in(binned, i, us);
        if (triangle) pool = get(POOL_AT) - bus(&work);
        if (!run(1, work.rendering, n, &us)) return tell_stuck(s, 1, work.rendering, triangle ? "drawing the triangle" : "filling the page");
        sort_in(drawn, i, us);
        const unsigned here = look_at_page(triangle, colour);
        const uint32_t *px = room + GUARD;
        if (here && !wrong) s->print("wrong pixels. Around: 0x%08x, should be 0x%08x. In the middle: 0x%08x\n", px[0], colour, px[(size_t)(page.h / 2) * page.w + page.w / 2]);
        wrong += here;
    }
    if (triangle)
        s->print("a triangle, %d times: %u us to find its tiles (at most %u, %u bytes of lists), %u us to draw it (%u to %u), %u wrong pixels\n", TIMES,
                 binned[TIMES / 2], binned[TIMES - 1], pool, drawn[TIMES / 2], drawn[0], drawn[TIMES - 1], wrong);
    else
        s->print("one colour, %d times: %u us for a page (%u to %u), %u million pixels a second, %u wrong pixels\n", TIMES,
                 drawn[TIMES / 2], drawn[0], drawn[TIMES - 1], (unsigned)((uint64_t)page.w * page.h / (drawn[TIMES / 2] ? drawn[TIMES / 2] : 1)), wrong);
    return true;
}

static void probe(Shell *s)
{
    const int before = power(-1), after = power(1);
    if (after < 0) s->print("the firmware does not say whether it has switched the 3D part on\n");
    else if (!after) s->print("the firmware does not switch the 3D part on\n");
    let_others(2);
    const uint32_t it = get(IDENTITY);
    if (it != IT_IS) {
        if (before != 1) power(0);
        return s->print("there is no 3D part that we know: it should say 0x%08x and says 0x%08x (its clock: %u MHz). Nothing else was done\n", IT_IS, it, mhz(0x30002));
    }
    const uint32_t parts = get(PARTS);
    s->print("0x%08x: VideoCore IV, revision %u, %u QPUs in %u slices, %u KB for corners\n", it, parts & 15, (parts >> 4 & 15) * (parts >> 8 & 15), parts >> 4 & 15,
             parts >> 28 ? parts >> 28 : 16);
    s->print("clock: %u MHz, measured %u, at most %u\n", mhz(0x30002), mhz(0x30047), mhz(0x30004));

    const size_t pixels = (size_t)page.w * page.h;
    uint32_t *guard = room, *behind = room + GUARD + pixels;
    for (size_t i = 0; i < GUARD; i++) guard[i] = behind[i] = UNTOUCHED;
    set(NO_INTERRUPTS, 15);
    set(FOR_PROGRAMS, 0);                                      // all of the memory for corners is for corners
    s->print("a page of %dx%d, %d tiles:\n", page.w, page.h, v3d_tiles(&page));
    if (draw(s, false)) draw(s, true);
    unsigned touched = 0;
    pass_on(guard, GUARD * 4);
    pass_on(behind, GUARD * 4);
    for (size_t i = 0; i < GUARD; i++) touched += (guard[i] != UNTOUCHED) + (behind[i] != UNTOUCHED);
    if (touched) s->print("%u pixels before or behind the page have changed: they are none of its business\n", touched);
    if (before != 1) s->print("%s\n", power(0) == 0 ? "switched off again" : "the firmware does not say that it is off again");
}

void gpu_probe(Shell *s, char **)
{
    static bool busy;
    if (busy) return s->print("another shell does that just now\n");
    page.w = screen.w ? (screen.w + 15) & ~15 : 1280, page.h = screen.w ? screen.h : 720;
    if (!v3d_tiles(&page)) return s->print("a page of %dx%d is too large for this test\n", page.w, page.h);
    busy = true;
    if (!room) {                                               // kept for ever: if the hardware is late nobody else has this memory, and Circle would not reuse it
        uint32_t *p = new uint32_t[(size_t)page.w * page.h + 2 * GUARD + 1024];
        room = p ? (uint32_t *)(((uintptr_t)p + 4095) & ~(uintptr_t)4095) : NULL;
        page.at = bus(room + GUARD);
    }
    if (room) probe(s);
    else s->print("there is not enough memory\n");
    busy = false;
}

#else

void gpu_probe(Shell *s, char **)
{
    s->print("this looks at the 3D part of a Raspberry Pi 3. A Raspberry Pi 4 has another one (VideoCore VI), with other registers and lists: nothing was done\n");
}

#endif
