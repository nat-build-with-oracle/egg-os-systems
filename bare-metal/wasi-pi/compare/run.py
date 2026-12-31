#!/usr/bin/env python3
"""In the tool box: builds the engines for a processor without an operating system, runs the same programs and the official tests on each, and writes tables.

  run.py ENGINE ...      folders in compare/engines. Results: /work/out/compare/results.json and results.md

An engine's folder has a script "build". It gets CC, CXX, AR, FLAGS and SOURCES, starts in an empty folder of its own, and leaves one NAME.a for each way to run
the engine: engine.h for host.c and spec.c, and the engine itself. If there is a script "prepare", it turns each module into what this way of running reads."""
import concurrent.futures, hashlib, json, os, pathlib, random, re, shutil, struct, subprocess, sys, time

LAB, WORK = pathlib.Path("/lab/compare"), pathlib.Path("/work/compare"); OUT = pathlib.Path("/work/out/compare"); SOURCES = pathlib.Path("/work/sources")
sys.dont_write_bytecode = True; sys.path.insert(0, str(LAB)); import spec
ARM = "aarch64-none-elf-"
FLAGS = "-mcpu=cortex-a53 -mfix-cortex-a53-835769 -ffunction-sections -fdata-sections"
WRAP = " ".join(f"-Wl,--wrap={f}" for f in ("malloc", "calloc", "realloc", "free", "memalign", "aligned_alloc", "posix_memalign"))
COREMARK = " ".join(str(SOURCES / "coremark" / f"core_{f}.c") for f in ("list_join", "main", "matrix", "state", "util")) + f" {LAB}/programs/coremark/core_portme.c"
PROGRAMS = {                                                   # its files and flags; the same for WebAssembly, for the Pi's processor and for this computer
    "coremark": f"{COREMARK} -I{SOURCES}/coremark -I{LAB}/programs/coremark -DITERATIONS=30 -DPERFORMANCE_RUN=1 -w",
    "fib": f"{LAB}/programs/fib.c", "nbody": f"{LAB}/programs/nbody.c -lm", "frame": f"{LAB}/programs/frame.c",
    "sha": f"{LAB}/programs/sha.c /net/src/sha256.c -I/net/src", "words": f"{LAB}/programs/words.c"}
OTHERS = ["hello-rust", "hello-cpp"]                           # ordinary ones, for whether they run and how long they take to load
BOUNDS = {"endless": (30_000_000, 0), "deep": (0, 0), "hungry": (0, 16 << 20)}               # work and memory that each may have
METERED = ["coremark", "frame", "words"]                       # once more with a limit that is never reached: what it costs to be able to stop a program
PACKS, EACH = 8, 400                                           # broken modules
GROUPS = {"2.0": ("spec2", ["*.wast"]), "2.0 vectors": ("spec2", ["simd/*.wast"]), "3.0 tail calls": ("spec3", ["return_call.wast", "return_call_indirect.wast"]),
          "3.0 exceptions": ("spec3", ["exceptions/*.wast"]), "3.0 several memories": ("spec3", ["multi-memory/*.wast"]), "3.0 memory of 64 bits": ("spec3", ["memory64/*.wast"]),
          "3.0 relaxed vectors": ("spec3", ["relaxed-simd/*.wast"]), "3.0 garbage collection": ("spec3", ["gc/*.wast"])}
JOBS = int(os.environ.get("JOBS", 8))


def sh(command, cwd=None, env=None, check=True, seconds=1800):
    r = subprocess.run(command, shell=isinstance(command, str), cwd=cwd, env={**os.environ, **(env or {})}, capture_output=True, text=True, errors="replace", timeout=seconds)
    if check and r.returncode: sys.exit(f"failed: {command}\n{(r.stdout + r.stderr)[-6000:]}")
    return r


def machine(elf, *arguments):
    return ["qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a53", "-m", "1024", "-display", "none", "-serial", "none", "-monitor", "none", "-icount", "shift=0,sleep=off",
            "-semihosting-config", "enable=on,target=native," + ",".join(f"arg={a}" for a in ("compare", *map(str, arguments))), "-kernel", str(elf)]


def qemu(elf, *arguments, seconds=600):
    """What the program without an operating system has said, and its RESULT"""
    try: r = subprocess.run(machine(elf, *arguments), capture_output=True, timeout=seconds); said, code = (r.stdout + r.stderr).decode(errors="replace"), r.returncode
    except subprocess.TimeoutExpired as e: said, code = (e.stdout or b"").decode(errors="replace"), "it does not end"
    m = re.search(r"^RESULT (\{.*\})$", said, re.M)
    if m: return said[:m.start()].rstrip("\n"), json.loads(m[1])
    crash = re.search(r"^CRASH.*$", said, re.M)
    return said, {"crash": crash[0] if crash else f"{code}: {said[-200:]}"}


def link(to, *what, script=LAB / "virt.ld"): sh(f"{ARM}gcc {FLAGS} -nostartfiles -T {script} -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,--fix-cortex-a53-843419 {WRAP} -o {to} {' '.join(map(str, what))} -lm -lstdc++ -lc -lgcc")


def size(elf):
    text, data, bss = map(int, sh(f"{ARM}size {elf}").stdout.splitlines()[1].split()[:3]); return {"code": text, "data": data, "bss": bss}


def programs():
    to = WORK / "programs"; to.mkdir(parents=True, exist_ok=True); want = {}
    for name, files in PROGRAMS.items():
        sh(f"/opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -O2 -Wl,--strip-all -o {to}/{name}.wasm {files}")
        sh(f"gcc -O1 -o {to}/{name} {files.replace('-lm', '')} -lm"); want[name] = sh([to / name]).stdout.strip()
        objects = to / f"{name}-pi"; shutil.rmtree(objects, ignore_errors=True); objects.mkdir()
        sh(f"{ARM}gcc {FLAGS} -O2 -Dmain=program_main -c {files.replace('-lm', '')}", cwd=objects)
        link(to / f"{name}.elf", WORK / "host.o", WORK / "start.o", WORK / "spec.o", WORK / "native.o", *objects.glob("*.o"))
    sh(f"rustc -O --target wasm32-wasip1 -C strip=symbols -o {to}/hello-rust.wasm {LAB}/programs/hello.rs"); sh(f"rustc -O -o {to}/hello-rust {LAB}/programs/hello.rs")
    sh(f"/opt/wasi-sdk/bin/clang++ --target=wasm32-wasip1 -O2 -fno-exceptions -Wl,--strip-all -o {to}/hello-cpp.wasm {LAB}/programs/hello.cpp")
    want["hello-rust"] = sh([to / "hello-rust"]).stdout.strip()
    want["hello-cpp"] = "\n".join("c++ " + x for x in ("and 1", "board 1", "egg 2", "light 1", "the 4", "0.3333333333"))
    for name in BOUNDS: sh(f"/opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -O2 -Wl,--strip-all -o {to}/{name}.wasm {LAB}/programs/{name}.c")
    return want


def broken():
    """Files with modules that somebody has damaged: always the same ones"""
    dice = random.Random(26); at = WORK / "broken"; at.mkdir(exist_ok=True); packs = []
    small = [f.read_bytes() for f in sorted(WORK.glob("spec-*-files/2.0/*/*.wasm")) if 60 < f.stat().st_size < 6000]
    large = [(WORK / f"programs/{p}.wasm").read_bytes() for p in ("fib", "frame", "sha", "words")]
    for k in range(PACKS):
        out = [struct.pack("<I", EACH)]
        for _ in range(EACH):
            b = bytearray(dice.choice(small if dice.random() < .7 else large))
            for _ in range(dice.choice((1, 1, 1, 2, 4, 8))):
                i = dice.randrange(8, len(b)) if len(b) > 9 else 0; n = dice.randrange(1, 9)
                match dice.choice((0, 0, 1, 1, 2, 2, 3, 4, 5)):          # most of them leave the lengths as they are
                    case 0: b[i] = dice.randrange(256)
                    case 1: b[i] ^= 1 << dice.randrange(8)
                    case 2: b[i] = dice.choice((0, 0x7f, 0x80, 0xff, 0x40, 0x0b))
                    case 3: del b[i:i + n]
                    case 4: b[i:i] = b[i:i + n]
                    case 5: b[i:i] = dice.randbytes(n)
            if dice.random() < .1: del b[dice.randrange(8, max(9, len(b))):]
            out.append(struct.pack("<I", len(b)) + b)
        packs.append(at / f"{k}.bin"); packs[-1].write_bytes(b"".join(out))
    return packs


def survive(elf, pack):
    """What became of the broken modules of one file. After a crash it goes on with the next module"""
    all, start = {"refused": 0, "opened": 0, "leaks": 0, "crashes": 0, "hangs": 0, "where": []}, 0
    while start < EACH and all["crashes"] + all["hangs"] < 25:
        said, got = qemu(elf, "broken", pack, start, seconds=90)
        if "crash" not in got:
            for k in ("refused", "opened", "leaks"): all[k] += got[k]
            return {**all, "ran": got["ran"]}
        last = int(re.findall(r"^AT (\d+)$", said, re.M)[-1]) if "AT " in said else start
        all["hangs" if "does not end" in got["crash"] else "crashes"] += 1; all["where"].append(f"{pack.stem}/{last}: {got['crash'][:150]}"); start = last + 1
    return {**all, "gave up at": start}


def scripts():
    """The official tests as files for spec.c, by group"""
    all, made = {}, hashlib.sha256((LAB / "spec.py").read_bytes()).hexdigest()[:8]

    def one(w, group):
        to = WORK / f"spec-{made}" / group.replace(" ", "-") / f"{w.stem}.bin"
        if not to.exists():
            try: b = spec.script(w, WORK / f"spec-{made}-files" / group.replace(" ", "-") / w.stem, group.startswith("2.0"))
            except spec.LeftOut as e: print(f"left out: {w.name}: {e}"); b = b""
            to.parent.mkdir(parents=True, exist_ok=True); to.write_bytes(b)
        return to
    with concurrent.futures.ThreadPoolExecutor(JOBS) as pool:
        for group, (source, patterns) in GROUPS.items():
            core = SOURCES / source / "test/core"
            for to in pool.map(one, wasts := sorted(x for p in patterns for x in core.glob(p)), [group] * len(wasts)):
                if to.stat().st_size: all.setdefault(group, []).append(to)
    return all


def build(engine):
    """{way to run: its program}, and what is to say about it"""
    at = WORK / "engines" / engine; at.mkdir(parents=True, exist_ok=True)
    env = {"CC": ARM + "gcc", "CXX": ARM + "g++", "AR": ARM + "ar", "FLAGS": FLAGS, "SOURCES": str(SOURCES), "LAB": str(LAB), "CARGO_HOME": "/work/cargo", "CARGO_NET_OFFLINE": "true", "HERE": str(LAB / "engines" / engine)}
    sh([str(LAB / "engines" / engine / "build")], cwd=at, env=env); ways = {}
    for a in sorted(at.glob("*.a")):
        elf = at / f"{a.stem}.elf"; link(elf, WORK / "host.o", WORK / "start.o", WORK / "spec.o", a, script=own if (own := LAB / "engines" / engine / "virt.ld").exists() else LAB / "virt.ld")
        full, bare = size(elf), size(WORK / "none.elf"); r = sh(["python3", "/flow/tools/a53.py", elf], check=False)
        needs = sorted({x.split()[-1] for x in sh(f"{ARM}nm -u {a}").stdout.splitlines() if " U " in x} - {x.split()[-1] for x in sh(f"{ARM}nm --defined-only {a}").stdout.splitlines() if len(x.split()) == 3})
        ways[a.stem] = {"elf": elf, "size": {k: full[k] - bare[k] for k in full}, "a53": r.stdout.strip() or "clean", "needs": [n for n in needs if not n.startswith("host_")]}
    return ways


def main(engines):
    begin = time.time(); WORK.mkdir(parents=True, exist_ok=True); OUT.mkdir(parents=True, exist_ok=True)
    for f in ("host.c", "spec.c", "start.S", "engines/none/none.c", "engines/native/native.c"):
        p = pathlib.Path(f); sh(f"{ARM}gcc {FLAGS} -O2 -std=gnu11 -Wall -Wextra -I{LAB} -c {LAB / f} -o {WORK / p.stem}.o")
    link(WORK / "none.elf", WORK / "host.o", WORK / "start.o", WORK / "spec.o", WORK / "none.o")
    want, tests = programs(), scripts(); packs = broken(); results = {"programs": {}, "engines": {}}; failed = []
    pool = concurrent.futures.ThreadPoolExecutor(JOBS)
    for p in PROGRAMS: results["programs"][p] = {"wasm": (WORK / f"programs/{p}.wasm").stat().st_size, "native": pool.submit(qemu, WORK / f"programs/{p}.elf", "run", WORK / f"programs/{p}.wasm")}
    for p in OTHERS: results["programs"][p] = {"wasm": (WORK / f"programs/{p}.wasm").stat().st_size}
    for e in engines:
        if e in ("none", "native"): continue
        try: made = build(e)
        except SystemExit as wrong: print(wrong, flush=True); failed.append(e); continue
        for way, w in made.items():
            r = results["engines"][way] = {"engine": e, **{k: w[k] for k in ("size", "a53", "needs")}, "programs": {}, "tests": {}, "metered": {}, "bounds": {}}; prepare = LAB / "engines" / e / "prepare"

            def ready(module, way=way, prepare=prepare):
                if not prepare.exists(): return module
                to = WORK / "engines" / prepare.parent.name / "prepared" / way / hashlib.sha256(module.read_bytes()).hexdigest()[:16]; to.parent.mkdir(parents=True, exist_ok=True)
                sh([str(prepare), way, str(module), str(to)]); return to
            for p in [*PROGRAMS, *OTHERS]: r["programs"][p] = pool.submit(lambda m, w=w, ready=ready: qemu(w["elf"], "run", ready(m)), WORK / f"programs/{p}.wasm")
            for p in METERED: r["metered"][p] = pool.submit(lambda m, w=w, ready=ready: qemu(w["elf"], "limited", 1 << 62, 1 << 29, ready(m)), WORK / f"programs/{p}.wasm")
            for p, (work, memory) in BOUNDS.items(): r["bounds"][p] = pool.submit(lambda m, w=w, ready=ready, work=work, memory=memory: qemu(w["elf"], "limited", work, memory, ready(m), seconds=60), WORK / f"programs/{p}.wasm")
            if not prepare.exists(): r["broken"] = [pool.submit(survive, w["elf"], b) for b in packs]
            if not prepare.exists() or os.access(prepare.parent / "prepare-tests", os.X_OK):
                for g, files in tests.items(): r["tests"][g] = {f.stem: pool.submit(qemu, w["elf"], "spec", f, seconds=120) for f in files}
    for p, r in results["programs"].items():
        if "native" in r:
            said, got = r["native"].result(); r["native"] = got; got["right"] = said.strip() == want[p]
    for way, r in results["engines"].items():
        for p in r["programs"]: said, got = r["programs"][p].result(); got["right"] = said.strip() == want[p]; got.setdefault("said", said[-400:]) if not got["right"] else None; r["programs"][p] = got
        for p in r["metered"]: said, r["metered"][p] = r["metered"][p].result()
        for p in r["bounds"]: said, got = r["bounds"][p].result(); r["bounds"][p] = {**got, "said": said[-200:]}
        if "broken" in r:
            all = [job.result() for job in r["broken"]]; r["broken"] = {k: sum(x[k] for x in all) for k in ("refused", "opened", "leaks", "crashes", "hangs")} | {"where": [y for x in all for y in x["where"]], "ran": all[0].get("ran"), "gave up": sum("gave up at" in x for x in all)}
        for g in r["tests"]:
            files = {}
            for f, job in r["tests"][g].items(): said, got = job.result(); files[f] = {**got, **({"said": said[-1500:]} if got.get("bad") or "crash" in got else {})}
            r["tests"][g] = files
    kept = json.loads((OUT / "results.json").read_text()) if (OUT / "results.json").exists() else {"engines": {}}
    results["engines"] = {**{way: r for way, r in kept["engines"].items() if r["engine"] not in engines}, **results["engines"]}
    (OUT / "results.json").write_text(json.dumps(results, indent=1, sort_keys=True)); (OUT / "results.md").write_text(tables(results))
    print((OUT / "results.md").read_text()); print(f"{time.time() - begin:.0f} s")
    if failed: sys.exit(f"did not build: {' '.join(failed)}")


def tables(r):
    ways = sorted(r["engines"]); n = "\n"; kb = lambda b: f"{b / 1024:.0f}"
    def row(*c): return "| " + " | ".join(map(str, c)) + " |\n"
    def times(way, p):
        g = r["engines"][way]["programs"].get(p, {}); native = r["programs"][p].get("native", {}).get("run")
        if "crash" in g: return "**crash**"
        if g.get("wrong"): return f"no: {g['wrong'][:40]}"
        return ("" if g.get("right") else "**wrong** ") + (f"{g['run'] / native:.1f}" if native else f"ok, {g['open'] / 1e6:.1f} M")
    def score(files):
        good, bad, left = (sum(f.get(k, 0) for f in files.values()) for k in ("good", "bad", "left out")); crashed = sum("crash" in f for f in files.values())
        return f"{good} of {good + bad}" + (f", {crashed} files crash" if crashed else "")
    out = "Instructions of the processor for each instruction of the same program compiled for it (QEMU counts them). Last two: does it run, and instructions to load it\n\n"
    out += row("", *ways) + "|---" * (len(ways) + 1) + "|\n" + "".join(row(p, *(times(w, p) for w in ways)) for p in r["programs"])
    def bound(way, p):
        g = r["engines"][way].get("bounds", {}).get(p, {})
        if g.get("limits") is False: return "cannot be stopped"
        if "crash" in g: return "**" + ("does not end" if "does not end" in g["crash"] else "crash") + "**"
        return g.get("wrong") or f"goes on: {g.get('said', '').strip().splitlines()[-1:]}"
    def metered(way, p):
        g, native = r["engines"][way].get("metered", {}).get(p, {}), r["programs"][p]["native"].get("run"); return f"{g['run'] / native:.1f}" if "run" in g and not g.get("wrong") else "-"
    out += "\nThe same with a limit for the work that is never reached: what it costs to be able to stop a program\n\n"
    out += row("", *ways) + "|---" * (len(ways) + 1) + "|\n" + "".join(row(p, *(metered(w, p) for w in ways)) for p in METERED)
    out += "\nPrograms that behave badly, with limits\n\n" + row("", *ways) + "|---" * (len(ways) + 1) + "|\n" + "".join(row(p, *(bound(w, p) for w in ways)) for p in BOUNDS)
    b = {w: r["engines"][w].get("broken") for w in ways}
    out += row(f"of {PACKS * EACH} broken files: opened", *(b[w]["opened"] if b[w] else "-" for w in ways)) + row("crashes, hangs", *(f"{b[w]['crashes']}, {b[w]['hangs']}" + (" and gave up" if b[w]["gave up"] else "") if b[w] else "-" for w in ways)) + row("did not give all memory back", *(b[w]["leaks"] if b[w] else "-" for w in ways))
    out += "\n" + row("", *ways) + "|---" * (len(ways) + 1) + "|\n"
    out += row("code and tables, KB", *(kb(r["engines"][w]["size"]["code"]) for w in ways)) + row("data and bss, KB", *(kb(r["engines"][w]["size"]["data"] + r["engines"][w]["size"]["bss"]) for w in ways))
    for p in ("coremark", "hello-cpp"): out += row(f"memory for itself, {p}, KB", *(kb(g["peak"] - g["linear"]) if "peak" in (g := r["engines"][w]["programs"].get(p, {})) else "-" for w in ways))
    out += row("faults of the Cortex-A53 in the code", *(r["engines"][w]["a53"].split(":")[0] for w in ways))
    groups = [g for g in GROUPS if any(g in r["engines"][w]["tests"] for w in ways)]
    return out + "\nOfficial tests, passed of those that one module alone can answer\n\n" + row("", *ways) + "|---" * (len(ways) + 1) + "|\n" + "".join(row(g, *(score(r["engines"][w]["tests"][g]) if g in r["engines"][w]["tests"] else "-" for w in ways)) for g in groups)


if __name__ == "__main__": main(sys.argv[1:])
