#!/usr/bin/env python3
"""In the tool box: makes a system ready for the server, in /work/serve/NAME: a plan with the length and SHA-256 of each piece, signed if there is a key.

  pack.py [--key KEY.pem] egg [--word WORD]       the bare-metal egg of board-os-template. Its word is in the program, not on the card
  pack.py [--key KEY.pem] button                  the button of the ReSpeaker 2-Mics HAT, on the monitor (src/button.cpp)
  pack.py [--key KEY.pem] hang                    a program that hangs in its first instruction, for trying the watchdog
  pack.py [--key KEY.pem] small-linux [--word WORD]          OpenWrt with the egg, on the kernel of Raspberry Pi, all of it in the memory
  pack.py [--key KEY.pem] mqtt                    the same Linux with Mosquitto, a bridge to the broker of the server, and the button of the HAT (src/mqtt)
  With --version WORD the monitor of the loader shows it. A loader older than v26.12.29 refuses a plan that has one
  pack.py [--key KEY.pem] file KERNEL --name NAME [--watchdog on|off]      any other program for a Pi 3 that belongs at 0x80000, below /work or /lab
"""
import sys; sys.path.insert(0, "/lab/tools")
import argparse, hashlib, os, pathlib, re, shutil, struct, subprocess, sys

a = argparse.ArgumentParser(usage=__doc__)
a.add_argument("--key"); a.add_argument("system"); a.add_argument("file", nargs="?"); a.add_argument("--word", default="BY_NETWORK"); a.add_argument("--name")
a.add_argument("--version"); a.add_argument("--watchdog", choices=["on", "off"]); a.add_argument("--emulator", action="store_true")
a = a.parse_args()
work = pathlib.Path("/work")


def run(*c, **kw):
    r = subprocess.run([str(x) for x in c], capture_output=True, **kw)
    if r.returncode: sys.exit(f"failed: {c}\n{r.stdout.decode()}{r.stderr.decode()}")
    return r.stdout


def egg(word, program="main"):
    if not re.fullmatch(r"[A-Za-z0-9_.!-]{1,16}", word): sys.exit("a word: A to Z, 0 to 9, - . ! and _ for a space, up to 16")
    at = work / f"{program}-net"; at.mkdir(exist_ok=True)
    for old in at.glob(f"{program}.*"): old.unlink()
    run("make", "-s", "-f", "/lab/tools/egg.mk", f"CIRCLEHOME={os.environ['CIRCLE']}", f"WORD={word}", f"PROGRAM={program}", cwd=at)
    run("/flow/tools/a53.py", at / "kernel8.elf"); return (at / "kernel8.img").read_bytes()


name, kind, pieces, words, watchdog = a.name or a.system, "bare-metal", {}, "", a.watchdog or "on"
if a.system == "egg": pieces["kernel"] = egg(a.word)
elif a.system == "button": pieces["kernel"] = egg(a.word, "button")
elif a.system == "hang": pieces["kernel"] = struct.pack("<I", 0x14000000) + bytes(65532)       # b .
elif a.system == "small-linux":
    import linux
    kind, (pieces, words) = "linux", linux.pieces(a.emulator, a.word)
elif a.system == "mqtt":
    import linux
    kind, (pieces, words) = "linux", linux.pieces(a.emulator, a.word, work / "mqtt/root")
elif a.system == "file" and a.file and a.name: pieces["kernel"], watchdog = pathlib.Path(a.file).read_bytes(), a.watchdog or "off"
else: sys.exit(__doc__)

if not re.fullmatch(r"[A-Za-z0-9_-][A-Za-z0-9_.-]{0,23}", name): sys.exit("a name: letters, digits, - _ and . , up to 24")
if a.version and not re.fullmatch(r"[A-Za-z0-9_+-][A-Za-z0-9_.+-]{0,31}", a.version): sys.exit("a version: letters, digits, - _ + and . , up to 32")
plan = f"net-boot-pi 1\nsystem {name}\n" + (f"version {a.version}\n" if a.version else "") + f"kind {kind}\nwatchdog {watchdog}\n"
plan += "".join(f"{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n" for p, b in pieces.items())
plan += f"words {words}\n" if words else ""
new = work / "serve" / f".{name}.new"
if new.exists(): shutil.rmtree(new)
new.mkdir(parents=True)
for p, b in pieces.items(): (new / p).write_bytes(b)
if a.key:
    (new / "plan").write_text(plan)
    plan += "signature " + run("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", a.key, "-in", new / "plan").hex() + "\n"
(new / "plan").write_text(plan)
to = work / "serve" / name
if to.exists(): shutil.rmtree(to)
new.rename(to)
print(plan, end="")
print("signed" if a.key else "NOT signed: ./build key makes a key")
