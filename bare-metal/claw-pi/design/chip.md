# The large orb of claw-pi from the graphics chip: one design (issue #199, 30 December 2026)

> The design as it was agreed before the code. Two things are different now: after a change of way only `quick` and `waits` are reset (section 6), and `chip.h` also has `chip_letters_ahead()`, `orb3d.h` `orb3d_away()`, `struct v3d_run` two more fields (section 4).
> On the real board, 30 December 2026, 22:25, the command `gpu` of Flow OS: 12 QPUs, 300 MHz and not more (sections 1 and 5 count on 400), a page of 1280x720 in 1.2 ms, a triangle in 1.4 ms, no wrong pixel. Paths like `ref-chip/`, `design/` and `clawpi-joined-cores.cpp` were folders of that day and are not in the repository.

**What is proven, and where.** Nothing here has run on a real board. "Interpreter" means: the real shader words, run on this Mac by a program written from the guide.
It knows no timing and no rasteriser. (?) means: not confirmed.

Sources: G = Broadcom guide VideoCoreIV-AG100-R (page). L = Linux rpi-6.12.y `drivers/gpu/drm/vc4`. M = Mesa `src/gallium/drivers/vc4`. A = addendum of vc4asm.
Copies in `ref-chip/`. J:n = line n of `clawpi-joined-cores.cpp` (cores.cpp with all patches of claw-pi). Paths without a root are below `systems/bare-metal/`.

## 1. In short

- Two passes, as in `openwrt-gpu`: the soft part into a picture half as wide and high, then everything into a page of 768x432, 640x360 or 480x270. The display hardware enlarges it.
- **One rectangle for the whole picture. No grid, no varyings, no sines at corners.** The shader works the swirl out itself. So corners and tile lists are made once at the start;
  a picture costs one stream of numbers for each pass, two small tables, and two starts of the render thread.
- **Three programs, not six:** SKY, TOP, FLAMES. Grey is a number, so grey with flames works too. Rising flames are inside FLAMES.
- Mesa 25.2.4 compiles them once on white. We ship the words. No Mesa at run time, no assembler of our own.
- Only core 1 drives the chip, and only in the large orb of claw. Cores 2 and 3 are free. If anything is odd, the cores draw the same picture from the same numbers.

Trial of this shader (interpreter; `design/same.c`, against `flow-exact.h` with the changes of `patches/bars.patch`):

| state | 768x432: mean of 255 apart | words executed for 16 pixels, SKY + second pass | no stall, 400 MHz | 250 MHz |
|---|---|---|---|---|
| silent (two times) | 0.115, 0.119 | 363 + 242 | 5.7 ms | 9.2 ms |
| voice, loud | 0.164, 0.163 | 363 + 239 to 246 | 5.7 to 5.8 | 9.1 to 9.3 |
| flames begin, flames, flames + voice | 0.154, 0.176, 0.229 | 363 + 304 to 310 | 6.8 to 6.9 | 10.9 to 11.1 |
| grey, grey + flames | 0.514, 0.486 | 363 + 242 to 310 | 5.7 to 6.9 | 9.2 to 11.1 |

640x360: 4.0 to 4.8 ms, 480x270: 2.2 to 2.7 ms (400 MHz, no stall). In one state (flames + voice, 768x432) one pixel is right neither at its place nor 0.2 pixels beside it; everywhere else none.
With SFU results cut to 12 bits: the same. **These times are a lower limit, not a forecast.** They leave out waiting for memory, tiles and instructions.
**Measured is only the older orb with ONE pass and a grid,** through Mesa: 13.3 ms (29 December) and 14.8 ms (30 December) at 768x432 without flames (`small-linux/openwrt-gpu/README.md:92, 113`). Two passes have never run on a real board (same file, "None of this has run
on a real Pi yet"). If that old shader executed about 463 words for 16 pixels (284 + 179, both passes of today's `orb.frag` in the interpreter; its own count is not known), the board needs 1.7 to 1.9 times the bare count. Then this design needs, by estimate:

| | 768x432 | 640x360 | 480x270 |
|---|---|---|---|
| TOP | 9.6 to 10.6 ms | 6.6 to 7.4 | 3.7 to 4.2 |
| FLAMES | 11.5 to 12.8 ms | 8.0 to 8.9 | 4.5 to 5.0 |

So with the limit of 11 ms expect 768x432 just possible without flames, and 640x360 with them. The driver measures and chooses (section 6).

### Where the readers disagreed, and what I took

| Question | Decision | Why |
|---|---|---|
| Render list with one shared sub-list, or a grid of 4608 triangles? They exclude each other: each of 84 tiles would walk all triangles | neither | one rectangle needs no grid; binning happens nine times at the start and never again, so skipping it gains nothing and adds an unknown |
| Grid with 65x37 corners from the processor | dropped | 14430 sines and the binning for each picture are gone. SKY grows from 235 to 363 words, but a grid shades the blocks of 2x2 pixels at its many edges twice |
| Varyings for the place | dropped | **trap:** in my first trial Mesa's linker moved `at * view` into the vertex shader, for SKY only, so the varying was no longer what the source says. `gl_FragCoord` is register 41 (G p. 38, 51), whole pixels. Mesa adds no half here: the half pixel is in our numbers |
| Grey: 77/150/29 over 512 | 54/104/18 over 256 | that is what claw-pi does (`claw-pi/src/claw.cpp:790`); the other one is claw-linux |
| Bars of `flow-exact.h` or of claw-pi | those of claw-pi | issue: "with the values of claw-pi". 96 heights in a table, sharp sides, tip factor 84 |
| Remote picture | the cores draw while somebody watches | section 9 |
| Is t = 0 the first row in memory? | yes, by reading | M sets no FLIPY; G p. 105: the first data is the first row. The two-pass orb of `openwrt-gpu` does the same, but it has not run on a real board yet, so it proves nothing: step 5 of `chip try` compares with the picture upside down |

## 2. Passes, sizes, formats

| | program | target | format | reads |
|---|---|---|---|---|
| 1 | SKY, 363 words, 134 numbers | 384x216 / 320x180 / 240x135, RGBA8888, alpha = distance from the middle of the swirl x 4 | T-format: last 16 bits of record 113 = 0x0044 (G p. 71) | nothing |
| 2 | TOP, 688 words, 212 numbers; FLAMES, 765 words, 241 numbers | 768x432 / 640x360 / 480x270, 0xAARRGGBB, alpha 255 | linear, 0x0004, width a multiple of 16 | sky, bars; FLAMES also tongues |

In the middle of the swirl (alpha < 0.6) pass 2 works the sky out itself, because the small picture is too coarse there.

| texture | size | type (P0 bits 4 to 7) | P1 | memory |
|---|---|---|---|---|
| sky | as above | 0 | height << 20, width << 8, 5 (linear, clamp) | T, padded to multiples of 32: 384x224x4 = 344,064 bytes (G p. 106) |
| bars | 96x1 | 6 ALPHA, read from byte d | 0x00106095 (nearest, clamp) | LT: byte k at 64 * (k / 8) + k % 8, 768 bytes |
| tongues | 1024x1 | 7 LUMALPHA | 0x00140004 (linear, repeat) | LT: 64 * (i / 8) + 2 * (i % 8). **8192 bytes, not 2048:** a block has four rows. My trial fell into this |

(The exact P words come out of the generator, not out of this table.) Table T: `t_utile_address`, M `vc4_tiling.c:71-114`. No raster texture is ever sampled: M `vc4_state.c:568` and HW-2898, G p. 109.

**The rectangle:** two triangles (mode 4, six corners, record 33), corners exactly those of the picture, 12 bytes each: Ys:Xs in 12.4 from the centre, Zs 0.5, 1/W 1 (G p. 81).
NV record (65, G p. 80): byte 0 = 1 (single thread), stride 12, varyings 0. Both faces on, depth always. One oversized triangle would save half a percent and is one more thing nobody has seen.
NV with 0 varyings: allowed by the format "(3+NVARY) words" (G p. 81); no example found (?). If the board refuses it: one varying in the corners, stride 16, and its read in the shader (all that are set up must be read, G p. 51).

**The binner list,** each record once: 112 (flags 1 << 2: the chip clears the states; blocks of 32 bytes), 6, **56 with 0x12** (16-bit index, triangles), 102, 96 (0x03, 0x70, 0x00), 103 (centre x 16), 105, 65, 33 (mode 4, 6 corners, from 0), 4.
56 is there because M `vc4_draw.c`, `vc4_start_draw`, sets it at the start of every list; `core/v3d.c` leaves it out, as x03 does. **No semaphore, neither 7 nor 8:** the render lists are used again and again without a binner, so a wait for a semaphore (8) would stand for ever at the second picture.
The single-thread bit is right: Mesa says "threaded 0" for all three programs, and none has a thread switch signal.

## 3. Memory

One block, once, for ever, at a multiple of 4096, no multiple of 256 MB inside (L `vc4_v3d.c:215-236`). Offsets are fixed, so that the checker and a log line from the board speak of the same places:

| offset | bytes | what | written |
|---|---|---|---|
| 0x00000 | 9 x 0x8000 | pools of the binner: size x {SKY, TOP, FLAMES} | chip, at the start |
| 0x48000 | 0x1000 | tile states: 48 x 84 = 4032. Zero before each binning, as Linux does (L `vc4_validate.c:421-425`) | chip, at the start |
| 0x49000 | 0x4000 | words: 14,528 bytes, each program at a multiple of 64 | start |
| 0x4d000 | 0x1000 | numbers: SKY +0, TOP +0x400, FLAMES +0x800 (536, 848, 964 bytes) | each picture |
| 0x4e000 | 0x1000 | records (16-aligned), corners, nine binner lists | start |
| 0x4f000 | 0x1000 | render lists: pass 1 +0, pass 2 +0x800 (35 + 9 for each tile: at most 791 bytes) | each picture |
| 0x50000 | 0x2000 | tongues | each picture with flames |
| 0x52000 | 0x1000 | bars | each picture |
| 0x53000 | 0x1000 | guard, 0x5afe5afe | start |
| 0x54000 | 0x54000 | sky | chip |
| 0xa8000 | 0x1000 | guard | start |

= 692,224 bytes. Then three pages of 768x432x4 = 1,327,104 bytes, 4096-aligned, with a guard of 4 KB before, between and behind: 3,997,696. Two pictures of letters, screen.w x screen.h x 4, 64-aligned
(1280x720: 7,372,800). About **12 MB**. `flow.txt` allows up to 1920x1200 (`core/settings.c:69-71`): then the letters alone are 18.4 MB, all of it 23 MB. `chip_start` takes it only if 32 MB stay free (as `memory()` in listen.cpp), in one go, and never gives it back.

Bus address = 0xC0000000 | address (`BUS_ADDRESS`, Circle `bcm2835.h:43-57`). The chip does not see our caches: after writing, `CleanDataCacheRange` over numbers, lists and tables only (at most 20 KB), then `DataSyncBarrier`.
**The whole block once, after `orb3d_start`: clean + invalidate** (words, records, corners, binner lists, guards), and again the 4032 bytes of tile states after each time they are made 0. Without that the chip reads what was in the memory before.
Pages and sky: one clean + invalidate at the start; nobody writes them afterwards. **Whoever reads what the chip may have written invalidates first:** `chip try`, the test at the start, and `orb3d_guards()` too, else the guards are read out of our own cache and always look whole. Letters: clean the rows that were written, then `dsb`, before the message; the same in `chip_panic`.

## 4. Files and interfaces

New, in `claw-pi/`. The first three pairs are `-std=gnu11`, without a Circle header, a global or a malloc.

    src/orb3d.h  src/orb3d.c     lists, records, numbers, tables                                        no hardware
    src/orb3d-code.h             the words, made by shader/make.sh. Never by hand                         no hardware
    src/v3d-run.h src/v3d-run.c  registers and the state machine, through three functions                no hardware
    src/chip.h   src/chip.cpp    the part for the Pi: firmware, memory, caches, layers, letters, shell
    patches/chip.patch           cores.cpp, main.cpp, shell.cpp, gpu.cpp, update.cpp, Makefile. After rest.patch
    patches/exact.patch          flow-exact.h -> the bars of claw-pi. build makes src/pi/orb-exact.h from both
    shader/                      orb-chip.frag, dump.c, mesa-25.2.4.patch, Dockerfile, make.sh, code.py
    test/chip.sh test/vc4.h test/qpu.h test/chip.c      the checker

```c
// ---- orb3d.h
enum { ORB3D_SIZES = 3, ORB3D_BLOCK = 0xa9000, ORB3D_PAGE = 768 * 432 * 4 };
enum orb3d_program { ORB3D_SKY, ORB3D_TOP, ORB3D_FLAMES, ORB3D_PROGRAMS };
struct orb3d_size { int w, h; };                               // of the page; the sky has half of each
extern const struct orb3d_size orb3d_sizes[ORB3D_SIZES];       // the largest first
struct orb3d_values {                                          // all float: orb3d-code.h counts in it. The same names as in orb-chip.frag
    float view[4], texel[4], across[3], down[3], push, slow[2], ray[2], same[2], fall[3], c_crest[3], c_spark[3], c_glow[3], c_flush[3], c_add[3], c_spot, f_rays,
          five[2], two[2], one[2], c_rim[3], c_shine[3], bar4[4], soft_from, soft_by, colour, fire[4];
};
struct orb3d { uint8_t *block; uint32_t at; float angle[1024][7]; };         // block: 4096-aligned. at: the same place as the chip sees it. angle: sine and cosine of 7a, 13a, 23a, and the height
struct orb3d_list { uint32_t at, end; };                       // bus addresses for CTnCA and CTnEA
struct orb3d_picture { struct orb3d_list sky, top; uint32_t clean[4][2]; int cleans; };      // clean: offset and length in the block of what has been written

void orb3d_start(struct orb3d *o, void *block, uint32_t at);   // words, records, corners, binner lists, guards, tables of sines. Once, and after each power cut
struct orb3d_list orb3d_binning(struct orb3d *o, int size, enum orb3d_program p);            // also makes the tile states 0
void orb3d_values(struct orb3d_values sky_and_top[2], const struct flow_look *l, int size, bool grey);   // pure. In flow_look: time level peak bass voice power spectrum shorter smaller
// Writes numbers, tables, render lists. page: bus address of the target
struct orb3d_picture orb3d_picture(struct orb3d *o, const struct flow_look *l, int size, bool grey, uint32_t page);
unsigned orb3d_guards(const struct orb3d *o);                  // how many words of the guards have changed
uint32_t orb3d_t(int x, int y, int w);                         // byte offset of a pixel in T-format, for the checker and "chip try"

// ---- orb3d-code.h, generated
struct orb3d_texture { uint16_t p0, p1; uint8_t what; uint32_t bits0, bits1; };              // what: 0 sky, 1 bars, 2 tongues. p0, p1: which numbers
struct orb3d_code { const uint64_t *word; int words; const uint32_t *number; int numbers;    // number: constants in place, 0 where something is filled in
                    const uint16_t (*value)[2]; int values;    // which number, which float of struct orb3d_values
                    const uint16_t *here; int heres;           // numbers that are the bus address of this very stream: 0 in SKY, 5 in TOP, 8 in FLAMES
                    const struct orb3d_texture *texture; int textures; };
static const struct orb3d_code orb3d_code[ORB3D_PROGRAMS];

// ---- v3d-run.h
struct v3d_ops { uint32_t (*get)(void *with, unsigned reg); void (*set)(void *with, unsigned reg, uint32_t v); uint64_t (*us)(void *with); void *with; };     // set: with a barrier before it
enum v3d_state { V3D_IDLE, V3D_SKY, V3D_TOP, V3D_DONE, V3D_STUCK };
struct v3d_fault { enum v3d_state in; bool late, error, moves; uint32_t cs, ca, pcs, errstat, dbge, fdbgb, fdbgr, fdbgs, bpca, us; };
struct v3d_run { struct v3d_ops o; enum v3d_state state; uint32_t top_at, top_end, last_ca; uint8_t done; bool nudged; uint64_t since; uint32_t sky_us, top_us; struct v3d_fault fault; };
enum { V3D_LIMIT = 40000, V3D_NUDGE = 20000, V3D_BIN_LIMIT = 5000 };                          // us

bool v3d_wake(struct v3d_run *r, const struct v3d_ops *o, uint32_t *ident0, uint32_t *ident1);   // after each power up. false: not V3D 2; then nothing was written
bool v3d_bin(struct v3d_run *r, uint32_t at, uint32_t end, void (*rest)(void));               // waits, 5 ms at most, calls rest() meanwhile. Only at the start
void v3d_begin(struct v3d_run *r, uint32_t sky_at, uint32_t sky_end, uint32_t top_at, uint32_t top_end);
enum v3d_state v3d_step(struct v3d_run *r);                    // never waits. Goes from SKY to TOP by itself. STUCK: fault says what was there
void v3d_stop(struct v3d_run *r);                              // both list threads reset

// ---- chip.h, for the patches. All of it exists on every board and in the emulator: there chip_ready() stays false
void chip_start(void);                                         // main.cpp, core 0, after the first picture: starts the task "chip"
bool chip_ready(void);                                         // core 1, any time, no lock
void chip_turn(void);                                          // core 1, in EVERY round of lead(), whatever is shown: gives the chip back if core 0 wants it, hides layers that are due
void chip_letters_stop(void);                                  // core 1: this is no chip picture. Unfinished letters are given up, so chip_letters_done() is true again
bool chip_begin(const struct flow_look *l, bool grey);         // core 1. false: not now, the cores draw
bool chip_wait(uint64_t late);                                 // core 1, 40 ms at most after chip_begin; writes letters meanwhile, else sleeps. late: when it counts as late. false: stuck
bool chip_show(void);                                          // core 1, instead of screen_flip: page and, if new, letters, in ONE message
void chip_hide(void);                                          // core 1: the layers go away
bool chip_letters_done(void);                                  // false: the view of the words is still being read, so no claw_orb() now
void chip_leave(void);                                         // before another kernel: chip still, layers gone, power off. After the other cores are parked: takes the chip without asking. Usually some ms; a firmware that is silent costs 3 s for each of two messages
void chip_panic(const uint32_t *rows, int y0, int y1);         // plain memory only, no firmware: these rows, opaque, into both pictures of letters
class Shell; void chip_command(Shell *s, char **w);            // chip | chip on | chip off | chip try [hang]
```

Small additions to files that belong to claw-pi: `claw.cpp`, `claw.h`: `claw_words()` (claw_draw without the grey; claw_draw calls it), `claw_words_number()`, `claw_muted()`. `still.cpp`, `still.h`: `still_there()`. The folder `flow-os-pi` does not change: the patches work on the joined copy.
The issue allows "new files in src and one new patch". These additions, `exact.patch`, the folder `shader/`, a few lines in `build`, two recipes and one check in `prove` have to be **said in #199 first**.

## 5. State machine: who waits where, and how long at most

Two owners, one atomic word `owner`: core 0 (task "chip") while OFF, STARTS, BROKEN, GONE; core 1 while READY. Whoever holds it is the only one that touches registers.

    OFF --chip on--> STARTS --all tests right--> READY --stuck--> BROKEN --200 ms, power off, 10 ms, on--> STARTS
                       |                           |                 |
                       '-- no chip, test wrong --- too slow --- 3rd break in 10 minutes ----> GONE (until "chip on")
    "chip off" in any state: core 1 lets go after its picture, then OFF

"Lets go" must not hang on a chip picture: with the terminal on the monitor none is ever drawn, and core 0 would wait for ever. So `chip_turn()` stands at the top of the loop in lead() and answers every time. Core 0 asks, goes on with
`let_others()`, and after 2 seconds without an answer says "core 1 does not let go" and leaves everything as it is. `chip_start` does nothing if `screen.w` is 0: then core 1 leads nothing. `chip try` works only while OFF or GONE.

A picture, on core 1:

| step | who works | wait | limit |
|---|---|---|---|
| numbers, tables, lists, clean caches | core 1 | none | estimated below 0.3 ms, not measured |
| `v3d_begin`: L2CACTL = 4, SLCACTL = 0x0f0f0f0f, CT1CA, CT1EA (writing EA starts, G p. 86; L `submit_cl`, `vc4_gem.c`) | chip | none | |
| pass 1: `v3d_step` looks at RFC (8 bits, G p. 88: counted when the last tile is in memory; compare with "not the old number") | chip | core 1 sleeps 100 us. **No speech and no letters here:** a piece of speech takes up to 2.5 ms (`SPEECH_PIECE`, `pi.h:237`), and the chip would stand still between the passes | 40 ms for both passes |
| between: CTRUN (CT1CS bit 5) has to be 0, because CT1CA can only be written while the thread is stopped (G p. 86); else look again. L2CACTL = 4, SLCACTL = 0x0f0f0000 (L `vc4_flush_texture_caches`, `vc4_submit_next_render_job`), start pass 2 | core 1 | none | |
| pass 2 | chip | core 1 writes 16 rows of letters if there are new ones, else helps with speech, but only while a piece ends before the picture is due (`rest` = that time - 3 ms), else sleeps 100 us | |
| `chip_show` at the time of the flip | firmware | as `screen_flip` today | as today |

Core 0 never waits for the chip while it draws, so sound, network and the voice never do. The message to the firmware has the same risk as the flip of today (one lock, an answer up to 3 s): so exactly one message for a picture, never two. If the firmware waits for the monitor at each TAG, a message with orb and letters takes two turns (?): the letters are in it only when they are new.
No interrupt: core 0 would have to take it.

**Stuck** = CTERR (CTnCS bit 3, G p. 85), or 40 ms. After 20 ms without a move of CT1CA the instruction and number caches are cleared once (GFXH-16, L `vc4_hangcheck_elapsed`).
Then on core 1, in microseconds: keep the registers, `v3d_stop`, owner = BROKEN. **The same `l` goes to `flow_frame` and `together` x 3**, that page is flipped, and one turn later `chip_hide`. The monitor keeps the last picture meanwhile: 40 ms, then about 15 for the cores and up to a turn: at most about 75 ms, nothing black.
CTRSTA stops only the list thread (G p. 85), so the task on core 0 cuts the power: tag 0x38030 {11, 0}, read back 0x30030, on again, `v3d_wake`, `orb3d_start`, bin, tests. Whether the firmware's switch brings back a chip that hangs is not confirmed: `chip try hang` asks. The memory stays reserved for ever, so a late write hits nobody.
`needed` has to be true again before that `together`: during the chip picture core 3 was free for speech. It joins after its piece.

**A chip that draws and a firmware that shows nothing:** then no fault is ever seen here, core 1 never flips its own pages, and the monitor keeps an old picture for ever. "SUCCESS" of the firmware is no proof: Circle's `GetTags` is true also for a tag that nobody knows (`gpu.cpp`, `ask`). So:
- the last test of STARTS (our page as a layer of 16x16 in a corner, then taken away) and the first pictures while READY: two turns after `chip_show` the list of the display hardware is read (as `look_at_display`, `gpu.cpp`; only after the 3D part has said its IDENT, for the emulator stops at that address). None of our three pages in it, three times one after the other: GONE, "the firmware shows no layer". Then once a second;
- `chip_show` returns false (refused, or silent): the cores draw the next picture; the third time within ten seconds: GONE;
- `chip_hide`: the same look. As long as a page of ours is still in the list the message is sent again, once a second, for a layer that stays lies over all that the cores draw.

**Registers are touched only if the firmware says "on"** (0x30030 answers 1). The answer -1 or 0 means GONE. That also ends it in QEMU before the first register. No read of an `asb` register anywhere: the emulator stops there.

`v3d_wake` after each power up: IDENT0 = 0x02443356; VPMBASE 0x504 = 0, BPOA 0x308 = 0, BPOS 0x30c = 0, INTDIS 0x38 = 15, INTCTL 0x30 = 15 (L `vc4_v3d.c`, `vc4_irq.c:299-305`).
Clock: 0x38002 {5, 400000000, 0}, then 0x30047 {5} while it draws. 400 is the default of a 3 A+ (`overclocking.adoc`), 250 the minimum; what our firmware gives without Linux is not confirmed.

## 6. Which size, and too late

At the start the task measures, unseen, ten pictures of TOP and of FLAMES in each size (this also is the warm-up). For each of the two programs: the largest size whose slowest picture took 11 ms or less. None: GONE, "too slow". `let_others()` runs meanwhile.
While it runs: three pictures within two seconds **for which the chip itself (`sky_us + top_us`) took more than 13 ms** make that program one size smaller, for good until "chip on". Too slow at the smallest size: GONE. Never larger again by itself, or it would swing.
A picture that is late for another reason (speech, letters, the firmware, a late start) does not count: a smaller one would not help, and after some hours everything would end in GONE.
At the start the three cores draw at the same time and share the memory, so the ten pictures are measured a little too slow; that is the safe side.
Changing between TOP and FLAMES may change the size: page and enlargement are in the same message.
`pace_late`, `pace_second`, `most`, `usual` get nothing from chip pictures: they describe the cores. chip.cpp keeps its own "how long lately", which J:345 takes for `needs`.
**Pictures a second:** `plan()` takes `pace.turns`, and that may be 2 or more from the time when hot cores drew. Without pictures of the cores `pace_second` never lowers it (`pace.c`: `if (... || !ms) return`), so the chip would stay at 30. For a chip picture plan() takes `pace.least`, or 2 while `rests`, never `slow`; and `pace_late` is not called.
On a change of way: quick = 1, waits = false, most = 0, usual[0] = 0, sum = timed = 0, `pace_start` (as J:327).

## 7. How it goes into lead()  (patches/chip.patch)

    top of loop   chip_turn();  if (cores_asked()) chip_hide()  before run_errand: "bench" draws into the pages of the cores
    before J:401  if the picture before was no chip one: chip_letters_stop()
    after J:403   chip = claw && flow == large && !l.box && !l.flip && !front.console && !front.said && !front.pointer && front.bar < 0
                         && !still_there() && !live_watched() && chip_ready() && chip_begin(&l, claw_muted());
                  if (!chip) chip_letters_stop();
    J:401         claw_orb() only if chip_letters_done(): that is how core 0 learns that it may draw into the other view
                  After J:403 and not before J:402: live_before() decides whether this picture goes to a browser, and a browser may come between the two. A chip picture calls no live_rows()
    J:348, 349    a chip picture needs no other core: needed = false, writes = false, so core 3 writes speech without a break
    J:404-409     if (!chip || !chip_wait(flip_time(at))) { chip = false; flow_frame(...); together() x 3 as today }
    J:410-412     claw_points, live_after, still_draw as today (still_draw also watches core 0, so it has to be called)
    J:436         chip ? chip_show() : screen_flip(page); the first cores picture after a chip one: chip_hide() one turn later
    cores_panic   chip_panic(rows, y0, y1) in its loop.   update.cpp, before the last jump: chip_leave()

**Letters may never hold back the view for long:** the task "monitor" waits without a limit until core 1 takes its new view (`claw.cpp`, `while (seen_by_1 != next)`). If letters stay unfinished because the cores draw now (pointer, browser, a stuck chip), claw_orb() would never be called again, and the terminal would stand still for ever.
So `chip_letters_done()` is also true after a picture of the cores, and 100 ms after the letters were begun. If claw_orb() then finds the same number, the work goes on where it was; only another number begins anew. When the large orb comes back after the terminal, the old letters stay hidden until the new ones are complete.

J:348 stands before J:401, so whether this will be a chip picture is guessed there from the one before; if the guess was wrong, `needed` is set again before `together`.
Shell: one line in the table; `gpu` and `layer` say "chip off first" while the driver is not OFF or GONE.
**Pointer, console, test bar, what was said, "core 0 stands still", a viewer in a browser:** the cores draw, exactly as today. The first version adds no second way for them.

## 8. Layers and words

Tag 0x48015, the 60 bytes of `struct plane` in `gpu.cpp:34-46` (= `struct set_plane`, L `vc4_firmware_kms.c:62-96`). The framebuffer is on -127. Orb: number 3, layer 1, type 44 (no alpha), enlarged to the monitor. Letters: number 4, layer 2, type 43, always the whole screen.
`display` and the size of the monitor come from `find_monitor()` in `gpu.cpp` (0x40016, 0x40017 and the display hardware itself), which therefore must not stay static: the monitor may have another size than `screen`, whose page the firmware enlarges.
All three sizes are 16:9. **If screen.w : screen.h is more than 1 % away from that (1920x1200, 1280x1024), the orb would be an egg: GONE, "the monitor is not 16:9".**
No layer of this firmware interface has been seen yet: the two layers of `openwrt-gpu` on the real board came from `vc4-kms-v3d` (its `build:61`), which writes the lists of the display hardware itself. Stage 0 (`layer`) is the first test.
Numbers 3 and 4, because `layer` uses 1 and 2. Both tags in one property buffer. Whether the firmware shows both in the same turn is not confirmed; if not, new words come one turn off, which nobody sees.

Words: `claw_words()` over 16 rows of black and 16 rows of white, in cached memory; the difference is the alpha (`see_through`, `claw-linux/hat/orb.c`). One such band between two looks at the chip, during pass 2; new words should be complete after one or two pictures. They go into the picture that is not shown, and that one is free again two pictures later.
Only when `claw_words_number()` changes. **Form of the alpha:** this makes premultiplied colours. The shade is black, for which both forms are the same; the edges of coloured letters are not. Linux's file does not say it, but it passes ARGB planes on unchanged and offers no choice of blending, and then DRM's rule is "premultiplied" (`drm_blend.c:579`): so premultiplied is likely (?). One constant in chip.cpp, and `chip try` shows one field in each form.

## 9. Remote picture

Version 1: while `live_watched()`, the cores draw, for the monitor and for the browser, as today. Correct from the first day, no reading back; the Pi gets as warm as today while somebody watches.
Drawing 15 pictures a second with the cores **beside** the chip is no good: pass 1 and then about 15 ms on three cores do not fit into one turn, so every fourth picture would be late.
Version 2 (stage 5): core 3 makes the 640x360 directly out of the chip's page (invalidate, 768 -> 640) and the letters with their alpha.

## 10. The words: made, kept, made again

`shader/make.sh` runs on white only (`just claw-pi shader`): a debian:13 container, Mesa 25.2.4 (SHA-256 a370b4c549cbfbe646b319e34d73edb50ed883978f5e95133f282f0eae39ab52), `-Dgallium-drivers=vc4 -Dtools=drm-shim`, our patch with two print statements; `dump.c` draws each program once on the stand-in for the kernel.
SKY with colour order RGBA, TOP and FLAMES with BGRA (0xAARRGGBB). `code.py` turns the print into `orb3d-code.h`:

- every number of ours goes in as 1000.5 + n, so its name is known. Two more come from Mesa itself (1 and 0, for the direction of y): code.py keeps those as constants. It stops if a name is missing in the stream, if a number is none of constant, value, texture word, address, or if a program has a varying (the trap of section 1);
- the head says: Mesa's version and checksum, SHA-256 of the shader source, "do not edit". `test/chip.sh` compares that checksum with orb-chip.frag, so a changed shader with old words fails on every computer, without Mesa.

Licence note for `LICENCES.md` of the system (say it in #199): "The words in `src/orb3d-code.h` are our shader `shader/orb-chip.frag`, compiled by Mesa 25.2.4 (vc4, MIT, Copyright 2014 Scott Mansell, 2014 Broadcom). Nothing of Mesa's text is in it. `shader/mesa-25.2.4.patch` changes MIT files. Registers and lists: after Broadcom's guide; facts read in Linux, none of its code." The BSD note for x03 stays, because the order of the records is from there.

**Numbers from the state of claw-pi:** `orb3d_values()` takes `struct flow_look l` as it is after J:403 (springs, louder bars and flames already in it) and the grey. Formulas: `design/same.c`, main(); they move into orb3d.c. Angles are reduced modulo 2 pi on the processor, because floats of the chip have 24 bits.
view = pixel to place, with `smaller`; bar4 = length of a bar, brightness, rim, burst; soft_from/by from clamp(92 / height, 0.10, 0.32) of the **page**, so sides are a pixel wide there.
Bars: for k = 0..95, p = fract((k + 0.5) / 96 + 0.25), the spectrum at p^2, as bars.patch. Tongues: sines of 7a, 13a, 23a from a table and the sum of angles, so no sine for each of 1024 angles.

## 11. The checker (any computer; for real on white)

`test/vc4.h` is a V3D made of memory: 16 MB, the registers of section 5, and a clock that is played. `v3d-run.c` talks to it through `struct v3d_ops`, so lists, words **and** state machine are the shipped ones.

**Two memories, not one:** `orb3d.c` writes into the memory of the processor, and the played chip reads another one. Only what `clean[]` names is copied over, at the time of the clean, and what the chip writes comes back only by an invalidate. With one memory a forgotten clean passes every test here and fails only on the board.
Addresses: every address that the chip gets has 0xC0000000 in it; one without is an error.

1. Binner list: walks the records, checks lengths, alignment, sizes, writes tile lists into the pool as G p. 65-71 (its own idea of what the chip writes: format 56, compressed triangles, return).
2. Render list: 114, 113, 115, 28 "nothing", then for each tile 115, 17, 24, the last 25. Each tile exactly once. Any read outside the block, or write outside sky and page, is an error.
3. Pixels: blocks of 4x4 out of the coverage of the two triangles (pixel centres; each pixel exactly once), then `qpu.h`, the interpreter, with the rules of G p. 37 and M `vc4_qpu_validate.c`: register read after write, r4 after SFU, two words after a new stream address, last three words, scoreboard not in the first two (HW-2796), no write to register files at the end.
4. Textures by address: P0, P1, T and LT with clamp, repeat, linear, nearest. Colours stored through record 113.
5. Result against `flow_exact` of `orb-exact.h`: silent (four times), voice, loud, flames begin, flames, flames + voice, grey, grey + flames, smaller; three sizes; and once more with SFU results of 12 bits. Limits: mean <= 0.6 of 255; at most 2 pixels right nowhere; no pixel moved when silent; alpha 255 everywhere; guards whole.
   "Moved" = right within 0.2 pixels, for the hard end of a bar.
6. It must notice: one wrong bit in each program, one address word missing, P1 with another size, LUMINANCE instead of ALPHA, tongues 2 KB instead of 8, T-format rows swapped, a tile twice, cache clear between the passes missing (the played cache keeps the old sky), BPOS not 0, a page whose width is no multiple of 16, one range missing in `clean[]`, a guard changed only in the memory of the chip, a semaphore record in a list, an address without 0xC, the thread bit 0, tile states not 0, CT1CA written while CTRUN is 1.
   Expected values stand in the test as numbers from the guide, never taken from a header of A or B.
7. The state machine with a played chip: right; never answers; error bit; done after 39.9 and after 40.1 ms; pass 1 done and pass 2 never; RFC going from 255 to 0; the nudge helps; the power does not come back; stuck three times; ident wrong; RFC counts while CTRUN is still 1; core 0 wants the chip while no chip picture is drawn. In each case: no wait above its limit, no register touched after STUCK except by `v3d_stop`, and the faults say where.

What it cannot show: time, real caches and errata, the real binner, the real precision of 1/x, 1/sqrt, 2^x and log2, whether the firmware takes the layers, and how the chip groups its quads (here always blocks of 4x4; so the counted words are an estimate too). The T-format is written and read by one function here, so an error in it shows only in `chip try`, where the processor reads the sky. `flow-os-pi/tools/gpu-check.py` stays as it is, for `gpu`.

**On white** (`common.just`, `systems/tools/white.sh`): `just claw-pi chip` (test/chip.sh: gcc with address and undefined sanitizers, and once -O2), `just claw-pi build`, `just claw-pi prove look turns talk browser rest small pages`.
New check in `prove look`: the log has the line "chip: ... the cores draw", no register was read, and the pictures are as before. In the emulator nothing more can be shown. The way back inside `lead()` itself is seen only by reading and by `chip try hang` on the board: part 7 tests the state machine, not the patch. flow-os-pi's `test/arm/pi.cpp` could play it, but would need stand-ins for claw and live: worth doing before the driver is on from the start (stage 5).

## 12. The first run on the board: `chip try`

It needs Nat's word for the board. It works from a shell, while the cores go on drawing. **Every line is printed before the step it names is done**, so if the Pi stops, the last line says where. Every number goes into the log too.

    1 power        firmware: domain 11 was N, is N. ident0, ident1: revision, slices, QPUs
    2 clock        asked 400, says N, measured N (while drawing: again in 6). Voltage and heat flags. L2CACTL bit 0
    3 bins         nine lists: us, bytes of the pool, PCS, ERRSTAT
    4 one picture  SKY us, TOP us, guards, alpha
    5 is it right? silent, voice, flames, grey: one pixel of 16 against orb-exact.h: mean, most, how many nowhere. If wrong: the same against the picture upside down and with red and blue changed,
                   and 16 x 9 fields, got / wanted, as hex
    6 times        3 sizes x TOP, FLAMES, 20 pictures: middle and longest, SKY and the rest. Counters (G p. 97-98; PCTRE needs bit 31, which the guide calls reserved: L `vc4_regs.h:135`, A): idle, words, waits for texture, for tiles, instruction misses. -> which size it would take
    7 layers       orb and letters for 20 s: us for a message, does it wait for the monitor, what the display hardware's own list shows, two fields for the form of the alpha
    8 (hang)       only "chip try hang": a list that waits for a semaphore for ever (record 8). us until STUCK, does the power switch bring it back, is a picture right after that

**The one line** after each start: `chip: V3D 2.1, 12 QPUs, 400 MHz (measured 399), 768x432 9.1 ms, flames 640x360 8.0 ms, 0.12 of 255 apart: the chip draws` (numbers invented), or `chip: STEP: REASON: the cores draw`. When stuck: `chip: stuck in TOP after 40 ms, list at byte 412 of 791, cs 20 pcs 4 err 0 dbge 0, picture 5312, 1st time: the cores draw, power off and on`. `chip` alone also says pictures, late ones, longest, breaks.

## 13. Order of work

0. **Today's image, nothing new:** `gpu` and `layer` on the board, by Nat's word. That answers power, clock, binner, lists, words, tiles, layers. Each later stage stands on it.
1. Agree sections 3 and 4 in #199 (also the additions to existing files and Nat's decisions below).
2. **At the same time, by different writers,** with only the headers of section 4 in common:
   - **A** `shader/*`, `src/orb3d-code.h`, `src/orb3d.[ch]`, `patches/exact.patch`
   - **B** `src/v3d-run.[ch]`
   - **C** `test/vc4.h`, `test/qpu.h`, `test/chip.c`, `test/chip.sh`: from the guide, without reading A and B's code, or both make the same mistake
   - **D** `src/chip.h`, `src/chip.cpp`, `patches/chip.patch`, additions to `claw.*`, `still.*`, `build`, `justfile`, `prove`, README, LICENCES. Only one writer here
3. Together: chip.sh green, build and prove on white, an adversarial reading of A and B against the guide.
4. **First package:** the driver is in it, and it starts with "chip off". On the board: `chip try`, then `chip try hang`, then `chip on` and ten minutes: heat, pictures a second, late ones. Way back: `chip off`, or a restart, or the image that is served now.
5. Only when that is right: on from the start. Later: remote picture from the chip (section 9), pointer in the letters.

## 14. Open

**The board has to say:** the clock that the firmware really gives; whether it says "on" for domain 11; NV with 0 varyings; tile lists used again and again without binning (nobody's example found; if wrong, bin before each pass: two more waits of the kind in section 5, same lists); real times; whether the power switch cures a hang; form of the alpha; three layers at 60 a second; whether each layer in a message waits for a turn of its own; whether RFC and CTRUN change together; time of the message; precision of the four functions (step 5 of `chip try` is the test).
TOP and FLAMES have 688 and 765 words. A gives 4 KB for the instruction cache, so 512 words: no path uses all of a program, but the counter "instruction misses" has to show it.

**Nat decides:** large flames as today, or a fifth smaller as in claw-linux (cheaper, fits the monitor; the driver can do both: `l.smaller`)? Still 30 pictures a second after a minute of silence, when the reason (three hot cores) is gone? This design changes neither.

Files of the trial: `design/orb-chip.frag`, `dump.c`, `dump.sh`, `same.c`, `qpu.h`, `out/`; on white `/mnt/nvme1/hatcher/v3d-orb-design`, which uses the Mesa of `v3d-orb-shader` there.
