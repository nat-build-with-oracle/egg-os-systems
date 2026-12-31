#!/usr/bin/env python3
"""Makes a program ready for the server: the folder SYSTEM-program beside that of the system, with a plan, the .wasm and its files. Whoever runs wasi-pi gets it within two seconds.

  program.py SERVE FILE.wasm [--name NAME] [--files FOLDER | FILE.tar] [--env NAME=VALUE ...] [--memory MB] [--seconds S] [--silence S] [--ask HOST:PORT ...]
             [--system wasi-pi] [--key KEY.pem] [-- ARGUMENT ...]

--files     what is in the folder / of the program, in the memory of the Pi. Without it the program has no folder
--memory    so many MB of memory may the program have (64)
--seconds   it ends after so many seconds, whatever it does (0: never)
--silence   it ends when it has asked for nothing for so long: an endless loop (30; 0: never). Whoever sleeps is not silent
--ask       a server that it may ask with pi.get. It may always ask the one that it came from"""
import argparse, hashlib, io, os, pathlib, re, subprocess, sys, tarfile, time


def archive(folder):                                    # ustar: names up to 255 characters, files up to 8 GB
    out, folder = io.BytesIO(), pathlib.Path(folder)
    with tarfile.open(fileobj=out, mode="w", format=tarfile.USTAR_FORMAT) as t:
        for p in sorted(folder.rglob("*")):
            i = t.gettarinfo(p, str(p.relative_to(folder))); i.uid = i.gid = 0; i.uname = i.gname = ""; i.mtime = int(i.mtime)
            if i.islnk(): i.type, i.linkname, i.size = tarfile.REGTYPE, "", p.stat().st_size
            if i.isreg():
                with p.open("rb") as f: t.addfile(i, f)
            elif i.isdir() or i.issym(): t.addfile(i)
    return out.getvalue()


def quote(word): return "".join(chr(b) if 33 <= b <= 126 and b != 37 else f"%{b:02x}" for b in word.encode())


def plan(system, name, wasm, files=None, arguments=(), environment=(), memory=None, seconds=None, silence=None, ask=()):
    for what in (system, name):
        if not re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9_.-]{0,23}", what): sys.exit(f"{what!r} is no name: letters, digits, - _ and . , up to 24")
    if any("\0" in w for w in (*arguments, *environment)): sys.exit("a word cannot have a zero byte in it")
    lines = ["wasi-pi 1", f"system {system}", f"name {name}", f"run {time.time_ns()}", f"program {len(wasm)} {hashlib.sha256(wasm).hexdigest()}"]
    if files is not None: lines.append(f"files {len(files)} {hashlib.sha256(files).hexdigest()}")
    lines += [f"argument {quote(w)}" for w in (name, *arguments)] + [f"environment {quote(w)}" for w in environment]
    lines += [f"{k} {v}" for k, v in (("memory", memory), ("seconds", seconds), ("silence", silence)) if v is not None] + [f"ask {a}" for a in ask]
    return "".join(l + "\n" for l in lines).encode()


def sign(text, key):
    import tempfile
    with tempfile.NamedTemporaryFile() as f:
        f.write(text); f.flush()
        r = subprocess.run(["openssl", "pkeyutl", "-sign", "-rawin", "-inkey", key, "-in", f.name], capture_output=True)
    if r.returncode or len(r.stdout) != 64: sys.exit(f"openssl does not sign: {r.stderr.decode()}")
    return text + f"signature {r.stdout.hex()}\n".encode()


def put(serve, system, text, wasm, files=None):         # the plan last: until then the old one counts, or the new one does not fit and is tried again
    to = pathlib.Path(serve) / f"{system}-program"; to.mkdir(parents=True, exist_ok=True)
    for name, what in (("kernel", wasm), ("root", files), ("plan", text)):
        if what is None: continue
        new = to / f".{name}.new"; new.write_bytes(what); os.replace(new, to / name)


def main(args):
    more = args[args.index("--") + 1:] if "--" in args else []
    a = argparse.ArgumentParser(usage=__doc__)
    a.add_argument("serve"); a.add_argument("wasm", type=pathlib.Path); a.add_argument("--name"); a.add_argument("--files", type=pathlib.Path); a.add_argument("--env", action="append", default=[])
    a.add_argument("--memory", type=int); a.add_argument("--seconds", type=int); a.add_argument("--silence", type=int); a.add_argument("--ask", action="append", default=[])
    a.add_argument("--system", default="wasi-pi"); a.add_argument("--key")
    a = a.parse_args(args[:args.index("--")] if "--" in args else args)
    wasm = a.wasm.read_bytes()
    files = None if not a.files else archive(a.files) if a.files.is_dir() else a.files.read_bytes()
    name = a.name or re.sub(r"[^A-Za-z0-9_.-]", "-", a.wasm.stem)[:24]
    text = plan(a.system, name, wasm, files, more, a.env, a.memory, a.seconds, a.silence, a.ask)
    if a.key: text = sign(text, a.key)
    put(a.serve, a.system, text, wasm, files)
    print(f"{name}: {len(wasm)} bytes{f', files {len(files)} bytes' if files is not None else ''}, {'signed' if a.key else 'NOT signed'}")


if __name__ == "__main__": main(sys.argv[1:])
