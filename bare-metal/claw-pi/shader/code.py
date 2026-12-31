#!/usr/bin/env python3
"""The words of orb-chip.frag, out of what Mesa printed, as src/orb3d-code.h. make.sh calls it.

    code.py orb-chip.frag SHA256-OF-MESA sky.txt top.txt flames.txt > orb3d-code.h

It stops at everything that it does not know: a number that is wrong here is a wrong picture there, and nobody would see why."""
import hashlib
import re
import struct
import sys

PROGRAMS = ("sky", "top", "flames")
CONSTANT, OURS, TEXTURE_0, TEXTURE_1, HERE = 0, 1, 6, 7, 24    # enum quniform_contents in vc4_qir.h of Mesa 25.2.4
COLOUR = {"sky": 53, "top": 54, "flames": 54}                  # PIPE_FORMAT_R8G8B8A8_UNORM, PIPE_FORMAT_B8G8R8A8_UNORM there
# What dump.c asks for: the second word says the size and how it is read, the first one the kind of texel. SKY with 384x216; the real size is filled in for each picture
SKY = 0x0D818005
TEXTURES = {SKY: (0, "sky", 0x00), 0x00106095: (1, "bars", 0x60), 0x00140004: (2, "tongues", 0x70)}


def stop(what):
    sys.exit(f"code.py: {what}")


def read(name, path):
    names, head, kinds, code, written, good = {}, None, [], [], {}, False
    with open(path, encoding="utf-8", errors="replace") as lines:
        on = False                                             # inside the fragment program, not in those for corners that Mesa makes beside it
        for line in lines:
            if m := re.match(r"ORB name (\S+) (\w+) (\d)$", line):
                names[float(m[1])] = (m[2], int(m[3]))
            elif m := re.match(r"ORB program (\d+) stage (\d+) threaded (\d+) inputs (\d+) uniforms (\d+) textures (\d+) insts (\d+) colour (-?\d+)$", line):
                on = m[2] == "2"
                if on:
                    if head:
                        stop(f"{name}: two fragment programs")
                    head = [int(x) for x in m.groups()]
            elif line.startswith("ORB input") and on:
                stop(f"{name}: a varying. Mesa moved a part of the sum to the corners, so the numbers do not mean what the source says")
            elif (m := re.match(r"ORB uniform (\d+) kind (\d+) data 0x([0-9a-f]+) ", line)) and on:
                if int(m[1]) != len(kinds):
                    stop(f"{name}: number {m[1]} is out of order")
                kinds.append((int(m[2]), int(m[3], 16)))
            elif (m := re.match(r"ORB code (\d+) 0x([0-9a-f]{16}) ", line)) and on:
                if int(m[1]) != len(code):
                    stop(f"{name}: word {m[1]} is out of order")
                code.append(int(m[2], 16))
            elif (m := re.match(r"ORB written (\d+) (\d+) 0x([0-9a-f]+) ", line)) and head and int(m[1]) == head[0]:
                if written.setdefault(int(m[2]), int(m[3], 16)) != int(m[3], 16):
                    stop(f"{name}: number {m[2]} was written two times, differently")
            elif line == "gl error 0\n":
                good = True
    if not good or not head:
        stop(f"{name}: it was not drawn, see {path}")
    _, _, threaded, inputs, uniforms, textures, insts, colour = head
    if threaded or inputs:
        stop(f"{name}: threaded {threaded}, varyings {inputs}, and both have to be 0")
    if colour != COLOUR[name]:
        stop(f"{name}: colours in the order {colour}, not {COLOUR[name]}")
    if len(kinds) != uniforms or len(code) != insts or sorted(written) != list(range(uniforms)):
        stop(f"{name}: {len(kinds)} of {uniforms} numbers, {len(written)} of them written, {len(code)} of {insts} words")
    if {w >> 60 for w in code} & {2, 6}:
        stop(f"{name}: a thread switch, and the records say one thread")

    number, value, here, half, texture = [], [], [], {}, []
    for i, (kind, data) in enumerate(kinds):
        w = written[i]
        f = struct.unpack("<f", struct.pack("<I", w))[0]
        fill = 0
        if kind == CONSTANT:
            if w != data:
                stop(f"{name}: constant {i} was written as another one")
            fill = w
        elif kind == OURS and f in names:
            value.append((i, *names[f], data))
        elif kind == OURS and f in (0, 1):                     # Mesa's own two, for the direction of y: times 1, plus 0
            fill = w
            half.setdefault("mesa", []).append((data, f))
        elif kind == TEXTURE_0:
            half[data] = (i, w)
        elif kind == TEXTURE_1 and data in half and w in TEXTURES:
            (p0, bits0), (what, _, wanted) = half.pop(data), TEXTURES[w]
            if bits0 != wanted:
                stop(f"{name}: texture at {p0} says {bits0:#x}, not {wanted:#x}")
            texture.append((p0, i, what, bits0, w & 0xFF if w == SKY else w))
        elif kind == HERE:
            here.append(i)
        else:
            stop(f"{name}: number {i} is of kind {kind}, data {data:#x}, written {w:#010x} ({f:g}), and nobody knows it")
        number.append(fill)
    mesa = half.pop("mesa", [])
    if sorted(f for _, f in mesa) != [0, 1] or min(d for d, _ in mesa) <= max(v[3] for v in value):
        stop(f"{name}: of Mesa's own numbers there are {mesa}, not one 1 and one 0 behind all of ours")
    if half or len(texture) != textures:
        stop(f"{name}: {len(texture)} of {textures} textures")
    missing = {n for n, _ in names.values()} - {v[1] for v in value}
    if missing:
        stop(f"{name}: never read: {', '.join(sorted(missing))}")
    return {"word": code, "number": number, "value": value, "here": here, "texture": texture}


def rows(items, each):
    return "\n".join("    " + " ".join(f"{x}," for x in items[i:i + each]) for i in range(0, len(items), each))


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    with open(sys.argv[1], "rb") as f:
        source = hashlib.sha256(f.read()).hexdigest()
    programs = {name: read(name, path) for name, path in zip(PROGRAMS, sys.argv[3:])}
    print(f"""// Made by shader/make.sh. Do not edit: change shader/orb-chip.frag and make it again
// SHA-256 of shader/orb-chip.frag: {source}
// Compiled by Mesa 25.2.4, driver vc4. SHA-256 of mesa-25.2.4.tar.xz: {sys.argv[2]}
#ifndef ORB3D_CODE_H
#define ORB3D_CODE_H

#include <stddef.h>
#include <stdint.h>
#include "orb3d.h"

struct orb3d_texture {{ uint16_t p0, p1; uint8_t what; uint32_t bits0, bits1; }};              // what: 0 sky, 1 bars, 2 tongues. p0, p1: which numbers. The size of the sky is not in bits1
struct orb3d_code {{ const uint64_t *word; int words; const uint32_t *number; int numbers;    // number: constants in place, 0 where something is filled in
                    const uint16_t (*value)[2]; int values;    // which number, which float of struct orb3d_values
                    const uint16_t *here; int heres;           // numbers that are the bus address of this very stream
                    const struct orb3d_texture *texture; int textures; }};
#define V(name, n) (offsetof(struct orb3d_values, name) / 4 + (n))
""")
    for name, p in programs.items():
        print(f"static const uint64_t orb3d_{name}_word[] = {{\n{rows([f'0x{w:016x}' for w in p['word']], 8)}\n}};")
        print(f"static const uint32_t orb3d_{name}_number[] = {{\n{rows([f'0x{w:08x}' if w else '0' for w in p['number']], 14)}\n}};")
        print(f"static const uint16_t orb3d_{name}_value[][2] = {{\n{rows([f'{{ {i}, V({n}, {k}) }}' for i, n, k, _ in p['value']], 7)}\n}};")
        if p["here"]:
            print(f"static const uint16_t orb3d_{name}_here[] = {{ {', '.join(map(str, p['here']))} }};")
        if p["texture"]:
            print(f"static const struct orb3d_texture orb3d_{name}_texture[] = {{ {', '.join(f'{{ {a}, {b}, {what}, {x:#04x}, {y:#010x} }}' for a, b, what, x, y in p['texture'])} }};")
        print()
    print("static const struct orb3d_code orb3d_code[ORB3D_PROGRAMS] = {")
    for name, p in programs.items():
        parts = [f"orb3d_{name}_{part}, {len(p[part])}" if p[part] else "NULL, 0" for part in ("word", "number", "value", "here", "texture")]
        print(f"    [ORB3D_{name.upper()}] = {{ {', '.join(parts)} }},")
    print("};\n#undef V\n#endif")


main()
