#!/usr/bin/env python3
"""What wamr-aot runs: wamrc makes compiled code of every module of the comparison, beforehand. Called by "build".

  aot.py FOLDER [OPTION ...]     options for wamrc, besides those below. ONLY=programs: not the official tests, and not the broken files

run.py can do this with a script "prepare", but then it leaves out the official tests for this way and the broken files for all ways of the folder. So the adapter
looks for the file itself: FOLDER/LENGTH-CRC of the module. If wamrc has refused a module, what it said is there: "no: ..."."""
import concurrent.futures, hashlib, os, pathlib, struct, subprocess, sys, tempfile, zlib
WORK, LAB = pathlib.Path("/work/compare"), pathlib.Path("/lab/compare")
OPTIONS = ["--target=aarch64", "--cpu=cortex-a53", "--bounds-checks=1", "--stack-bounds-checks=1", *sys.argv[2:]]
to = pathlib.Path(sys.argv[1]); to.mkdir(exist_ok=True)
stamp = to / "options"                                         # with other options everything has to be made again
if not stamp.exists() or stamp.read_text() != str(OPTIONS):
    for f in to.iterdir(): f.unlink()
    stamp.write_text(str(OPTIONS))


def of_script(b):                                              # the modules in a file for spec.c, see there
    at = 0
    while at < len(b):
        what = chr(b[at]); at += 5
        if what == "S": continue
        n = struct.unpack_from("<I", b, at + 1)[0]; at += 5
        if what in "MIFLU": yield b[at:at + n]; at += n
        else: at += n; at += 1 + 22 * b[at]; at += 1 + 22 * b[at]


def of_pack(b):                                                # those in a file with broken modules
    at = 4
    for _ in range(struct.unpack_from("<I", b)[0]): n = struct.unpack_from("<I", b, at)[0]; yield b[at + 4:at + 4 + n]; at += 4 + n


def compile(m):
    out = to / f"{len(m):x}-{zlib.crc32(m):08x}"
    if out.exists(): return
    with tempfile.TemporaryDirectory() as t:
        i, o = pathlib.Path(t, "in.wasm"), pathlib.Path(t, "out.aot"); i.write_bytes(m)
        try: r = subprocess.run(["wamrc", *OPTIONS, "-o", o, i], cwd=t, capture_output=True, text=True, errors="replace", timeout=300); said = (r.stdout + r.stderr).strip().splitlines(); code = r.returncode
        except subprocess.TimeoutExpired: said, code = ["it did not end"], 1
        done = o.read_bytes() if code == 0 and o.exists() else f"no: {'crashed with ' + str(-code) if code < 0 else said[-1][:150] if said else code}".encode()
    part = out.with_suffix(f".{os.getpid()}-{id(m)}"); part.write_bytes(done); part.rename(out)


scripts = WORK / f"spec-{hashlib.sha256((LAB / 'spec.py').read_bytes()).hexdigest()[:8]}"
all = [f.read_bytes() for f in (WORK / "programs").glob("*.wasm")]
if os.environ.get("ONLY") != "programs":
    for f in sorted(scripts.glob("*/*.bin")): all += of_script(f.read_bytes())
    for f in sorted((WORK / "broken").glob("*.bin")): all += of_pack(f.read_bytes())
with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("JOBS", 8))) as pool: list(pool.map(compile, {bytes(m) for m in all}))
