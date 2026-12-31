#!/usr/bin/env python3
"""The processor of a Raspberry Pi 3 (Cortex-A53) has a fault, erratum 843419 of Arm: when an ADRP instruction is one of the last two in a
page of memory, and certain loads or stores follow, the second of them may use a wrong address. Linkers avoid that when they are told to.
Our card has the kernel and the packages that OpenWrt makes for the Raspberry Pi 4, whose processor does not need it.

  a53.py PROGRAM ...               mends programs and libraries, in place
  a53.py --kernel ELF IMAGE        mends IMAGE; ELF is the same kernel, with a table that says where its code is
  a53.py --look PROGRAM ...        only says where the fault would show; ends with 1 if it does
  a53.py --drivers FILE.ko ...     the same for kernel modules, whose code the kernel puts at the beginning of a page

Mending: ADRP becomes ADR, which does the same for addresses that are near. If they are not, ADRP changes places with the instruction after
it: only if the two have nothing to do with each other, and nothing anywhere points between them. Everything else is an error."""
import array, struct, sys

ALL = 0xFFFFFFFF


def bits(i, high, low): return i >> low & (1 << high - low + 1) - 1


def memory(i):
    """For a load or store: (the registers that a load writes, the registers that it reads, is it a pair, does it write back). Else None"""
    if (i & 0x0A000000) != 0x08000000: return None
    t, n, load = i & 31, bits(i, 9, 5), bool(bits(i, 22, 22))
    simd = bool(bits(i, 26, 26))
    if (i & 0x3F000000) == 0x08000000:                          # one after the other: LDXR, STLR ...
        pair = bool(bits(i, 21, 21))
        return ({t, bits(i, 14, 10)} if load else {bits(i, 20, 16)}), {n, t}, pair, False
    if (i & 0x3A000000) == 0x28000000:                          # LDP, STP
        t2, back = bits(i, 14, 10), bool(bits(i, 23, 23))
        return (({t, t2} if load and not simd else set()) | ({n} if back else set())), {n} | (set() if load or simd else {t, t2}), True, back
    if (i & 0x3B000000) == 0x18000000: return set() if simd else {t}, set(), False, False                        # LDR from a place near the code
    if (i & 0x3B000000) in (0x38000000, 0x39000000):
        load = bits(i, 23, 22) != 0 if not simd else bool(bits(i, 22, 22))
        other = (i & 0x3B200C00) == 0x38200800                 # register + register
        back = (i & 0x3B200400) == 0x38000400
        if (i & 0x3B200000) == 0x38200000 and not other: return None                     # atomic: the linkers do not count these either
        reads = {n} | ({bits(i, 20, 16)} if other else set()) | (set() if load or simd else {t})
        return (({t} if load and not simd else set()) | ({n} if back else set())), reads, False, back
    if (i & 0xBE000000) == 0x0C000000: return ({n} if bits(i, 23, 23) else set()), {n}, False, bool(bits(i, 23, 23))     # LD1 ... ST4
    return None


def shows(words):
    """Does the fault show in these 4 instructions, of which the first is one of the last two in its page?"""
    a, b, c, d = words
    second = memory(b)
    if (a & 0x9F000000) != 0x90000000 or not second or second[2] or a & 31 in second[0]: return False
    uses = lambda i: (i & 0x3B000000) == 0x39000000 and bits(i, 9, 5) == a & 31
    return uses(c) or ((c & 0x1C000000) != 0x14000000 and uses(d))                       # not over a branch


def elf(data):
    """What this file has: is it a module, [(address or None, place in the file, size)] of its code"""
    if data[:4] != b"\x7fELF" or data[4] != 2 or struct.unpack_from("<H", data, 18)[0] != 183: return None
    kind, = struct.unpack_from("<H", data, 16)
    programs, sections = struct.unpack_from("<QQ", data, 32)
    count, = struct.unpack_from("<H", data, 56)
    if kind != 1:
        parts = [struct.unpack_from("<IIQQQQ", data, programs + n * 56) for n in range(count)]
        return False, [(address, at, size & ~3) for t, flags, at, address, _, size in parts if t == 1 and flags & 1]
    count, = struct.unpack_from("<H", data, 60)
    parts = [struct.unpack_from("<IIQQQQ", data, sections + n * 64) for n in range(count)]
    return True, [(None, at, size & ~3) for _, t, flags, _, at, size in parts if t == 1 and flags & 4]


def driver(data):
    """[(what, place in memory, place in the file, size)]: the code of a module as Linux 6.12 lays it out, module_frob_arch_sections() for arm64"""
    sections, = struct.unpack_from("<Q", data, 40)
    count, names = struct.unpack_from("<HH", data, 60)
    parts = [struct.unpack_from("<IIQQQQIIQQ", data, sections + n * 64) for n in range(count)]
    letters = parts[names][4]
    name = lambda part: data[letters + part[0]:data.index(b"\0", letters + part[0])].decode()
    stays = lambda part: part[2] & 6 == 6 and not name(part).startswith(".init")
    symbols = next(part[4] for part in parts if part[1] == 2)
    long_jumps = 0                                             # to other modules and the kernel: each gets 12 bytes in ".plt"
    for _, kind, _, _, at, size, _, of, _, _ in parts:
        if kind != 4 or not stays(parts[of]): continue
        calls = {(info >> 32, more) for _, info, more in struct.iter_unpack("<QQq", data[at:at + size]) if info & ALL in (282, 283)}
        long_jumps += sum(struct.unpack_from("<H", data, symbols + symbol * 24 + 6)[0] != of for symbol, _ in calls)
    where, code = 0, []
    for part in parts:
        if not stays(part): continue
        size, even = ((long_jumps + 1) * 12, 64) if name(part) == ".plt" else (part[5], part[8] or 1)
        where = where + even - 1 & -even
        if part[1] == 1 and name(part) != ".plt": code.append((name(part), where, part[4], size & ~3))
        where += size
    return code


def places(data, code):
    for address, at, size in code:
        words = struct.unpack_from(f"<{size // 4}I", data, at)
        for last in 0xFF8, 0xFFC:
            for n in range((last - address) % 4096 // 4, len(words) - 3, 1024):
                if shows(words[n:n + 4]): yield address + n * 4, at + n * 4


def pointed_at(data, code, to):
    """Does a branch, or anything that could be a pointer or a distance, lead to this address?"""
    for address, at, size in code:
        for n, i in enumerate(array.array("I", bytes(data[at:at + size]))):
            if (i & 0x7C000000) == 0x14000000: far = (bits(i, 25, 0) ^ 1 << 25) - (1 << 25)
            elif (i & 0xFF000010) == 0x54000000 or (i & 0x7E000000) == 0x34000000: far = (bits(i, 23, 5) ^ 1 << 18) - (1 << 18)
            elif (i & 0x7E000000) == 0x36000000: far = (bits(i, 18, 5) ^ 1 << 13) - (1 << 13)
            else: continue
            if address + (n + far) * 4 == to: return "a branch"
    base = code[0][0] - code[0][1]                             # of the whole file
    whole = bytes(data[:len(data) & ~7])
    if struct.pack("<Q", to) in whole: return "a pointer"
    goal = to - base & ALL
    if any((n * 4 + i & ALL) == goal for n, i in enumerate(array.array("I", whole))): return "a distance"
    return None


def mend(data, code, name):
    done = []
    for address, at in list(places(data, code)):
        a, b = struct.unpack_from("<II", data, at)
        target = (address & ~0xFFF) + ((((bits(a, 23, 5) << 2 | bits(a, 30, 29)) ^ 1 << 20) - (1 << 20)) << 12)
        near = target - address
        if -(1 << 20) <= near < 1 << 20:
            struct.pack_into("<I", data, at, 0x10000000 | a & 31 | (near & 3) << 29 | (near >> 2 & 0x7FFFF) << 5)
            done.append(f"{address:#x}: ADR")
            continue
        writes, reads, _, _ = memory(b)
        if a & 31 in reads | writes: raise SystemExit(f"{name}: {address:#x}: the two instructions need each other")
        by = pointed_at(data, code, address + 4)
        if by: raise SystemExit(f"{name}: {address:#x}: {by} leads between the two instructions")
        pages = (target >> 12) - (address + 4 >> 12)
        struct.pack_into("<II", data, at, b, 0x90000000 | a & 31 | (pages & 3) << 29 | (pages >> 2 & 0x7FFFF) << 5)
        done.append(f"{address:#x}: exchanged")
    left = list(places(data, code))
    if left: raise SystemExit(f"{name}: still {len(left)} places")
    return done


def main(how, *files):
    if how == "--kernel":
        table, image = open(files[0], "rb").read(), bytearray(open(files[1], "rb").read())
        base = min(address for address, _, _ in elf(table)[1]) & ~0xFFFF                 # of the image, where its first byte goes
        code = []
        for address, at, size in elf(table)[1]:                # the same instructions in both, or the table is that of another kernel
            sections, = struct.unpack_from("<Q", table, 40)
            count, = struct.unpack_from("<H", table, 60)
            for n in range(count):
                _, t, flags, start, where, long = struct.unpack_from("<IIQQQQ", table, sections + n * 64)
                if t == 1 and flags & 4 and address <= start < address + size: code.append((start, start - base, long & ~3))
        for start, at, long in code:
            if image[at:at + 64] != table[at - code[0][1] + elf_place(table, code[0][0]):][:64]: raise SystemExit("this table is not of this kernel")
        done = mend(image, code, files[1])
        open(files[1], "r+b").write(image)
        print(f"{files[1]}: {', '.join(done) or 'nothing to mend'}")
        return 0
    found = 0
    for name in (how, *files) if not how.startswith("--") else files:
        data = bytearray(open(name, "rb").read())
        known = elf(data)
        if not known: continue
        module, code = known
        if module != (how == "--drivers"): continue
        if module or how == "--look":
            hits = [f"{address:#x}" for address, _ in places(data, [part[1:] for part in driver(data)] if module else code)]
            if hits: print(f"{name}: {' '.join(hits)}")
            found += len(hits)
        else:
            done = mend(data, code, name)
            if done:
                open(name, "r+b").write(data)
                print(f"{name}: {', '.join(done)}")
    return found > 0


def elf_place(data, address):                                  # where in the file this address is
    return next(at + address - start for start, at, size in elf(data)[1] if start <= address < start + size)


if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
