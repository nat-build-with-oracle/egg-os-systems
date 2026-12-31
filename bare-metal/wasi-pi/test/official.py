#!/usr/bin/env python3
"""The official tests of WASI preview 1, on this computer: official.py PROGRAM SUITE [NAME ...]

PROGRAM is test/on-computer.c with an engine. SUITE is https://github.com/WebAssembly/wasi-testsuite, branch prod/testsuite-base, where the programs are finished."""
import concurrent.futures, json, os, pathlib, subprocess, sys, tarfile, tempfile


def tests(suite, names=()):
    for wasm in sorted(pathlib.Path(suite).glob("tests/*/testsuite/wasm32-wasip1/*.wasm")):
        settings = wasm.with_suffix(".json")
        one = json.loads(settings.read_text()) if settings.exists() else {}
        assert set(one) <= {"args", "env", "root", "dirs", "stdout", "exit_code"}, (wasm.name, one)
        name = wasm.parts[-4] + "/" + wasm.stem
        if not names or any(n in name for n in names):
            yield name, wasm, one


def archive(folder, to):                                       # what the program finds as /
    def plain(t):
        t.uid = t.gid = 0
        t.uname = t.gname = ""
        t.mtime = 1700000000
        return t
    with tarfile.open(to, "w", format=tarfile.USTAR_FORMAT) as t:
        if folder:
            for p in sorted(pathlib.Path(folder).rglob("*")):
                t.add(p, str(p.relative_to(folder)), recursive=False, filter=plain)
    return to


def judge(one, code, out):                                     # "" or what is not as it should be
    if code != one.get("exit_code", 0):
        return f"exit code {code}, not {one.get('exit_code', 0)}"
    if "stdout" in one and out != one["stdout"]:
        return f"wrote {out!r}, not {one['stdout']!r}"
    return ""


def main():
    program, suite, *names = sys.argv[1:]
    with tempfile.TemporaryDirectory() as temporary:
        def run(test):
            name, wasm, one = test
            options = []
            for k, v in one.get("env", {}).items():
                options += ["--env", f"{k}={v}"]
            if "root" in one:
                options += ["--files", archive(wasm.parent / one["root"], os.path.join(temporary, name.replace("/", "-") + ".tar"))]
            try:
                r = subprocess.run([program, *options, str(wasm), *one.get("args", [])], stdin=subprocess.DEVNULL, capture_output=True, timeout=20)
            except subprocess.TimeoutExpired:
                return name, "still running after 20 s", ""
            return name, judge(one, r.returncode, r.stdout.decode(errors="replace")), r.stderr.decode(errors="replace")
        with concurrent.futures.ThreadPoolExecutor(int(os.environ.get("JOBS", 4))) as pool:
            results = list(pool.map(run, tests(suite, names)))
    bad = [r for r in results if r[1]]
    for name, wrong, err in bad:
        lines = [l for l in err.splitlines() if l.strip() and "RUST_BACKTRACE" not in l]
        print(f"{name}: {wrong}\n    " + "\n    ".join(lines[-int(os.environ.get("LINES_OF_ERROR", 6)):]))
    print(f"{len(results) - len(bad)} of {len(results)} official tests of WASI passed")
    return 1 if bad or not results else 0


if __name__ == "__main__":
    sys.exit(main())
