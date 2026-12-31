#!/usr/bin/env python3
"""In the tool box, after run.py: random programs, the same ones for each engine. Do they answer what Wasmtime answers? For an engine that translates, this looks for
wrong translations, which no official test may know.

  dice.py [WAY ...]      ways to run from run.py; none: all. Results: /work/out/compare/dice.md

Each module has five functions of a given shape, a memory of up to 1 MB and three globals. Each function is called twice, each time in a new module with its memory full of
numbers; afterwards the result, the memory and the globals have to be the same. Every function counts down a store of fuel and ends when it is empty, so each program has an
end. The last set does not come from wasm-tools, but from regions() below."""
import collections, concurrent.futures, itertools, json, os, random, re, select, struct, subprocess, sys
sys.dont_write_bytecode = True; sys.path.insert(0, "/lab/compare"); import run
from run import JOBS, LAB, OUT, WORK, sh

AT = WORK / "dice"; PACKS, REFERENCE = 32, "wasmtime-native"
SHAPE = """(module (func (export "a") (param i32 i64 f32 f64) (result i32) i32.const 0) (func (export "b") (param i32 i32 i32) (result i64) i64.const 0)
  (func (export "c") (param f64 f32) (result f64) f64.const 0) (func (export "d") (param i64) (result f32) f32.const 0) (func (export "e")) (memory (export "memory") 1 16)
  (global (export "g") (mut i32) (i32.const 0)) (global (export "h") (mut i64) (i64.const 0)) (global (export "k") (mut f64) (f64.const 0)))"""
OFF = ("gc exceptions threads memory64 relaxed-simd custom-descriptors compact-imports wide-arithmetic custom-page-sizes shared-everything-threads multibyte-array-access "
       "acquire-release-atomics").split()
ONE = "bulk-memory reference-types tail-call extended-const simd".split()
SETS = {                                                       # name: how many in each pack, what else is off (None: regions()), how many tables, code after a jump
    "1.0, as compilers write it": (250, ONE, 1, False),        # with several results, the extension of signs and conversions that saturate. Nothing stands after a jump
    "1.0, everything that is allowed": (25, ONE, 1, True),
    "2.0, as compilers write it": (60, "tail-call extended-const simd".split(), 3, False),
    "2.0 with vectors, as compilers write it": (60, "tail-call extended-const".split(), 3, False),
    "exceptions": (60, None, 0, False)}
KIND = {                                                       # what a trap is called, and which ones not every engine tells apart
    "stack": "stack", "unreachable": "unreachable", "exception": "exception", "memory|data segment|data access|offset is negative": "memory", "table|undefined element": "table", "by zero": "zero", "overflow|conversion|for the type|represent nan": "number",
    "uninitiali|null|signature|call type|type mismatch": "call"}


def alive(module):
    """The same without the code that nothing can reach: from a jump to the end of its block"""
    out, depth, skip = [], 0, None
    for line in subprocess.run(["wasm-tools", "print", "-"], input=module, capture_output=True, check=True).stdout.decode().splitlines():
        word = line.split(None, 1)[0] if line.strip() else ""
        if line.startswith("  ") and not line.startswith("   "): depth, skip = 0, None                       # a new part of the module, or the end of a function
        elif word in ("block", "loop", "if"): depth += 1
        elif word == "end": depth -= 1; skip = None if skip is not None and depth < skip else skip
        elif word == "else" and skip == depth: skip = None
        if skip is None: out.append(line)
        if skip is None and word in ("br", "br_table", "return", "unreachable"): skip = depth
    return subprocess.run(["wasm-tools", "parse", "-"], input="\n".join(out).encode(), capture_output=True, check=True).stdout


def regions(number):
    """Try regions in each other, with throws, branches, loops and calls in them. Which handler runs? Each way through leaves another number in the global h"""
    r = random.Random(number); many = r.randrange(2, 5); names = (f"$l{i}" for i in itertools.count())
    when = lambda: f"(call $dice (i32.const {r.randrange(2, 6)}))"; note = lambda n: f"(call $note (i32.const {r.randrange(n, 2 * n)}))"
    some = lambda f, outer, deep, n: "\n".join(one(f, outer, deep) for _ in range(n))

    def one(f, outer, deep):
        k = r.random()
        if deep <= 0 or k < .22: return note(500)
        if k < .27: return f"(if {when()} (then (throw ${r.choice('ab')})))"
        if k < .32: return f"(if {when()} (then (throw $n (i32.const {r.randrange(100)}))))"
        if k < .44 and outer: return f"(if {when()} (then (br {r.choice(outer)})))"
        if k < .47: return f"(if {when()} (then (return)))"
        if k < .57 and f + 1 < many: return f"(call $f{r.randrange(f + 1, many)})" if r.random() < .8 else f"(if {when()} (then (return_call $f{r.randrange(f + 1, many)})))"
        if k < .65: end, again = next(names), next(names); return f"""(local.set $i{deep} (i32.const {r.randrange(1, 4)})) (block {end} (loop {again}
            {some(f, outer + [end], deep - 1, r.randrange(1, 4))} (br_if {again} (i32.gt_s (local.tee $i{deep} (i32.sub (local.get $i{deep}) (i32.const 1))) (i32.const 0)))))"""
        handler, after = next(names), next(names); kind = r.random(); within = outer + [after]; body = some(f, within, deep - 1, r.randrange(1, 4)); then = some(f, within, deep - 2, r.randrange(0, 2))
        region = lambda what: f"(try_table ({what} {handler}) {body}) (br {after})"
        if kind < .4: return f"(block {after} (block {handler} {region('catch_all')}) {note(1000)} {then})"
        if kind < .6: return f"(block {after} (block {handler} {region('catch $' + r.choice('ab'))}) {note(1000)} {then})"
        if kind < .8: return f"(block {after} (call $note (block {handler} (result i32) {region('catch $n')})) {then})"
        return f"(block {after} (local.set $e (block {handler} (result exnref) {region('catch_all_ref')})) {note(1000)} (if {when()} (then (throw_ref (local.get $e)))))"
    functions = "\n".join(f"(func $f{f} (local $e exnref) {' '.join(f'(local $i{d} i32)' for d in range(7))} {some(f, [], 6, r.randrange(2, 6))})" for f in range(many))
    return subprocess.run(["wasm-tools", "parse", "-"], check=True, capture_output=True, input=f"""(module (memory (export "memory") 1) (tag $a) (tag $b) (tag $n (param i32))
        (global $g (export "g") (mut i32) (i32.const 0)) (global $h (export "h") (mut i64) (i64.const 1)) (global (export "k") (mut f64) (f64.const 0))
        (func $note (param i32) (global.set $h (i64.add (i64.mul (global.get $h) (i64.const 1000003)) (i64.extend_i32_s (local.get 0)))))
        (func $dice (param i32) (result i32) (global.set $g (i32.add (i32.mul (global.get $g) (i32.const 1103515245)) (i32.const 12345))) (call $note (i32.const 7))
          (i32.eqz (i32.rem_u (i32.shr_u (global.get $g) (i32.const 16)) (local.get 0))))
        (func $all (local i32) (local.set 0 (i32.const 20)) (loop $again (block $h (try_table (catch_all $h) (call $f0) (call $note (i32.const 5))))
          (br_if $again (local.tee 0 (i32.sub (local.get 0) (i32.const 1))))))
        {functions}
        (func (export "a") (param i32 i64 f32 f64) (result i32) (global.set $g (local.get 0)) (call $f0) (i32.const 1))
        (func (export "b") (param i32 i32 i32) (result i64) (global.set $g (local.get 1)) (call $all) (global.get $h))
        (func (export "c") (param f64 f32) (result f64) (global.set $g (i32.reinterpret_f32 (local.get 1))) (call $f1) (f64.const 2))
        (func (export "d") (param i64) (result f32) (global.set $g (i32.wrap_i64 (local.get 0))) (call $all) (f32.const 3))
        (func (export "e") (global.set $g (i32.const {r.randrange(1 << 31)})) (call $all)))""".encode()).stdout


def module(job):
    number, off, tables, dead = job; dice = random.Random(number)
    if off is None: return regions(number)
    r = subprocess.run(["wasm-tools", "smith", "--ensure-termination", "--fuel", str(dice.choice((300, 900, 5000))), "--exports", str(AT / "shape.wasm"), "--canonicalize-nans", "true",
        "--disallow-traps", "true" if dice.random() < .6 else "false", "--allow-start-export", "true" if dice.random() < .1 else "false", *(x for f in OFF + off for x in (f"--{f}-enabled", "false")),
        "--max-imports", "0", "--max-memories", "0", "--max-memory32-bytes", "1048576", "--memory-max-size-required", "true", "--max-tables", str(tables), "--table-max-size-required", "true",      # the memory of SHAPE comes on top
        "--max-table-elements", "1000", "--max-instructions", str(dice.choice((100, 400, 1500))), "--max-funcs", "14"], input=dice.randbytes(dice.randrange(1000, 20000)), capture_output=True)
    if r.returncode == 2: sys.exit(r.stderr.decode()[-600:])
    return None if r.returncode else r.stdout if dead else alive(r.stdout)


def listen(elf, pack, start, patience=float(os.environ.get("PATIENCE", 4))):
    """What it says. If it is silent for so many seconds, it hangs"""
    p = subprocess.Popen(run.machine(elf, "broken", pack, start), stdout=subprocess.PIPE, stderr=subprocess.STDOUT); said = b""
    with p:
        while select.select([p.stdout], [], [], patience)[0]:
            if not (more := os.read(p.stdout.fileno(), 1 << 16)): return said.decode(errors="replace"), "CRASH"
            said += more
        p.kill()
    return said.decode(errors="replace"), "HANGS"


def answers(elf, pack):
    """What each module of the file has answered. After a crash it goes on with the next one"""
    count, got, start = struct.unpack("<I", pack.read_bytes()[:4])[0], {}, 0
    while start < count:
        said, end = listen(elf, pack, start); parts = re.split(r"^AT (\d+)\n", said, flags=re.M)
        for i in range(1, len(parts) - 1, 2): got[int(parts[i])] = [plain(l) for l in parts[i + 1].splitlines() if re.match(r"refused|[a-e] (trap|ok) |memory |globals ", l)]
        if re.search(r"^RESULT ", said, re.M): break
        start = int(parts[-2]) if len(parts) > 2 else start; why = re.search(r"^CRASH: (.*)", said, re.M); got[start] = got.get(start, []) + [f"{end} {why[1] if why else ''}"]; start += 1
    return [got.get(i, ["nothing"]) for i in range(count)]


def plain(line):
    """Each engine says it in its own words"""
    m = re.match(r"(refused|[a-e] trap) (.*)", line)
    return line if not m else m[1] + " " + next((k for p, k in KIND.items() if re.search(p, m[2], re.I)), m[2][:120])


def calls(a, b):
    """What two engines said, side by side, call by call: three lines each. How deep calls may go is not laid down, and each engine has another limit. So a call in which one of the
    two had a full stack does not count"""
    three = lambda lines: [lines[k:k + 3] for k in range(0, len(lines), 3)]
    return [(x, y) for x, y in itertools.zip_longest(three(a), three(b), fillvalue=[]) if not any(l.endswith(" stack") for l in x + y)]


def same(a, b, names=True):
    """Two that refuse a module may have different reasons. names: a trap has to be the same one, too. Two things can go wrong at one place, and an engine that says the other one
    first has no wrong value yet"""
    bare = lambda lines: [l if names else re.sub(" trap .*", " trap", l) for l in lines]
    return a[0].startswith("refused") and b[0].startswith("refused") or all(bare(x) == bare(y) for x, y in calls(a, b))


def main(ways):
    (AT / "broken").mkdir(parents=True, exist_ok=True); (AT / "shape.wat").write_text(SHAPE); sh(f"wasm-tools parse {AT}/shape.wat -o {AT}/shape.wasm")
    sh(f"{run.ARM}gcc {run.FLAGS} -O2 -std=gnu11 -Wall -Wextra -I{LAB} -c {LAB}/dice.c -o {AT}/dice.o")
    engine = {way: r["engine"] for way, r in json.loads((OUT / "results.json").read_text())["engines"].items()}; ways = [w for w in ways or sorted(engine) if w != REFERENCE]; out = []
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        packs = {}
        for s, (name, (each, off, tables, dead)) in enumerate(SETS.items()):
            made = [m for m in pool.map(module, [(10_000_019 * (s + 1) + k, off, tables, dead) for k in range(PACKS * each)]) if m]
            for i in range(PACKS):
                p = made[i::PACKS]; f = AT / f"broken/{s}-{i}.bin"; f.write_bytes(struct.pack("<I", len(p)) + b"".join(struct.pack("<I", len(m)) + m for m in p)); packs[name, i] = f
            print(f"{name}: {len(made)} modules, {sum(map(len, made)) // len(made)} bytes on average", flush=True)
        at = WORK / "engines/wasmtime"; store = at / f"store/{REFERENCE}-stop"; there = set(store.iterdir())
        print(sh([str(at / "target/tool/tool/tool"), "store", REFERENCE, "--", *map(str, packs.values())], cwd=at).stdout[-300:], flush=True)

        def program(way):
            e = engine[way]; own = LAB / "engines" / e / "virt.ld"
            run.link(AT / f"{way}.elf", "-Wl,--wrap=engine_open -Wl,--wrap=engine_call -Wl,--wrap=engine_limits", *(WORK / f"{f}.o" for f in ("host", "start", "spec")), AT / "dice.o", WORK / "engines" / e / f"{way}.a",
                     script=own if own.exists() else LAB / "virt.ld")
            return way, AT / f"{way}.elf"
        elfs = dict(pool.map(program, [REFERENCE, *ways])); jobs = {(way, key): pool.submit(answers, elf, f) for way, elf in elfs.items() for key, f in packs.items()}
        said = lambda way, name: [a for i in range(PACKS) for a in jobs[way, (name, i)].result()]
        for name in SETS:
            right = said(REFERENCE, name); nobody = {i for i, a in enumerate(right) if a[0].startswith("refused")}; place = [f"{list(SETS).index(name)}-{i}.bin number {k}" for i in range(PACKS) for k in range(len(jobs[REFERENCE, (name, i)].result()))]; ended = collections.Counter(l.split(" ", 2)[1] for a in right for l in a if re.match("[a-e] ", l))
            out.append(f"\n**{name}**: {len(right) - len(nobody)} modules ran, {len(nobody)} more do not even open; with Wasmtime {ended['ok']} calls came back and {ended['trap']} ended with a trap\n\n| | takes | answers the same | the same but for the name of a trap | another value | crashes or hangs |\n|---|---|---|---|---|---|")
            for way in ways:
                got = said(way, name); no = [i for i, a in enumerate(got) if a[0].startswith("refused") and i not in nobody]; crashed = [i for i, a in enumerate(got) if a[-1].startswith(("CRASH", "HANGS", "nothing"))]
                other = [i for i, a in enumerate(got) if not same(a, right[i]) and i not in set(no) | set(crashed)]; takes = len(got) - len(nobody) - len(no)
                other.sort(key=lambda i: same(got[i], right[i], False)); wrong = [i for i in other if not same(got[i], right[i], False)]                                 # the wrong ones first
                out.append(f"| {way} | {takes} | {takes - len(other) - len(crashed)} | {len(other) - len(wrong)} | {len(wrong)} | {len(crashed)} |")
                why = collections.Counter(got[i][0][:100] for i in no).most_common(3)
                full = sum(max(len(got[i]), len(right[i])) // 3 - len(calls(got[i], right[i])) for i in range(len(got)) if i not in nobody | set(no) | set(crashed)); print(f"{name}, {way}: refuses {len(no)} {why}; {full} calls do not count, for a full stack")
                for i in crashed[:3] + other[:5]:
                    a, b = next(((a, b) for a, b in calls(got[i], right[i]) if a != b), (got[i][-1:], right[i][-1:])); print(f"  {way} {place[i]}: {', '.join(a)[:260]} | right: {', '.join(b)[:260]}", flush=True)
        for f in set(store.iterdir()) - there: f.unlink()
    (OUT / "dice.md").write_text("\n".join(out).strip() + "\n"); print("\n".join(out))


if __name__ == "__main__": main(sys.argv[1:])
