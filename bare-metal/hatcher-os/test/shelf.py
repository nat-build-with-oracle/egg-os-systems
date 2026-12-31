#!/usr/bin/env python3
"""../shelf without a Pi and without a broker: what it takes, what it refuses, and that the place is never empty"""
import fcntl, hashlib, os, pathlib, re, subprocess, sys, tempfile

LAB = pathlib.Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t); serve = t / "serve"; serve.mkdir()

    def signed(where, kernel, system="egg", signature=True):
        where.mkdir(parents=True); (where / "kernel").write_bytes(kernel)
        (where / "plan").write_text(f"net-boot-pi 1\nsystem {system}\nkind bare-metal\nwatchdog on\nkernel {len(kernel)} {hashlib.sha256(kernel).hexdigest()}\n" + ("signature 00\n" if signature else "")); return where

    def shelf(*c): r = subprocess.run([LAB / "shelf", *map(str, c)], env={**os.environ, "SHELF": str(serve)}, capture_output=True, text=True); return r.returncode, r.stdout + r.stderr
    def check(good, what, more=""): print("ok  " if good else "BAD ", what); good or sys.exit(str(more))
    def app(name, version): return b"\0" * 100 + f"@(#)app {name} {version}".encode() + b"\0" * 100

    old = signed(serve / "egg", app("hatcher-os", "v0")); one, two = signed(t / "one", app("hatcher-os", "v1")), signed(t / "two", app("chick", "v1"))
    r = [shelf("put", one), shelf("put", two)]; check(all(c == 0 for c, _ in r) and (serve / "egg/kernel").read_bytes() == app("hatcher-os", "v0") and not (serve / "egg").is_symlink(), "two apps go onto the shelf, and the place stays as it was", r)
    c, l = shelf("place", "chick"); check(c == 0 and (serve / "egg").is_symlink() and (serve / "egg/kernel").read_bytes() == app("chick", "v1") and "chick v1" in l, "the chick gets the place, which was a folder before", l)
    check(any((p / "kernel").read_bytes() == app("hatcher-os", "v0") and (p / "says").read_text() == "hatcher-os v0" for p in (serve / ".apps").iterdir()), "and what was in the place is still there")
    three = signed(t / "three", app("chick", "v2")); shelf("put", three); check((serve / "egg/kernel").read_bytes() == app("chick", "v1") and (serve / ".shelf/chick/kernel").read_bytes() == app("chick", "v2"), "a new version on the shelf does not touch the one in the place")
    c, l = shelf("put", three); check(c == 0, "the same one again does no harm", l)
    r = shelf("put", three, "--as", "chick-next"); l = shelf("list")[1]; check(r[0] == 0 and re.search(r"(?m)^chick-next = chick v2 +$", l) and "only by hand" not in l, "an app under another name than its own, beside the other one", (r, l)); (serve / ".shelf/chick-next").unlink()
    quiet = signed(t / "quiet", b"\0" * 100); shelf("put", quiet, "--says", "quiet v1"); l = shelf("list")[1]; check([x.split()[0] for x in l.splitlines() if "only by hand" in x] == ["quiet"], "an app that does not say in its image who it is goes only by hand", l); (serve / ".shelf/quiet").unlink()
    for what, folder, more in (("for another place", signed(t / "a", app("x", "v1"), "small-linux"), ()), ("without a signature", signed(t / "b", app("x", "v1"), signature=False), ()), ("that does not say who it is", signed(t / "c", b"\0" * 100), ()),
                               ("with a name that is a path", signed(t / "d", b"\0" * 100), ("--says", "../x v1")), ("that is to be put under a path", three, ("--as", "../x")), ("without a plan", t, ())):
        c, l = shelf("put", folder, *more); check(c and "Traceback" not in l, f"refused: an app {what}", l)
    (one / "kernel").write_bytes(app("hatcher-os", "v9")); c, l = shelf("put", one); check(c and "not the one that was signed" in l, "refused: an app that was changed after it was signed", l)
    c, l = shelf("place", "nobody"); check(c and "chick, hatcher-os" in l, "a name that is not there: it says which there are", l)
    check(sorted(p.name for p in (serve / ".shelf").iterdir()) == ["chick", "hatcher-os"], "nothing of that is on the shelf")
    def keep(broker="false"):                           # with a broker that is not there
        try: r = subprocess.run([LAB / "shelf", "keep"], env={**os.environ, "SHELF": str(serve), "MOSQUITTO": str(broker)}, capture_output=True, text=True, timeout=2); return r.stdout + r.stderr
        except subprocess.TimeoutExpired as e: return "waits. " + (e.stdout or b"").decode()
    with open(serve / ".lock", "w") as f: fcntl.flock(f, fcntl.LOCK_EX); r = keep(); (serve / ".trial").write_text("{}"); p = shelf("place", "chick"); (serve / ".trial").unlink()
    check(r.startswith("there is one that waits") and p[0] and "not finished yet" in p[1], "a second one that waits for orders in the same folder does not start, and nobody changes the place while an order is not finished", (r, p))
    (serve / ".trial").write_text("{}"); p = shelf("place", "chick"); check(p[0] == 0 and not (serve / ".trial").exists(), "nobody waits for orders: a hand gives the place, and ends the order from before", p)
    r = keep(); check(r.startswith("waits. ") and "On the shelf: chick, hatcher-os" in r, "without the first one it waits for orders", r)
    busy = t / "busy"; busy.write_text(f"""#!/bin/sh
case "$*" in
mosquitto_sub*) printf '1 pi/aa/online 31\\n0 pi/aa/cmd/install 636869636b\\n0 pi/aa/cmd/install 6e6f626f6479\\n'; exec sleep 9 ;;
*install/state*) echo >> {t}/tries; [ $(wc -l < {t}/tries) -gt 2 ] || exit 1 ;;
esac
echo "$* $(cat)" >> {t}/taken
"""); busy.chmod(0o755); r = keep(busy); l = (t / "taken").read_text().splitlines(); (serve / ".trial").unlink()
    check([x.partition("install/state ")[2] for x in l if "install/state" in x] == ["-s refused: chick is not finished yet", "-s -r chick: has the place, the Pi restarts"] and sum("cmd/reboot" in x for x in l) == 1 and "did not take that" in r, "a broker that is too busy twice: what became of the order is said until it has arrived, a refusal in between does not take its place, and the Pi restarts once", (r, l))
    old = signed(t / "real/egg", b"\0" * 77); env = {**os.environ, "SHELF": str(t / "real")}; (one / "kernel").write_bytes(app("hatcher-os", "v1"))       # as on black: a folder in the place that does not say who it is
    def real(*c): r = subprocess.run([LAB / "shelf", *map(str, c)], env=env, capture_output=True, text=True); return r.stdout + r.stderr
    r = [real("put", one), (t / "real/egg").is_symlink(), real("place", "hatcher-os")]; before = next(p for p in (t / "real/.apps").iterdir() if (p / "kernel").read_bytes() == b"\0" * 77); r += [real("put", before, "--says", "voice-pi v1"), real("place", "voice-pi")]
    check(not r[1] and (t / "real/egg/kernel").read_bytes() == b"\0" * 77 and "has the place, only by hand" in r[-1] and len(list((t / "real/.apps").iterdir())) == 2, "what had the place before gets a name on the shelf, and a hand brings it back", r)
    old = signed(t / "real2/egg", b"\0" * 77); env["SHELF"] = str(t / "real2"); r = [real("put", one), real("put", old, "--says", "voice-pi v1"), real("place", "hatcher-os"), len(list((t / "real2/.apps").iterdir())), real("place", "voice-pi")]
    check(re.search(r"voice-pi v1 +has the place, only by hand", real("list")) and r[3] == 3 and "without a name" not in "".join(map(str, r)), "the same with its name on the shelf beforehand: it is known by its name, and nothing is thrown away", r)
    old = signed(t / "real3/egg", b"\0" * 77); env["SHELF"] = str(t / "real3"); real("put", old, "--says", "voice-pi v1"); r = real("list"); check(re.search(r"voice-pi v1 +has the place, only by hand", r) and not (t / "real3/egg").is_symlink(), "and ./shelf list knows it while it is still a folder", r)
    bare = {k: v for k, v in os.environ.items() if k not in ("SHELF", "HATCHER_WORK")}; r = [subprocess.run([LAB / "shelf", "list"], env={**bare, **more}, capture_output=True, text=True) for more in ({}, {"HATCHER_WORK": str(t)})]
    check(all("Traceback" not in x.stderr for x in r) and "chick v2" in r[1].stdout, "it finds its folder without being told, too", r)
