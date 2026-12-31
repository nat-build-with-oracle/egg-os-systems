#!/usr/bin/env python3
"""a53.py KERNEL.elf: the processor of a Raspberry Pi 3 (Cortex-A53) can get two patterns of instructions wrong, and no emulator shows that. So this looks
for them in the finished program, by the rules of GNU ld. src/pi/Makefile tells compiler and linker to avoid them. It ends with 1 if one is there.

  835769   a load or store, and right after it a 64-bit multiplication that adds or subtracts and does not need what was loaded
  843419   ADRP as one of the last two instructions of a 4 KB page, then a load or store, then one that uses that address, at once or one later
"""
import struct, sys


def memory(i):
    """For a load or store: (is it a load, does it move two registers, the general registers that it moves). Else None"""
    if (i & 0x0A000000) != 0x08000000: return None
    simd, opc, first, second = i >> 26 & 1, i >> 22 & 3, i & 31, i >> 10 & 31
    if (i & 0x3F000000) == 0x08000000: load, two = opc & 1, i >> 21 & 1                      # LDXR, STLR ...
    elif (i & 0x3A000000) == 0x28000000: load, two = opc & 1, 1                              # LDP, STP
    elif (i & 0x3B000000) == 0x18000000: load, two = 1, 0                                    # from a place near the code
    elif (i & 0x3A000000) == 0x38000000: load, two = opc & 1 if simd else opc > 0, 0         # LDR, STR, PRFM ...
    elif (i & 0xBE000000) == 0x0C000000: load, two = opc & 1, 0                              # LD1 ... ST4
    else: return None
    return load, two, set() if simd else {first, second} if two else {first}


def multiplies(before, i):
    if (i & 0xFF000000) != 0x9B000000 or i >> 21 & 7 not in (0, 1, 5) or i >> 10 & 31 == 31: return False
    m = memory(before)
    return m is not None and not (m[0] and m[2] & {i >> 5 & 31, i >> 16 & 31, i >> 10 & 31})


def loses_address(adrp, between, *then):
    m = memory(between)
    return m is not None and not (m[0] and m[1]) and any((i & 0x3B000000) == 0x39000000 and i >> 5 & 31 == adrp & 31 for i in then)


def places(data):
    sections, = struct.unpack_from("<Q", data, 40)
    for n in range(struct.unpack_from("<H", data, 60)[0]):
        _, kind, flags, address, at, size = struct.unpack_from("<IIQQQQ", data, sections + n * 64)
        if kind != 1 or not flags & 4: continue                                              # only code
        code = struct.unpack_from(f"<{size // 4}I", data, at) + (0, 0, 0)
        for k in range(size // 4):
            here = address + k * 4
            if multiplies(code[k], code[k + 1]): yield 835769, here
            if here & 0xFF8 == 0xFF8 and (code[k] & 0x9F000000) == 0x90000000 and loses_address(*code[k:k + 4]): yield 843419, here


if len(sys.argv) != 2: sys.exit(__doc__)
program = open(sys.argv[1], "rb").read()
if program[:5] != b"\x7fELF\2" or program[18:20] != b"\xb7\0": sys.exit(f"{sys.argv[1]}: no program for a 64-bit Arm")
found = list(places(program))
for fault in 835769, 843419:
    here = [f"{address:#x}" for f, address in found if f == fault]
    if here: print(f"{len(here)} place{'s' * (len(here) > 1)} where a Cortex-A53 can go wrong, Arm's erratum {fault}: {' '.join(here[:8])}{' ...' * (len(here) > 8)}")
sys.exit(bool(found))
