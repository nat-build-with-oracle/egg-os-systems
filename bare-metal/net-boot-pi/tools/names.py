#!/usr/bin/env python3
"""Two classes or functions of one name in different files: the linker says nothing, keeps one, and the other file runs the wrong code. This finds them, in what was compiled.

  names.py FOLDER WORK    where a build has left its *.o and kernel8*.map, which names the parts of Circle that went in; and what was /work for that build

What may stand in several files (inline functions, classes with their tables) has to be the same in all of them, byte for byte, with the names that it calls. If it is not, the
compiler may still have made two things of one function: then all of them were written at the same line of the same file, which gets told and is no mistake. And what we name must
not be there in Circle's libraries as well: the linker would take ours for Circle, too. It runs in the tool box. Ends with 1 if it finds something"""
import glob, os, pathlib, re, struct, subprocess, sys, tempfile

WEAK, GLOBAL = 2, 1


class Object:
    def __init__(self, name, d):
        self.name, self.bytes = name, d
        at, = struct.unpack_from("<Q", d, 40); size, count, names = struct.unpack_from("<HHH", d, 58)
        head = [struct.unpack_from("<IIQQQQIIQQ", d, at + i * size) for i in range(count)]
        word = lambda table, o: table[o:table.index(b"\0", o)].decode()
        self.data = [b"" if h[1] == 8 else d[h[4]:h[4] + h[5]] for h in head]            # 8: only zeros, nothing in the file
        self.head = head; self.section = [word(self.data[names], h[0]) for h in head]
        self.symbols = []; self.moves = {}
        for i, h in enumerate(head):
            if h[1] == 2: self.symbols = [(word(self.data[h[6]], n), info >> 4, info & 15, s, v, z) for n, info, _, s, v, z in struct.iter_unpack("<IBBHQQ", self.data[i])]
        for i, h in enumerate(head):
            if h[1] == 4: self.moves[h[7]] = sorted((o, i & 0xffffffff, i >> 32, a) for o, i, a in struct.iter_unpack("<QQq", self.data[i]))

    def named(self, bind): return [s for s in self.symbols if s[1] == bind and 0 < s[3] < 0xff00 and s[0]]

    def target(self, symbol, add):                       # what a place in the code points to, without numbers that differ from file to file
        name, bind, kind, s, value, _ = self.symbols[symbol]
        if bind or not 0 < s < 0xff00: return name, add
        if self.head[s][2] & 0x20: o = value + add; return "text", self.data[s][o:self.data[s].find(b"\0", o)]
        return re.sub(r"\.\d+$", "", name) or self.section[s], 0

    def content(self, symbol):
        _, _, _, s, value, size = symbol
        return self.head[s][5] if self.head[s][1] == 8 else self.data[s][value:value + size], tuple((o - value, kind, *self.target(which, add)) for o, kind, which, add in self.moves.get(s, []) if value <= o < value + size)


def written(o, symbol):                                  # the file and the line, from what the compiler notes for a debugger. None: it does not say
    with tempfile.NamedTemporaryFile(suffix=".o") as f:
        f.write(o.bytes); f.flush()
        r = subprocess.run([glob.glob("/opt/arm/bin/*-addr2line")[0], "-e", f.name, "-j", o.section[symbol[3]], hex(symbol[4])], capture_output=True, text=True, check=True).stdout.split(" (")[0].strip()
    return None if "?" in r or r.endswith(":0") else os.path.normpath(r)


def archive(path):                                       # its members, with names
    d = path.read_bytes(); at = 8; long = b""
    while at < len(d):
        name, n = d[at:at + 16].decode().rstrip(), int(d[at + 48:at + 58]); body = d[at + 60:at + 60 + n]; at += 60 + n + n % 2
        if name == "//": long = body
        elif name not in ("/", "/SYM64/"): yield (long[int(name[1:]):].split(b"/\n")[0].decode() if name[0] == "/" else name.rstrip("/")), body


def look(folder, work):
    maps = list(folder.glob("kernel8*.map"))               # kernel8-rpi4.map for a Pi 4
    if len(maps) != 1: sys.exit(f"{folder} has {len(maps)} files kernel8*.map, and not one")
    said = maps[0].read_text()
    linked = said.split("Discarded input sections")[0].split("Memory Configuration")[0]
    ours = [Object(name, (folder / name).read_bytes()) for name in re.findall(r"^LOAD ([^/\s]+\.o)$", said, re.M)]
    if not ours: sys.exit(f"{maps[0]} names no files of ours")
    libraries = sorted(set(re.findall(r"^(/work/\S+\.a)\(", linked, re.M)))
    used = set(re.findall(r"^(\S+\.a)\((\S+?)\)", linked, re.M)); theirs = []; rest = []
    for a in libraries:
        for name, body in archive(work / a.removeprefix("/work/")):
            if body[:4] == b"\x7fELF": (theirs if (a, name) in used else rest).append(Object(f"{pathlib.Path(a).name}({name})", body))
    found = []; same = []; first = {}
    for o in ours + theirs:
        for s in o.named(WEAK): first.setdefault(s[0], []).append((o, s))
    for name, all in sorted(first.items()):
        if len({o.content(s) for o, s in all}) == 1: continue
        places = [written(o, s) for o, s in all]
        (same if None not in places and len(set(places)) == 1 else found).append((name, [f"{o.name} from {p or 'an unknown place'}" for (o, _), p in zip(all, places)]))
    mine = {s[0]: o.name for o in ours for s in o.named(GLOBAL)}
    for o in theirs + rest:
        for s in o.named(GLOBAL) + o.named(WEAK):
            if s[0] in mine: found.append((s[0], [mine[s[0]], o.name]))
    return found, same, len(ours), len(theirs), len(first)


if __name__ == "__main__":
    found, same, ours, theirs, weak = look(*map(pathlib.Path, sys.argv[1:3]))
    print(f"{ours} files of ours, {theirs} of the libraries, {weak} names that may stand in several")
    for name, where in same: print(f"  no mistake, one place and several forms: {name}: {where[0].split(' from ')[1]}")
    for name, where in found: print(f"  TWO OF ONE NAME: {name}: {', '.join(where)}")
    sys.exit(bool(found))
