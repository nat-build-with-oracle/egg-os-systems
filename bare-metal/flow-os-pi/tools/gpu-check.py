#!/usr/bin/env python3
"""gpu-check.py [WIDTHxHEIGHT ...]: the command "gpu" (src/pi/gpu.cpp, src/core/v3d.c) without a Raspberry Pi 3. No emulator has its 3D part, so this is
one that is as strict as Broadcom's guide (https://docs.broadcom.com/doc/12358545, the pages stand below): the command is compiled for this computer from the
same sources, and whenever it starts the hardware the lists in its memory get walked, record by record. Every address, length, tile and end marker has to be
right, the shader is run for each pixel, and the command itself looks at the picture. After that the lists are broken on purpose, to see that this is noticed.

It does not know what the guide does not say: how fast it is, and what else a real one wants. Needs a C++ compiler."""
import ctypes, math, os, pathlib, re, shutil, struct, subprocess, sys, tempfile
lab = pathlib.Path(__file__).resolve().parent.parent


class Wrong(Exception): pass
def need(ok, what):
    if not ok: raise Wrong(what)


# ---- the control records: how many bytes follow the number, and in which lists they may be (p. 66-71)

RECORDS = {0: (0, "BR"), 1: (0, "BR"), 4: (0, "B"), 5: (0, "B"), 6: (0, "B"), 7: (0, "BR"), 8: (0, "BR"), 16: (4, "BR"), 17: (4, "BR"), 18: (0, "BR"),
           24: (0, "R"), 25: (0, "R"), 26: (4, "R"), 27: (4, "R"), 28: (6, "R"), 29: (6, "R"), 32: (13, "BR"), 33: (9, "BR"), 65: (4, "BR"), 96: (3, "BR"),
           97: (4, "BR"), 102: (8, "BR"), 103: (4, "BR"), 105: (8, "B"), 112: (15, "B"), 113: (10, "R"), 114: (13, "R"), 115: (2, "R")}
STALE = 0xDEADDEAD                                             # what is in the tile buffer when nobody has cleared it


class Memory:
    """What the hardware may touch: parts with a name. Addresses are those of the hardware, 0xC0000000 and up: past all caches (BCM2837 peripherals, p. 5)"""
    def __init__(self): self.parts = {}
    def add(self, name, bus, pointer, size): self.parts[name] = (bus, pointer, size)
    def find(self, at, size, inside, why, align=1):
        need(at >> 30 == 3, f"{why}: address 0x{at:08x} does not go past the caches")
        need(at % align == 0, f"{why}: address 0x{at:08x} is no multiple of {align}")
        bus, pointer, n = self.parts[inside]
        need(bus <= at and at + size <= bus + n, f"{why}: 0x{at:08x} + {size} is not inside of \"{inside}\" (0x{bus:08x} + {n})")
        return pointer + at - bus
    def read(self, *a, **k): return ctypes.string_at(self.find(*a, **k), a[1])
    def write(self, at, data, inside, why): ctypes.memmove(self.find(at, len(data), inside, why), data, len(data))


def walk(memory, at, end, inside, mode):
    """Yields (address, number, its data). The list has to end exactly where the register says (p. 62, 86)"""
    while at != end:
        need(at < end, f"the last record goes past the end of the list by {at - end} bytes")
        code = memory.read(at, 1, inside, "a list")[0]
        need(code in RECORDS, f"record {code} is reserved, or not known here")
        size, modes = RECORDS[code]
        need(mode in modes, f"record {code} may not be in a list of kind {mode}")
        need(at + 1 + size <= end, f"record {code} is cut off by the end of the list")
        yield at, code, memory.read(at + 1, size, inside, f"record {code}")
        at += 1 + size


# ---- the shader (p. 26-38)

def shader(memory, at, varyings):
    """Reads it up to its end, looks at the rules on p. 37, and returns the instructions"""
    code = []
    while not (len(code) > 2 and code[-3][0] == 3):
        need(len(code) < 100, "the shader has no end")
        low, high = struct.unpack("<II", memory.read(at + 8 * len(code), 8, "shader", "the shader", align=8))
        code.append((high >> 28, high, low))
    read, touched, last_write = 0, False, set()
    for i, (sig, high, low) in enumerate(code):
        tail = i >= len(code) - 3
        need(sig in (1, 3, 5, 13, 14), f"instruction {i}: signal {sig} is not known here")
        swap, add_to, mul_to = high >> 12 & 1, high >> 6 & 63 if high >> 17 & 7 else 39, high & 63 if high >> 14 & 7 else 39
        writes = {("b" if swap else "a", add_to), ("a" if swap else "b", mul_to)}
        tile = [w for w in (add_to, mul_to) if 43 <= w <= 47]
        for w in (add_to, mul_to): need(w in (32, 33, 34, 35, 39, 46) or w < 32, f"instruction {i}: writes to {w}, not known here")
        if tile:
            need(i >= 2 and len(tile) == 1, f"instruction {i}: the first two may not wait for the tile buffer, and none may use it twice")
            touched = True
        if sig == 5: need(touched, f"instruction {i}: gives the pixel free before it is written")
        reads = set()
        if sig != 14:
            reads = {("a", low >> 18 & 63)} | ({("b", low >> 12 & 63)} if sig != 13 else set())
            n = sum(r[1] == 35 for r in reads)
            need(n < 2, f"instruction {i}: reads two varyings")
            read += n
            for r in reads: need(r[1] < 32 or r[1] in (35, 39), f"instruction {i}: reads from {r[1]}, not known here")
            need(not (n and tail), f"instruction {i}: reads a varying too late")
            need(not {r for r in reads if r[1] < 32} & last_write, f"instruction {i}: reads what the one before has written into a register file")
        if tail: need(all(x[1] != 14 for x in writes | reads), f"instruction {i}: register 14 belongs to the next shader already")
        if sig == 3: need(add_to >= 32 and mul_to >= 32, f"instruction {i}: the end may not write to a register file")
        last_write = {w for w in writes if w[1] < 32}
    need(read == varyings, f"the shader reads {read} varyings, and there are {varyings}")
    need(touched, "the shader writes no pixel")
    return code


number = lambda u: struct.unpack("<f", struct.pack("<I", u & 0xffffffff))[0]
bits = lambda f: struct.unpack("<I", struct.pack("<f", f))[0]


def pixel(code, w, varyings):
    """The value that one pixel gets. varyings: (what the hardware has worked out, what is still to be added)"""
    r, a, b, left, out = [0] * 6, {15: bits(w)}, {}, list(varyings), None
    for sig, high, low in code:
        pm, pack, add_if, mul_if, swap = high >> 24 & 1, high >> 20 & 15, high >> 17 & 7, high >> 14 & 7, high >> 12 & 1
        need(add_if < 2 and mul_if < 2 and not high >> 13 & 1, "conditions are not known here")
        r5 = None
        if sig == 14: added = multiplied = low
        else:
            def fetch(file, at):
                nonlocal r5
                if at != 35: return file.get(at, 0)
                part, r5 = left.pop(0)
                return bits(part)
            need(not high >> 25 & 7, "unpacking is not known here")
            va, small = fetch(a, low >> 18 & 63), low >> 12 & 63
            vb = fetch(b, small) if sig != 13 else small if small < 16 else small - 32 & 0xffffffff if small < 32 else bits(2.0 ** (small - 32 if small < 40 else small - 48))
            need(sig != 13 or small < 48, "rotating is not known here")
            port = lambda n: (r + [va, vb])[n]
            x, y, p, q = port(low >> 9 & 7), port(low >> 6 & 7), port(low >> 3 & 7), port(low & 7)
            op, mul = low >> 24 & 31, low >> 29
            need(op in (0, 1, 2, 21), f"operation {op} is not known here"); need(mul in (0, 1, ), f"multiplication {mul} is not known here")
            added = {0: lambda: 0, 1: lambda: bits(number(x) + number(y)), 2: lambda: bits(number(x) - number(y)), 21: lambda: x | y}[op]()
            multiplied = bits(number(p) * number(q)) if mul else 0
        for value, to, on, file, mine in ((added, high >> 6 & 63, add_if, b if swap else a, 0), (multiplied, high & 63, mul_if, a if swap else b, 1)):
            if not on or to == 39: continue
            shift = None
            if pack:
                need(pm and mine and 4 <= pack <= 7, "this way of packing is not known here")
                value, shift = min(255, max(0, math.floor(number(value) * 255 + .5))), 8 * (pack - 4)
            if 32 <= to <= 35: r[to - 32] = value if shift is None else r[to - 32] & ~(255 << shift) | value << shift
            elif to == 46: out = value
            else: file[to] = value
        if r5 is not None: r[5] = bits(r5)
    return out


# ---- the hardware

class Hardware:
    def __init__(self, memory): self.memory, self.fault, self.notes = memory, None, []

    def bin(self, at, end):                                    # (p. 62, 65, 80, 81)
        m, seen, state = self.memory, [], {}
        for where, code, d in walk(m, at, end, "binning", "B"):
            need(not seen or seen[-1] != 4, "something stands after the end (4)")
            need(bool(seen) or code == 112, "the list does not begin with the settings (112)")
            seen.append(code)
            if code == 112:
                pool, size, states, wide, high, flags = struct.unpack("<IIIBBB", d)
                need(wide and high, "no tiles")
                m.find(pool, size, "pool", "memory for the lists of the tiles", align=4096)
                m.find(states, 48 * wide * high, "states", "states of the tiles", align=16)
                need(pool >> 28 == pool + size - 1 >> 28, "the memory for the lists crosses 256 MB")
                need(flags == 4, f"flags 0x{flags:02x}: expected are blocks of 32 bytes, states that get cleared, and nothing else")
                need(size >= wide * high * 32 + 4096, "there is not enough memory for the lists")
                self.bins = pool, wide, high
            if code == 102: state["window"] = struct.unpack("<HHHH", d)
            if code == 96:
                flags = int.from_bytes(d, "little")
                need(flags & 3 == 3 and flags >> 12 & 7 == 7 and not flags & ~0x7003, f"switches 0x{flags:06x}: expected are both sides, any depth")
                state["switches"] = flags
            if code == 103: state["centre"] = [v / 16 for v in struct.unpack("<hh", d)]
            if code == 105: state["scale"] = [v / 16 for v in struct.unpack("<ff", d)]
            if code == 65: state["record"], = struct.unpack("<I", d)
            if code == 33:
                need(6 in seen, "corners before the start (6)")
                for k in ("window", "switches", "centre", "scale", "record"): need(k in state, f"corners, but no {k} before them")
                kind, n, first = struct.unpack("<BII", d)
                need(kind == 4 and n == 3 and first == 0, "expected is one triangle")
                state["triangle"] = self.triangle(state)
        need(seen[-1:] == [4], "the list does not end with 4: nobody would write down the lists of the tiles")
        need(seen.count(6) == 1 and "triangle" in state, "expected are one start and one triangle")
        need(state["window"][2] <= wide * 64 and state["window"][3] <= high * 64, "the window is larger than all tiles")
        need([2 * v for v in state["centre"]] == list(state["window"][2:]) and state["centre"] == state["scale"], "centre, scale and window do not belong together")
        # What the hardware writes down: for each tile a list that ends with "back" (18). In ours the triangle is only the number 33
        corners, touched = state["triangle"][0], 0
        for i in range(wide * high):
            hit = overlaps(corners, i % wide * 64, i // wide * 64)
            touched += hit
            m.write(pool + 32 * i, bytes([33, 4]) + struct.pack("<II", 3, 0) + bytes([18]) if hit else bytes([18]), "pool", "the list of a tile")
        self.used, self.drawing, self.window = pool + 32 * wide * high, state["triangle"], state["window"]
        self.note(f"list of {end - at} bytes that finds the tiles of the triangle: {len(seen)} records, it touches {touched} of {wide * high}")

    def triangle(self, state):
        m = self.memory
        flags, stride, uniforms, varyings, code, numbers, corners = struct.unpack("<BBBBIII", m.read(state["record"], 16, "record", "the record of the shader", align=16))
        need(flags == 1 and not uniforms, f"flags {flags}: expected is a shader with one thread, corners without a head")
        need(stride == 4 * (3 + varyings), f"{stride} bytes for a corner with {varyings} varyings")
        m.find(numbers, 16, "nothing", "numbers for the shader", align=4)
        out = []
        for i in range(3):
            d = m.read(corners + i * stride, stride, "corners", "a corner", align=4)
            x, y, z, w, *v = struct.unpack(f"<hhff{varyings}f", d)
            need(0 <= z <= 1 and w > 0, "depth or W of a corner")
            x, y = x / 16 + state["centre"][0], y / 16 + state["centre"][1]
            left, top, wide, high = state["window"]
            need(left <= x <= left + wide and top <= y <= top + high, f"a corner at {x}, {y} is outside of the window, and nobody clips it")
            out.append((x, y, w, v))
        return out, shader(m, code, varyings), varyings

    def shade(self, x, y):                                     # what the hardware works out for a pixel: varyings are linear, for all W here are 1 (p. 51)
        (a, b, c), code, n = self.drawing
        need(a[2] == b[2] == c[2] == 1, "perspective is not known here")
        area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])
        s = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / area
        t = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / area
        if s < 0 or t < 0 or s + t > 1: return None
        return pixel(code, 1., [(s * (b[3][i] - a[3][i]) + t * (c[3][i] - a[3][i]), a[3][i]) for i in range(n)])

    def render(self, at, end):                                 # (p. 62, 65-67, 71)
        m, buffer, stored, tile, config, clear, last, order, branched = self.memory, None, {}, None, None, None, False, [], 0
        for where, code, d in walk(m, at, end, "rendering", "R"):
            need(not last, "something stands after the last tile (25)")
            order.append(code)
            if code == 1: continue
            if code == 114:
                need(config is None, "the colours come after the settings")
                one, two, depth, stencil = struct.unpack("<IIIB", d)
                need(one == two, "every second pixel would get another colour")
                clear = one
            elif code == 113:
                need(config is None and set(order) <= {113, 114}, "the settings (113) are not at the beginning")
                page, w, h, flags = struct.unpack("<IHHH", d)
                need(flags == 4, f"flags 0x{flags:04x}: expected are rows without gaps and 8 bits for each colour")
                m.find(page, w * h * 4, "page", "the page", align=16)
                config = page, w, h, (w + 63) // 64, (h + 63) // 64
                buffer = STALE
            elif code == 115:
                need(config is not None, "a tile before the settings"); need(tile is None, "a tile begins, and the one before was not stored")
                tile = d[0], d[1], None
                need(tile[0] < config[3] and tile[1] < config[4], f"tile {tile[:2]} is outside of the page")
            elif code == 17:
                need(tile and not tile[2], "a list of a tile, but no tile")
                to, = struct.unpack("<I", d)
                pool, wide, high = self.bins
                need((wide, high) == config[3:5], "the two lists do not have the same tiles")
                need(to == pool + 32 * (tile[1] * wide + tile[0]), f"tile {tile[:2]} gets the list of another one")
                inside, a = [], to
                while not inside or inside[-1] != 18:
                    inside.append(m.read(a, 1, "pool", "the list of a tile")[0]); a += 1 + RECORDS[inside[-1]][0]
                tile, branched = (*tile[:2], 33 in inside), branched + 1
            elif code == 28:
                need(tile and d == bytes(6), "expected is only the store that stores nothing")
                buffer, tile = clear, None
            elif code in (24, 25):
                need(tile, "a store without a tile"); need(tile[:2] not in stored, f"tile {tile[:2]} is stored twice")
                stored[tile[:2]] = buffer, tile[2]
                buffer, tile, last = clear, None, code == 25
            else: raise Wrong(f"record {code} is not expected here")
        need(last, "no tile says that it is the last one (25): the hardware would never report the end")
        page, w, h, wide, high = config
        need(len(stored) == wide * high, f"{len(stored)} of {wide * high} tiles are stored")
        need(branched in (0, wide * high), "only some of the tiles have a list")
        for (tx, ty), (colour, drawn) in stored.items():
            across = min(64, w - tx * 64)
            for y in range(ty * 64, min(h, ty * 64 + 64)):
                row = [colour] * across
                if drawn:
                    for x in range(across):
                        p = self.shade(tx * 64 + x + .5, y + .5)
                        if p is not None: row[x] = p
                m.write(page + (y * w + tx * 64) * 4, struct.pack(f"<{across}I", *row), "page", "a row of a tile")
        self.note(f"list of {end - at} bytes that draws {'the triangle' if branched else 'a colour'}: {len(order)} records, {wide * high} tiles")

    def note(self, line):
        if line not in self.notes: self.notes.append(line)


def overlaps(corners, x, y):                                   # a triangle and a tile: no line between them (the sides of both are enough to look at)
    a = [(c[0], c[1]) for c in corners]; b = [(x, y), (x + 64, y), (x + 64, y + 64), (x, y + 64)]
    for shape in (a, b):
        for i, p in enumerate(shape):
            q = shape[(i + 1) % len(shape)]; n = q[1] - p[1], p[0] - q[0]
            u, v = ([n[0] * c[0] + n[1] * c[1] for c in s] for s in (a, b))
            if max(u) < min(v) or max(v) < min(u): return False
    return True


# ---- the command, with a small Circle around it

FAKES = {"sysconfig.h": "#pragma once\n#define CORES 4\n#define IRQ_LEVEL 1\ntypedef int boolean;\n", "spinlock.h": "#pragma once\nstruct CSpinLock { CSpinLock(int = 0) { } void Acquire(void) { } void Release(void) { } };",
    "sched/task.h": "#pragma once\nstruct CTask { CTask(unsigned = 0) { } virtual ~CTask(void) { } void SetName(const char *) { } virtual void Run(void) = 0; };",
    "bcm2835.h": "#pragma once\n#include <stdint.h>\n#define ARM_IO_BASE 0x3F000000\n#define BUS_ADDRESS(p) (0xC0000000 | ((p) & 0x3FFFFFFF))\n",
    "bcmpropertytags.h": "#pragma once\nextern int (*fake_ask)(uint32_t *, unsigned);\nstruct CBcmPropertyTags { bool GetTags(void *p, unsigned n) { return fake_ask((uint32_t *)p, n); } };",
    "memio.h": "#pragma once\n#include <stdint.h>\nextern uint32_t (*fake_read)(uint32_t); extern void (*fake_write)(uint32_t, uint32_t);\nstatic inline uint32_t read32(uintptr_t a) { return fake_read((uint32_t)a); }\nstatic inline void write32(uintptr_t a, uint32_t v) { fake_write((uint32_t)a, v); }",
    "synchronize.h": "#pragma once\n#define DataSyncBarrier() __sync_synchronize()\n#define CleanAndInvalidateDataCacheRange(a, n) ((void)(a), (void)(n))"}
MAIN = r"""
#include <stdarg.h>
#include <stdio.h>
#include <gpu.cpp>
int (*fake_ask)(uint32_t *, unsigned); uint32_t (*fake_read)(uint32_t); void (*fake_write)(uint32_t, uint32_t);
struct screen screen; static uint64_t us;
uint64_t clock_us(void) { return us += 7; }
uint32_t now(void) { return us / 1000; }
void let_others(unsigned ms) { us += ms * 1000; }
void say(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); puts(""); }
void Shell::Run(void) { }
void Shell::print(const char *f, ...) { va_list a; va_start(a, f); printf("    "); vprintf(f, a); fflush(stdout); }
struct Out : Shell { Out(void) : Shell("") { } void write(int, const char *, size_t) override { } int read(char *, int) override { return 0; } enum edit edit(char) override { return EDIT_DONE; } };
extern "C" {
void start(void *a, void *r, void *w, int x, int y) { fake_ask = (decltype(fake_ask))a, fake_read = (decltype(fake_read))r, fake_write = (decltype(fake_write))w; screen.w = x, screen.h = y; }
void command(int which) { static Out out; char none[] = "", *words[4] = { none, none, none, none }; (which ? gpu_layer : gpu_probe)(&out, words); }
size_t part(const char *n, void **at) {
#define PART(p) if (!strcmp(n, #p)) return *at = &work.p, sizeof work.p
    PART(pool); PART(states); PART(shader); PART(corners); PART(record); PART(nothing); PART(binning); PART(rendering);
    if (!strcmp(n, "small")) return *at = small, sizeof small;
    if (!strcmp(n, "line")) return *at = line, sizeof line;
    return *at = room + GUARD, room ? (size_t)page.w * page.h * 4 : 0; }
unsigned wrong(void) { return v3d_triangle_wrong(room + GUARD, &page, 0xff102040, 0, page.h); }
}
"""
folder = tempfile.TemporaryDirectory()


def build():
    d = pathlib.Path(folder.name)
    for name, text in FAKES.items(): (d / "circle" / name).parent.mkdir(parents=True, exist_ok=True); (d / "circle" / name).write_text(text)
    (d / "main.cpp").write_text(MAIN)
    for f in ("v3d", "letters", "letters-px"): subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-fPIC", "-c", str(lab / f"src/core/{f}.c"), "-o", str(d / f"{f}.o")], check=True)
    subprocess.run([next(filter(shutil.which, ("g++", "clang++")), "g++"), "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wno-parentheses", "-shared", "-fPIC", "-DRASPPI=3", "-I", str(d), "-I", str(lab / "src/pi"), "-o", str(d / "gpu.so"), str(d / "main.cpp"), *map(str, d.glob("*.o"))], check=True)
    return ctypes.CDLL(str(d / "gpu.so"))


ASK, READ, WRITE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.POINTER(ctypes.c_uint32), ctypes.c_uint), ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.c_uint32), ctypes.CFUNCTYPE(None, ctypes.c_uint32, ctypes.c_uint32)


class Pi:
    """Firmware and registers (p. 82-97). break_it(memory, thread): changes a list before the hardware gets it"""
    def __init__(self, lib, w, h, break_it=None, identity=0x02443356):
        self.lib, self.memory, self.break_it, self.identity, self.on, self.r, self.planes, self.known = lib, Memory(), break_it, identity, 0, {0x4: 12 << 28 | 1 << 24 | 16 << 16 | 0x2431}, {}, {}
        self.hardware, self.starts = Hardware(self.memory), 0
        self.calls = ASK(self.ask), READ(self.read), WRITE(self.write)
        lib.start(*self.calls, w, h)

    def map(self):
        for name in ("pool", "states", "shader", "corners", "record", "nothing", "binning", "rendering", "page", "small", "line"):
            at = ctypes.c_void_p(); self.lib.part.restype = ctypes.c_size_t
            n = self.lib.part(name.encode(), ctypes.byref(at)); self.memory.add(name, 0xC0000000 | at.value & 0x3fffffff, at.value, n)

    def ask(self, m, n):
        if m[0] == 0x38030 and m[3] == 11: self.on = m[4]
        if m[0] == 0x30030 and m[3] == 11: m[4] = self.on
        if m[0] in (0x30002, 0x30047, 0x30004) and m[3] == 5: m[4] = 400000000
        if m[0] == 0x40016: m[3] = 2
        if m[0] == 0x48015: self.plane(b"".join(struct.pack("<I", m[3 + i]) for i in range(15)))
        m[2] = 0x80000000 | m[1]
        return 1

    def plane(self, d):
        self.map()
        display, number, kind, layer, w, h, pitch, _, x0, y0, w0, h0, x, y, tw, th, alpha, parts, _, _, at, *_ = struct.unpack("<BBBbHHHHIIIIhhHHBBBBIIIII", d)
        if kind:
            need((display, w0, h0, parts, pitch, alpha) == (2, w << 16, h << 16, 1, w * 4, 255), "the message for a layer")
            self.memory.find(at, pitch * h, "small" if kind == 44 else "line", "the picture of a layer", align=64)
            need(x >= 0 and y >= 0 and x + tw <= 1280 and y + th <= 720, "the layer is not on the monitor")
        self.planes[number] = (layer, w, h, x, y, tw, th, at) if kind else None

    def read(self, a):
        v3d = a - 0x3FC00000
        if v3d >= 0:
            need(self.on, "a register of the 3D part is read, and it has no power")
            return self.identity if v3d == 0 else self.r.get(v3d, 0)
        a -= 0x3F400000                                        # the display: our page and what was asked for, on channel 1
        lists = [(1 << 30 | 4 << 24, 0, 0, 0xFE000000)] + [(1 << 30 | 4 << 24, 0, 0, p[7]) for p in self.planes.values() if p]
        words = [w for l in lists for w in l] + [1 << 31]
        return {0x50: 1 << 31 | 1280 << 12 | 720, 0x34: 100}.get(a, words[(a - 0x2000) // 4 - 100] if 0 <= (a - 0x2000) // 4 - 100 < len(words) else 0)

    def write(self, a, v):
        r = a - 0x3FC00000
        need(self.on and self.identity == 0x02443356, "a register of the 3D part is written, and it has no power or is another one")
        need(r in (0x20, 0x24, 0x38, 0x504, 0x100, 0x104, 0x108, 0x10c, 0x110, 0x114), f"nobody should write to register 0x{r:x}")
        self.r[r] = v
        if r not in (0x108, 0x10c): return
        self.starts += 1
        thread = r == 0x10c
        try:
            self.map()
            if self.break_it: self.break_it(self, thread)
            at, v = self.r[0x114 if thread else 0x110], self.r[r]
            whole = thread, at, v, *(self.memory.read(self.memory.parts[n][0], self.memory.parts[n][2], n, n) for n in ("shader", "corners", "record", "binning", "rendering"))
            page = self.memory.parts["page"]
            if thread and whole in self.known: ctypes.memmove(page[1], self.known[whole], page[2])     # the same as before
            else: (self.hardware.render if thread else self.hardware.bin)(at, v)
            if thread: self.known = {whole: ctypes.string_at(page[1], page[2])}
        except Wrong as e: self.hardware.fault = self.hardware.fault or str(e); return             # and the command has to notice that nothing comes
        done = 0x138 if thread else 0x134
        self.r[done] = self.r.get(done, 0) + 1 & 255
        if not thread: self.r[0x300] = self.hardware.used


class Half(Pi):
    """A firmware that takes the first layer and refuses the message with the second one"""
    def ask(self, m, n): return 0 if m[0] == 0x48015 and m[3] >> 8 & 255 == 2 and m[3] >> 16 & 255 else super().ask(m, n)


def main():
    lib = build(); lib.wrong.restype = ctypes.c_uint; failed = 0
    # The page of the command keeps the size it had first, so each size gets a library of its own
    sizes = [tuple(map(int, a.split("x"))) for a in sys.argv[1:]] or [(1280, 720)]
    if len(sizes) > 1: return max(subprocess.run([sys.executable, __file__, f"{w}x{h}"]).returncode for w, h in sizes)
    w, h = sizes[0]
    print(f"== {w}x{h}: another identity, then the right one", flush=True)
    pi = Pi(lib, w, h, identity=0); lib.command(0); failed += bool(pi.starts or pi.on)
    pi = Pi(lib, w, h); lib.command(0)
    print(*("    " + n for n in pi.hardware.notes), sep="\n")
    print(f"    {pi.starts} lists walked, {pi.hardware.fault or 'nothing wrong'}; pixels of the last picture that are wrong: {lib.wrong()}; power: {'STILL ON' if pi.on else 'off'}", flush=True)
    failed += bool(pi.hardware.fault or pi.on or lib.wrong() or pi.starts != 60)
    print("== layer", flush=True)
    pi = Half(lib, w, h); lib.command(1); left = any(pi.planes.values()); failed += left
    print(f"    only the first one was taken, and it is {'STILL THERE' if left else 'gone again'}", flush=True)
    pi = Pi(lib, w, h); lib.command(1); print("    ", pi.planes); failed += not (pi.planes.get(1) and pi.planes.get(2))

    print("== broken on purpose: each has to be noticed", flush=True)
    def poke(part, at, data, thread=1):                        # some bytes of what the hardware reads
        def f(pi, t):
            if t != thread: return
            new, where = data(pi) if callable(data) else data, at(pi) if callable(at) else at
            if where is not None: ctypes.memmove(pi.memory.parts[part][1] + where, new, len(new))
        return f
    def short(pi, t):
        if t: pi.r[0x10c] -= 1
    def record(code, more, thread=0):                          # where the record of that number is in a list
        def at(pi):
            r = 0x114 if thread else 0x110
            return next((a - pi.r[r] + more for a, c, _ in walk(pi.memory, pi.r[r], pi.r[r - 8], "rendering" if thread else "binning", "BR"[thread]) if c == code), None)
        return at
    word, half, base = (lambda v: struct.pack("<I", v)), (lambda v: struct.pack("<H", v)), (lambda pi, n: pi.memory.parts[n][0])
    r = lambda code, more: record(code, more, 1)
    faults = [  # what is broken, how, and what has to be said about it
        ("the page at an address of the processor", poke("rendering", r(113, 1), word(0x1000)), "does not go past the caches"),
        ("the page is 16 rows higher", poke("rendering", r(113, 7), half(h + 16)), 'not inside of "page"'),
        ("another colour format", poke("rendering", r(113, 9), half(0)), "expected are rows without gaps"),
        ("the first tile before the settings", poke("rendering", r(113, 0), bytes([115, 0, 0] + [1] * 8)), "a tile before the settings"),
        ("no store of nothing before the first tile", poke("rendering", r(115, 0), bytes([1] * 10)), "not as it should be"),
        ("a tile twice", poke("rendering", r(24, -2), b"\1\0"), "stored twice"),
        ("a tile outside", poke("rendering", r(24, -2), b"\77\0"), "outside of the page"),
        ("the last tile does not say so", poke("rendering", r(25, 0), b"\30"), "no tile says that it is the last one"),
        ("a tile too early says that it is the last one", poke("rendering", r(24, 0), b"\31"), "stands after the last tile"),
        ("the end of the list is one byte too early", short, "no tile says that it is the last one"),
        ("the memory for the tiles is 32 bytes later", poke("binning", record(112, 1), lambda pi: word(base(pi, "pool") + 32), 0), "no multiple of 4096"),
        ("more memory for the tiles than there is", poke("binning", record(112, 5), word(65536 + 4096), 0), 'not inside of "pool"'),
        ("one tile less across", poke("binning", record(112, 13), bytes([(w + 63) // 64 - 1]), 0), "window is larger"),
        ("nothing at the end of the first list", poke("binning", record(4, 0), b"\1", 0), "does not end with 4"),
        ("one corner more", poke("binning", record(33, 2), word(4), 0), "expected is one triangle"),
        ("a corner outside", poke("corners", 0, struct.pack("<h", 16 * w), 0), "outside of the window"),
        ("the record of the shader is 4 bytes off", poke("binning", record(65, 1), lambda pi: word(base(pi, "record") + 4), 0), "no multiple of 16"),
        ("bytes for a corner", poke("record", 1, b"\30", 0), "bytes for a corner"),
        ("the shader has no end", poke("shader", 9 * 8 + 7, b"\20", 0), 'not inside of "shader"'),
        ("the shader reads only one number", poke("shader", 8, word(0x019e7140), 0), "reads 1 varyings"),
        ("the shader mixes up red and blue", poke("shader", 5 * 8 + 6, b"\x40", 0), "not as it should be"),
        ("tile lists of the neighbour", poke("rendering", r(17, 1), lambda pi: word(base(pi, "pool") + 32)), "the list of another one")]
    for name, f, why in faults:
        said = tempfile.TemporaryFile(); keep = os.dup(1); sys.stdout.flush(); os.dup2(said.fileno(), 1)               # what the command says goes there
        pi = Pi(lib, w, h, f)
        try: lib.command(0)
        finally: os.dup2(keep, 1); os.close(keep)
        said.seek(0); told = said.read().decode()
        found = pi.hardware.fault or ("the picture is not as it should be, and the command says so" if re.search(r"[1-9]\d* wrong pixels", told) else "")
        good = why in found and not pi.on and ("wrong" in told or "stopped with an error" in told)                     # and the command has to notice it as well
        print(f"  {'ok     ' if good else 'MISSED '} {name}: {found}", flush=True)
        failed += not good
    print("ALL RIGHT" if not failed else f"{failed} THINGS ARE WRONG")
    return failed


if __name__ == "__main__": sys.exit(1 if main() else 0)
