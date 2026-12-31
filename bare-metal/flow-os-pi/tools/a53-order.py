#!/usr/bin/env python3
"""a53-order.py [TRIES [NAME...]]: writes src/core/loops-a53.h, the loops that take the most time in an order for a Cortex-A53 (Raspberry Pi 3).
With names (DOTS BAND HALVES WHOLE DEEP) only these are made again, and the others stay as they are.

That processor takes two instructions a clock, strictly in their order, and at most one of them is a vector of 128 bits. A load of 128 bits is sent off alone
and costs two clocks. A load of 64 bits goes beside a vector instruction: so 128 bits come in two halves, one by way of a normal register ("ins").
Here stands what each loop does, in an order for people. The program looks for a better one: it moves instructions as far as their results allow, and
counts clocks in a model of the processor. The model is only as good as its sources (GCC's cortex-a53.md, and what others have measured), and it knows
nothing of the caches. It only makes an order: whether that is faster the machine finds out itself, src/core/loops.h.
"""
import math, pathlib, random, re, sys

VECTOR = {"add": 3, "smull": 4, "smlal": 4, "smlal2": 4, "sadalp": 4, "fmla": 8, "ins": 3, "shl": 3, "ushr": 3, "sli": 3, "shrn": 3, "shrn2": 3, "uzp1": 3}
KEEPS = {"smlal", "smlal2", "sadalp", "fmla", "ins", "sli", "shrn2"}                         # these also need what is in the register they write to
SOONER = {("smull", "smlal"): 1, ("smull", "smlal2"): 1, ("sadalp", "sadalp"): 2, ("fmla", "fmla"): 4}               # clocks until it can be added to


class Instruction:
    def __init__(self, text):
        self.text = text
        op, _, rest = text.partition(" ")
        memory = re.search(r"\[(?!\w+\]).*\]", re.sub(r"%\[(\w+)\]", lambda m: "%" + m[1].ljust(len(m[1]) + 2, " "), rest))
        inside = rest[memory.start():] if memory else ""
        if memory: rest = rest[:memory.start()]
        name = lambda r: "v" + r[1:] if re.fullmatch(r"[vdq]\d+", r) else r
        find = lambda s: [name(a or b) for a, b in re.findall(r"%\[(\w+)\]|\b([vdq]\d+)", s)]
        names, vector = find(rest), bool(re.match(r"\s*v\d", rest))
        self.op, self.writes, self.reads, self.sum, self.late = op, names[:1], names[1:], None, 2
        self.kind = "vector" if vector else "number"
        if vector:
            self.late = VECTOR[op]
            if op in KEEPS: self.sum = names[0]
        elif op in ("ldr", "str", "prfm"):
            self.kind, self.late, self.reads = "memory", 3, find(inside) + (names if op == "str" else [])
            if op != "ldr": self.writes = []
        elif op == "cmp": self.writes, self.reads, self.late = ["flags"], names, 1
        elif op == "csel": self.reads = names[1:] + ["flags"]
        elif op == "b.ne": self.kind, self.writes, self.reads = "jump", [], ["flags"]
        elif op == "subs": self.writes = names[:1] + ["flags"]
        elif op not in ("add", "and"): raise SystemExit("? " + text)


def clocks(code, rounds=7):
    ready, now, slots, vector, memory, marks = {}, 0, 2, True, True, []
    for _ in range(rounds):
        for i in code:
            at = now
            for r in i.reads: at = max(at, ready[r][0] if r in ready else 0)
            if i.sum in ready:
                late, op, sent = ready[i.sum]
                at = max(at, sent + SOONER[op, i.op] if (op, i.op) in SOONER else late)
            while at > now or not slots or (i.kind == "vector" and not vector) or (i.kind == "memory" and not memory):
                now, slots, vector, memory = max(at, now + 1), 2, True, True
            slots -= 1
            if i.kind == "vector": vector = False
            if i.kind == "memory": memory = False
            for r in i.writes: ready[r] = now + i.late, i.op, now
        marks.append(now)
    return (marks[-1] - marks[2]) / (rounds - 3)


def after(code):                                               # which ones have to stay before each one
    all_before = []
    for n, b in enumerate(code):
        need = set(b.reads) | ({b.sum} if b.sum else set())
        all_before.append({k for k, a in enumerate(code[:n]) if b.kind == "jump" or set(a.writes) & need or set(a.writes) & set(b.writes)
                           or (set(a.reads) | ({a.sum} if a.sum else set())) & set(b.writes)})
    return all_before


def better(code, tries):
    dice, before, n = random.Random(1), after(code), len(code)
    behind = [{k for k in range(n) if i in before[k]} for i in range(n)]
    order = list(range(n)); now = clocks(code); best, best_order = now, order[:]
    for t in range(tries):
        new = order[:]; x = new.pop(dice.randrange(n)); place = {v: i for i, v in enumerate(new)}
        low = max([place[k] + 1 for k in before[x]], default=0); high = min([place[k] for k in behind[x]], default=n - 1)
        old = order.index(x); low, high = max(low, old - 20), min(high, old + 20)
        if low > high: continue
        new.insert(dice.randint(low, high), x)
        c = clocks([code[i] for i in new])
        if c <= now or dice.random() < math.exp((now - c) / (1.5 * (1 - t / tries) + 0.02)): order, now = new, c
        if c < best: best, best_order = c, new[:]
    return best, [code[i] for i in best_order]


def halves():
    c, spare, turn = [], ["half", "y1", "y2", "y3", "next"], [0]
    def load(v, base, at):                                     # 128 bits
        t = spare[turn[0] % len(spare)]; turn[0] += 1
        c.extend([f"ldr d{v}, [%[{base}], {at}]", f"ldr %[{t}], [%[{base}], {at + 8}]", f"ins v{v}.d[1], %[{t}]"])
    def two(xa, xb, ya, yb, sx, sy):
        for t, a, b, s in ((26, xa, xb, sx), (29, ya, yb, sy)):
            c.extend([f"add v{t}.16b, v{a}.16b, v25.16b", f"add v{t + 1}.16b, v{b}.16b, v24.16b", f"smull v{t + 2}.8h, v{t}.8b, v{t + 1}.8b",
                      f"smlal2 v{t + 2}.8h, v{t}.16b, v{t + 1}.16b", f"sadalp v{s}.4s, v{t + 2}.8h"])
    def frame(v, x): c.append(f"add %[y0], %[{x}], %[at]"); load(v, "y0", 0); load(v + 1, "y0", 16)
    frame(20, "x2"); frame(22, "x3")
    c.extend(["add %[at], %[at], 32", "cmp %[at], %[wide]", "csel %[at], xzr, %[at], eq", "prfm pldl1keep, [%[w], 512]", "prfm pldl1keep, [%[w], 576]"])
    for r in range(4):
        two(16, 17, 18, 19, r, 4 + r)
        if r == 3: frame(16, "x0"); frame(18, "x1")
        two(20, 21, 22, 23, 8 + r, 12 + r)
        if r == 3: c.extend(["add %[w], %[w], 128", "csel %[w], %[begin], %[w], eq"])
        load(24, "w", 32 * (r + 1) % 128); load(25, "w", 32 * (r + 1) % 128 + 16)
    return [".balign 16", "1:"], c + ["b.ne 1b"]


def whole():                                                   # here a product needs only halves of registers: nothing has to be put together
    x = [f"ldr d{16 + 2 * f}, [%[x{f}], %[at]]" for f in range(4)] + [f"ldr d{17 + 2 * f}, [%[x{f}], %[half]]" for f in range(4)]
    begin, c, w, n = ["1:", "add %[half], %[at], 8", *x, "ldr d24, [%[w]]", "ldr d25, [%[w], 8]", ".balign 16", "2:"], [], [24, 30], 0
    c.extend(["prfm pldl1keep, [%[w], 512]", "prfm pldl1keep, [%[w], 576]"])
    for h in 0, 1:
        for r in range(4):
            if r == 0:
                c.append("add %[at], %[at], 16")
                if h: c.extend(["cmp %[at], %[wide]", "csel %[at], xzr, %[at], eq"])
                c.append("add %[half], %[at], 8")
            now, soon = w[r % 2], w[(r + 1) % 2]
            to = 32 * (r + 1) + 16 * h if r < 3 else 16 if not h else 0
            if h and r == 3: c.extend(["add %[w], %[w], 128", "csel %[w], %[begin], %[w], eq"])
            c.extend([f"ldr d{soon}, [%[w], {to}]", f"ldr d{soon + 1}, [%[w], {to + 8}]"])
            for f in range(4):
                t = 26 + n % 4; n += 1
                c.extend([f"smull v{t}.8h, v{16 + 2 * f}.8b, v{now}.8b", f"smlal v{t}.8h, v{17 + 2 * f}.8b, v{now + 1}.8b", f"sadalp v{4 * f + r}.4s, v{t}.8h"])
                if r == 3: c.extend([x[f], x[4 + f]])
    return begin, c + ["b.ne 2b"]


def deep():                                                    # sums of 16 bits take eight products each before they go into 32 bits: 2 rows, 4 frames, 64 columns
    c = []
    def frames(col): c.extend(f"ldr d{16 + 2 * f + h}, [%[y{f}], {16 * col + 8 * h}]" for f in range(4) for h in (0, 1))
    def weights(col): c.extend(f"ldr d{24 + 4 * (col % 2) + 2 * r + h}, [%[w], {32 * r + 16 * (col % 2) + 128 * (col // 2) + 8 * h}]" for r in (0, 1) for h in (0, 1))
    c.extend(f"prfm pldl1keep, [%[w], {1024 + 64 * k}]" for k in range(4))
    for col in range(4):
        for r in 0, 1:
            for f in range(4):
                for h in 0, 1: c.append(f"{'smlal' if col or h else 'smull'} v{8 + 4 * r + f}.8h, v{16 + 2 * f + h}.8b, v{24 + 4 * (col % 2) + 2 * r + h}.8b")
                if col == 3: c.append(f"sadalp v{4 * r + f}.4s, v{8 + 4 * r + f}.8h")
        if col == 1: c.extend(["add %[at], %[at], 64", "cmp %[at], %[most]", "csel %[at], xzr, %[at], eq"])
        if col == 2: c.extend(["add %[w], %[w], 256", "csel %[w], %[then], %[w], eq"])
        if col == 3: c.extend(f"add %[y{f}], %[x{f}], %[at]" for f in range(4))
        frames((col + 1) % 4); weights((col + 2) % 4)
    return [".balign 16", "1:"], c + ["b.ne 1b"]


def band():
    c, spare, turn = [], ["t0", "t1", "t2", "t3"], [0]
    c.extend(["add %[at], %[at], 16", "cmp %[at], %[end]", "csel %[at], xzr, %[at], eq", "add %[half], %[at], 8",
              "prfm pldl1keep, [%[w], 512]", "prfm pldl1keep, [%[w], 576]"])
    for k in range(4):
        for f in range(4):
            for h in 0, 1: c.append(f"fmla v{2 * f + h}.4s, v{16 + 2 * k + h}.4s, v{8 + 2 * f + k // 2}.s[{k % 2}]")
            if k % 2: c.append(f"ldr d{8 + 2 * f + k // 2}, [%[x{f}], %[{'half' if k // 2 else 'at'}]]")
        if k == 0: c.extend(["add %[w], %[w], 128", "csel %[w], %[begin], %[w], eq"])
        for h in 0, 1:                                         # this column of the next four
            t = spare[turn[0] % 4]; turn[0] += 1
            at, v = 32 * k + 16 * h, 16 + 2 * k + h
            c.extend([f"ldr d{v}, [%[w], {at}]", f"ldr %[{t}], [%[w], {at + 8}]", f"ins v{v}.d[1], %[{t}]"])
    return [".balign 16", "1:"], c + ["b.ne 1b"]


def dots():                                                    # 16 pixels
    c, spare, turn = ["subs %[pairs], %[pairs], 1"], [f"t{i}" for i in range(6)], [0]
    def load(v, base, at):
        t = spare[turn[0] % len(spare)]; turn[0] += 1
        c.extend([f"ldr d{v}, [%[{base}], {at}]", f"ldr %[{t}], [%[{base}], {at + 8}]", f"ins v{v}.d[1], %[{t}]"])
    for h in range(4):
        a, b, i, j, up, low, red = range(7 * h, 7 * h + 7)
        dot = f"dot{h // 2}"
        if h % 2 == 0: c.extend([f"add %[{dot}], %[dots], %[at]", "add %[at], %[at], 64", "and %[at], %[at], 2047"])
        for v, d, at in ((a, i, 0), (b, j, 16)):
            load(v, "ink", 32 * h + at); load(d, dot, 32 * (h % 2) + at); c.append(f"add v{v}.2d, v{v}.2d, v{d}.2d")
        c.extend([f"shrn v{up}.2s, v{a}.2d, 25", f"shrn2 v{up}.4s, v{b}.2d, 25", f"uzp1 v{low}.4s, v{a}.4s, v{b}.4s",
                  f"ushr v{low}.4s, v{low}.4s, 4", f"sli v{low}.4s, v{up}.4s, 8", f"ushr v{red}.4s, v{up}.4s, 21", f"sli v{low}.4s, v{red}.4s, 16",
                  f"str q{low}, [%[to], {16 * h}]"])
    c.extend(["add %[ink], %[ink], 128", "add %[to], %[to], 64"])
    return [".balign 16", "1:"], c + ["b.ne 1b"]

tries = int(sys.argv[1]) if len(sys.argv) > 1 else 30000
path = pathlib.Path(__file__).resolve().parent.parent / "src/core/loops-a53.h"
out = ["// Made by tools/a53-order.py, which also says what this is: change that, not this"]
there = {t.split("_A53")[0]: "#define " + t.rstrip("\n") for t in path.read_text().split("\n#define ")[1:]} if sys.argv[2:] else {}
for name, what in (("DOTS", dots), ("BAND", band), ("HALVES", halves), ("WHOLE", whole), ("DEEP", deep)):
    if sys.argv[2:] and name not in sys.argv[2:] and name in there:
        out.append(there[name])
        continue
    begin, body = what()
    code = [Instruction(t) for t in body]
    first = clocks(code); best, code = better(code, tries)
    print(f"{name}: {len(code)} instructions, {sum(i.kind == 'vector' for i in code)} of them vectors. In the model {first:.0f} clocks, then {best:.0f}")
    out.append(f"#define {name}_A53                                             /* {best:.0f} clocks in the model */ \\")
    lines = [""]
    for t in begin + [i.text for i in code]:
        if len(lines[-1]) + len(t) > 140: lines.append("")
        lines[-1] += t + "\\n "
    out.append(" \\\n".join(f'    "{l}"' for l in lines))
path.write_text("\n".join(out) + "\n")
