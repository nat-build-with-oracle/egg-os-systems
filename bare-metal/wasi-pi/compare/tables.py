#!/usr/bin/env python3
"""The tables of README.md, from what "compare" and "dice" have measured: tables.py .work/out/compare/results.json .work/out/compare/dice.md"""
import json, math, re, sys

WAYS = {"wasm3": "**wasm3**, interpreter", "warp": "**WARP**, compiles on the Pi", "wasmi": "wasmi, interpreter", "silverfir-jit": "Silverfir-nano, compiles on the Pi", "silverfir-interp": "Silverfir-nano, interpreter",
        "wamr-fast": "WAMR, fast interpreter", "wamr-classic": "WAMR, classic interpreter", "toywasm": "toywasm, interpreter", "wasmtime-native": "Wasmtime, compiled beforehand on another computer"}
PROGRAMS = ("coremark", "fib", "nbody", "frame", "sha", "words")


def table(*rows): return "\n".join(["| " + " | ".join(map(str, rows[0])) + " |", "|" + "---|" * len(rows[0]), *("| " + " | ".join(map(str, r)) + " |" for r in rows[1:])]) + "\n"


def slower(engine, native):                             # instructions for each native one: the mean, the best and the worst
    assert all(engine["programs"][p]["right"] for p in PROGRAMS); a = [engine["programs"][p]["run"] / native[p]["native"]["run"] for p in PROGRAMS]
    return f"{math.exp(sum(map(math.log, a)) / len(a)):.1f} ({min(a):.1f} to {max(a):.1f})"


def tests(engine, group):
    files = engine["tests"][group].values(); good = sum(f.get("good", 0) for f in files); all_ = good + sum(f.get("bad", 0) for f in files); crash = sum("crash" in f for f in files)
    return ("all" if good == all_ else "no" if good < .35 * all_ else f"{good} of {all_}") + (f", {crash} files crash it" if crash else "")      # no: a few want a faulty module refused, and it refuses each one


def dice(text):                                         # {set: {"": modules that ran, way: (takes, right, another trap, wrong, crashes)}}
    out = {}
    for l in text.splitlines():
        if m := re.match(r"\*\*(.*?)\*\*: (\d+) modules ran", l): now = out[m[1]] = {"": int(m[2])}
        elif m := re.match(r"\| ([\w-]+)((?: \| \d+){5}) \|", l): now[m[1]] = tuple(int(x) for x in m[2].split(" | ")[1:])
    return out


def answers(of, way):
    if way not in of: return "-"
    takes, right, trap, wrong, crash = of[way]; refused = of[""] - takes
    return "all right" if right == of[""] else ", ".join(f"{n} {what}" for n, what in ((right, "right"), (trap, "another trap"), (wrong, "wrong"), (crash, "crash or hang"), (refused, "refused")) if n)


def main(results, said):
    r = json.load(open(results)); native, of = r["programs"], {w: r["engines"][w] for w in WAYS}; sets = dice(open(said).read()); rows = []
    for w, e in of.items():
        cpp, size = e["programs"]["hello-cpp"], e["size"]
        rows.append((WAYS[w], slower(e, native), f"{cpp['open'] / 1e6:.0f} M", f"{sum(size[k] for k in ('code', 'data', 'bss')) / 1024:.0f} KB", f"{(cpp['peak'] - cpp['linear']) / 1024:.0f} KB"))
    print(table(("", "Slower than native code", "To load `hello-cpp`", "Its code", "Memory for itself"), *rows))
    name = lambda w: WAYS[w] if w.startswith(("silverfir", "wamr")) else WAYS[w].split(",")[0]
    print(table(("", "Tests of 2.0", "Vectors", "Tail calls", "Exceptions", "Broken files: crashes"), *((name(w), *(tests(e, g) for g in ("2.0", "2.0 vectors", "3.0 tail calls", "3.0 exceptions")), e["broken"]["crashes"]) for w, e in of.items())))
    ways = {"wasm3": name("wasm3"), "wasm3-unpatched": "the same without our patches", **{w: name(w) for w in WAYS if w not in ("wasm3", "wasmtime-native")}}
    print(table(("", *sets), ("programs that ran", *(s[""] for s in sets.values())), *((n, *(answers(s, w) for s in sets.values())) for w, n in ways.items())))


if __name__ == "__main__": main(*sys.argv[1:])
