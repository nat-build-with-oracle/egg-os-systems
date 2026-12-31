#!/usr/bin/env python3
"""update-pi.py 3a+|4 PART...: a new system over ssh, in an emulated Pi with the card from "./build card". Parts: tries refuse keep script hang alone speed,
and cuts: the power goes off after each single write to the card, which takes long. Without a part: refuse tries keep script hang"""
import hashlib, importlib.machinery, importlib.util, json, os, pathlib, re, struct, subprocess, sys, time
board, *parts = sys.argv[1:]; parts = [p for p in parts if p != "quick"] and parts or [*parts, "refuse", "tries", "keep", "script", "hang"]
lab = pathlib.Path(__file__).resolve().parent.parent; NAME = os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-update")
os.environ.setdefault("RPI_FLOW_VIEW", "6416"); sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("run", str(lab / "run")); pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", loader)); loader.exec_module(pi)
W = pi.WORK / ("proof" if board == "4" else "proof-3a+") / "update"; W.mkdir(parents=True, exist_ok=True); bad = 0
image = (pi.WORK / "out" / ("kernel8.img" if board == "3a+" else "kernel8-rpi4.img")).read_bytes()
VERSION = (lab / "VERSION").read_text().strip(); address = "10.0.3.15" if board == "3a+" else "10.0.2.15"
base = {"3a+": "kernel8", "4": "kernel8-rpi4"}[board]

def other(n):
    """the same system with another VERSION of the same length"""
    digits = len(VERSION) - VERSION.rindex(".") - 1; v = VERSION[:-digits] + str(n).zfill(digits); return v, image.replace(VERSION.encode(), v.encode())
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", " ".join(what.split()), flush=True); return good          # one line for each fact: ./prove reads them
def say(*a): print(f"[{time.strftime('%H:%M:%S')}]", *a, flush=True)
def ssh(*command, key="update-key", data=b"", seconds=120):
    c = pi.ssh_command(address, *command, key=key, options=("-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5"))
    try: r = subprocess.run(["docker", "exec", "-i", "-u", pi.ME, NAME, *c], input=data, capture_output=True, timeout=seconds)
    except subprocess.TimeoutExpired: return 999, "timeout"
    return r.returncode, (r.stdout + r.stderr).decode(errors="replace").strip()
def try_it(data, sha=None, **more):
    net(); t = time.time(); r = ssh("try", sha or hashlib.sha256(data).hexdigest(), data=data, **more); say(f"try: exit {r[0]} after {time.time()-t:.1f} s: {r[1]}"); return r
def state():
    """for a Pi that may start again at this moment: a question that gets lost costs 5 s. pi.state() waits for half a minute without a line of the log,
    and on a busy computer the new start writes some while it reads the model: more than 100 s went by like that, although the Pi was back after 16"""
    return json.loads(pi.ask("state", 5))
def wait_version(v, seconds=120, up=1e9):
    t = time.time()
    while time.time() - t < seconds:
        try:
            s = state()
            if s["version"] == v and s["up"] < up and s["screen"]["fps"]: return s
        except SystemExit: pass
        except Exception as e: pass
        time.sleep(1)
    raise SystemExit(f"version {v} did not come; serial:\n" + pi.serial()[-3000:])
def net(seconds=90): pi.wait_for(lambda: pi.state()["wifi" if board == "3a+" else "ethernet"]["address"], seconds, "address")
def awake():                                            # the part before may have ended with the power off
    if not pi.powered(): pi.power_on(); wait_version(VERSION)
def works(tag, start=0, words=True):
    """orb, microphone, network, and words: speech. For that the model has to come from the card, which takes a minute or more here"""
    if words: pi.wait_for(lambda: "is ready" in pi.serial()[start:], 400, "speech model")
    net()
    s = pi.state(); a = s["screen"]["frames"]; m = s["mic"]["frames"]; time.sleep(2); s = pi.state()
    say(f"{tag}: version {s['version']} up {s['up']} s, orb {s['screen']['fps']} fps, {s['screen']['frames']-a} new pictures, mic {s['mic']['name']!r} {s['mic']['frames']-m} new frames, update {s['update']}")
    moves = s["screen"]["frames"] > a and s["mic"]["frames"] > m
    before = s["speech"]["phrases"]; end = time.time() + 300 * words; text = ""
    if words: pi.say(str(lab / "test/moon.wav"))
    while time.time() < end and not text:                # only what was said now: an older sentence says nothing about this moment
        q = "".join(x for x in re.split(r"(?m)^(?=\d+: )", pi.ask("said", 60)) if (n := re.match(r"\d+", x)) and int(n[0]) > before)
        text = q if any("\u0e00" <= c <= "\u0e7f" for c in q) else ""; time.sleep(.5)
    r = ssh("net"); wrote = f", and it writes down: {text.strip() or 'NOTHING'}" if words else ""
    tell(moves and (text or not words) and not r[0], f"{tag}: version {s['version']}, the orb moves, the microphone hears, ssh answers ({r[1].splitlines()[0] if r[1] else r}){wrote}")
def begin(**k):
    pi.rm(); pi.new("--board", board, *k.get("hat", ("--hat", "2") if board == "3a+" else ()))
    pi.inside("ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "updater", "-f", "/pi/update-key")
    pi.settings(f"update_key = {(pi.RUN / 'update-key.pub').read_text().strip()}")
    pi.power_on(); pi.wait_for(lambda: pi.PROMPT in pi.serial(), 60, "shell"); wait_version(VERSION)
    if k.get("nomic", board == "3a+"): pi.qmp("device_del", id="mic"); time.sleep(1)
def back_alone(what, seconds):
    """the system from the card starts again, and nobody has touched the power switch"""
    t = time.time(); s = None
    while time.time() - t < seconds:                     # the old one may still answer before it leaves: the new start has a smaller "up"
        try: s = state()
        except (Exception, SystemExit): s = None
        if s and s["version"] == VERSION and s["up"] < time.time() - t + 1: break
        time.sleep(1); s = None
    return tell(s and not s["update"]["tried"], f"{what}: " + (f"{time.time() - t:.0f} s later version {VERSION} is there again by itself, up {s['up']} s" if s else f"nobody is there after {seconds} s"))
def log(): print(pi.ask("log", 60))
def card(): return pi.inside("mdir", "-i", "/pi/card.img@@4M", "::", check=False).stdout
def on_card(name):
    r = subprocess.run(["docker", "exec", "-u", pi.ME, NAME, "mtype", "-i", "/pi/card.img@@4M", f"::{name}"], capture_output=True)
    return r.stdout
def sha(b): return hashlib.sha256(b).hexdigest()[:12]

# ---- the power goes off in the middle of "keep". The emulator writes down each write to the card, in order: so every moment can be looked at
import struct, shutil
def logged_power_on():
    script = (lab / "tools/power-on.sh").read_text(); a = "-drive if=sd,format=raw,file=card.img"; assert a in script
    (pi.RUN / "writes.log").write_bytes(b""); (pi.RUN / "power-on.sh").write_text(script.replace(a, "-drive if=sd,driver=blklogwrites,file.driver=file,file.filename=card.img,log.driver=file,log.filename=writes.log")); os.chmod(pi.RUN / "power-on.sh", 0o755)
    import json; pi.inside("/pi/power-on.sh", pi.BOARD, *json.loads((pi.RUN / "options").read_text()), detach=True)
    while not pi.powered(): time.sleep(.05)
def writes():
    b = (pi.RUN / "writes.log").read_bytes(); n, size = struct.unpack_from("<QI", b, 16); at, out = size, []
    for _ in range(n):
        sector, count, flags, _ = struct.unpack_from("<4Q", b, at); at += size; data = b"" if flags & 4 else b[at:at + count * size]; at += len(data); out.append((sector, data))
    return [w for w in out if w[1]]
class Fat:                                              # reads a card as the firmware does, by itself
    def __init__(self, b):
        self.b = b; p = 4 << 20; bps, self.spc, res, fats = struct.unpack_from("<HBHB", b, p + 11); f, = struct.unpack_from("<I", b, p + 36); self.root, = struct.unpack_from("<I", b, p + 44)
        assert bps == 512; self.fat = p + res * 512; self.data = self.fat + fats * f * 512
    def chain(self, c, most=10**6):
        out = []
        while 2 <= c < 0x0ffffff8 and len(out) < most: out.append(c); c, = struct.unpack_from("<I", self.b, self.fat + 4 * c); c &= 0x0fffffff
        return out
    def read(self, c, n):
        out = bytearray()
        for k in self.chain(c, n // (self.spc * 512) + 1): at = self.data + (k - 2) * self.spc * 512; out += self.b[at:at + self.spc * 512]
        return bytes(out[:n])
    def folder(self):
        raw = b"".join(bytes(self.b[self.data + (k - 2) * self.spc * 512:][:self.spc * 512]) for k in self.chain(self.root)); out, long = {}, ""
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0: break
            if e[0] == 0xe5: long = ""; continue
            if e[11] == 15: long = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16le").split("\0")[0] + long; continue
            hi, = struct.unpack_from("<H", e, 20); lo, n = struct.unpack_from("<HI", e, 26); short = e[:8].decode("latin1").rstrip() + "." + e[8:11].decode("latin1").rstrip()
            out[(long or short).lower()] = (hi << 16 | lo, n); long = ""
        return out

if __name__ == "__main__":
    try:
        begin(); "quick" in parts or works("from the card")
        if "speed" in parts:                                 # the card may not get slower with each new system
            start = 0
            for n in range(1, 4):
                pi.wait_for(lambda: "helps it" in pi.serial()[start:], 400, "speech model"); print([l for l in pi.ask("log").splitlines() if "bin" in l], open("/proc/loadavg").read().split()[0])
                if n < 3: net(); v, new = other(n); start = len(pi.serial()); assert not try_it(new)[0]; wait_version(v)
            pi.power_off(); awake()
        if "refuse" in parts:
            awake(); v, new = other(1); up = pi.state()["up"]
            def refused(what, r, *words): tell(r[0] == 1 and any(w in r[1] for w in words), f"{what}: exit {r[0]}, {r[1]}")
            refused("a file that is cut off", try_it(new[:1000000], hashlib.sha256(new).hexdigest()), "refused")
            refused("a wrong checksum", try_it(new, "0" * 64), "refused")
            refused("no checksum", ssh("try", data=new), "SHA256"); refused("one that is none", ssh("try", "xyz", data=new), "SHA256")
            refused("no kernel", try_it(os.urandom(1000000)), "refused"); refused("an empty file", try_it(b""), "refused")
            refused("a file that is too long", try_it(new + bytes(9 << 20)), "refused", "memory")
            refused("the kernel for the other board", try_it((pi.WORK / "out" / ("kernel8.img" if board == "4" else "kernel8-rpi4.img")).read_bytes()), "refused")
            only = "this is only for somebody who comes with ssh and with the key of update_key"
            for command in (("try", hashlib.sha256(new).hexdigest()), ("keep",), ("back",)):
                refused(f"\"{command[0]}\" with the ordinary key", ssh(*command, key="ssh-key", data=new if len(command) > 1 else b""), only)
                a = pi.ask(" ".join(command)); tell(only in a, f"\"{command[0]}\" at the serial port: {a}")
            pi.inside("ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", "/pi/strange"); r = try_it(new, key="strange"); tell(r[0] == 255 and "denied" in r[1], f"a strange key: exit {r[0]}, {r[1]}")
            refused("\"keep\" without a try", ssh("keep"), "came from the card"); refused("\"back\" without one before", ssh("back"), "did not work")
            c = pi.ssh_command(address, "try", hashlib.sha256(new).hexdigest(), key="update-key")
            p = subprocess.Popen(["docker", "exec", "-i", "-u", pi.ME, NAME, *c], stdin=subprocess.PIPE); p.stdin.write(new[:500000]); p.stdin.flush(); time.sleep(3); pi.inside("pkill", "-9", "-x", "ssh", check=False); p.wait()
            time.sleep(2); s = pi.state(); tell(s["version"] == VERSION and s["up"] > up and not s["update"]["tried"], f"the connection breaks in the middle of a file: still version {s['version']}, up {s['up']} s, as before all that")
            works("after all that")
        if "tries" in parts:
            awake()
            for n in range(1, 4):
                v, new = other(n); start = len(pi.serial()); r = try_it(new); assert r[0] == 0, r
                t = time.time(); s = wait_version(v); tell(s["update"] == {"tried": True, "kept": False}, f"try {n}: version {v} answers {time.time()-t:.1f} s later, up {s['up']} s"); works(f"try {n}", start, n == 3)          # the third system in a row: if that one can write, so can the others
            log(); pi.picture("seen.png"); shutil.copy(pi.RUN / "seen.png", W / "tried.png")
            pi.power_off(); same = on_card(base + ".img") == image and not on_card(base + ".old"); pi.power_on(); s = wait_version(VERSION); tell(same, f"nothing of it is on the card, and after the power switch it is version {s['version']} again")
        if "keep" in parts:
            awake(); v, new = other(7); start = len(pi.serial()); assert not try_it(new)[0]; wait_version(v); net()
            a, b = ssh("keep"), ssh("back"); tell(a[0] == 1 and "not yet" in a[1] and b[0] == 1 and "still has the old one" in b[1], f"at once: \"keep\" says {a[1]}, \"back\" says {b[1]}")
            pi.wait_for(lambda: pi.state()["up"] > 64, 90, "end of the first minute"); t = time.time(); a = ssh("keep"); t = time.time() - t; b = ssh("keep")
            tell(not a[0] and not b[0] and "already" in b[1], f"after a minute \"keep\" says, in {t:.1f} s: {a[1]}; and again: {b[1]}"); print(card())
            log(); pi.power_off(); tell(on_card(base + ".img") == new and on_card(base + ".old") == image, f"on the card {base}.img is the new one and {base}.old the one before, byte by byte")
            pi.power_on(); s = wait_version(v); net(); tell(True, f"after the power switch: version {s['version']}")
            r = ssh("back"); pi.power_off(); pi.power_on(); s = wait_version(VERSION); pi.power_off(); tell(not r[0] and on_card(base + ".img") == image and on_card(base + ".old") == new, f"\"back\": {r[1]}; then version {s['version']} starts, and the card has both, byte by byte"); print(card())
        if "script" in parts:
            awake(); v, new = other(9); net(); (W / "kernel-new.img").write_bytes(new)
            env = {**os.environ, "SSH": f"docker exec -i -u {pi.ME} {NAME} " + " ".join(pi.ssh_command("X", key="update-key", options=("-o", "LogLevel=ERROR"))[:-1])}
            (W / "kernel-cut.img").write_bytes(new[:900000])
            for f, more in (("kernel-cut.img", {"WAIT": "20"}), ("kernel-new.img", {})):
                r = subprocess.run([str(lab / "tools/update.sh"), address, str(W / f)], env={**env, **more}, capture_output=True, text=True); say(f"update.sh {f}: exit {r.returncode}\n{r.stdout}{r.stderr}")
                cut = "cut" in f; (W / f).unlink(); s = wait_version(VERSION if cut else v)
                tell(bool(r.returncode) == cut, f"tools/update.sh with {'a kernel that is cut off' if cut else 'a new kernel'}: exit {r.returncode}, {(r.stdout + r.stderr).strip().splitlines()[-1]}; now it is version {s['version']}")
            pi.power_off(); pi.power_on(); tell(True, f"after the power switch: version {wait_version(v)['version']}")
        if "hang" in parts:                                  # the watchdog of the chip
            pi.power_off(); begin(); net(); v, new = other(8); r = try_it(new[:8] + struct.pack("<I", 0x14000000) + new[12:]); assert not r[0], r             # "b ."
            back_alone("a new system that hangs in its third instruction", 90)
            net(); start = len(pi.serial()); r = try_it(new); assert not r[0], r
            s = wait_version(v); net(); ssh("state"); time.sleep(20); s = pi.state(); tell(s["version"] == v and s["up"] > 20, f"one that runs is not bitten: version {s['version']}, up {s['up']} s")
            try: pi.ask("crash", 5)
            except (Exception, SystemExit): pass
            back_alone("and then it crashes", 90)
        if "alone" in parts:
            awake(); net(); v, new = other(8); r = try_it(new); assert not r[0], r; wait_version(v); back_alone("nobody comes in with the key", 360)
        if "cuts" in parts:
            awake(); pi.power_off(); kernels = {n: other(n) for n in (7, 8)}; whole = {sha(image): "OLD", sha(kernels[7][1]): "V7", sha(kernels[8][1]): "V8", sha(b""): "empty"}; versions = {"OLD": VERSION, "V7": kernels[7][0], "V8": kernels[8][0]}
            names = {base + e: e for e in (".img", ".old", ".new")}
            def look(b): f = Fat(b); d = f.folder(); return f, d, {e: (whole.get(sha(f.read(*d[n])), "PART"), d[n][0]) for n, e in names.items() if n in d}
            boots = []
            for what in ("first keep", "second keep", "back"):
                start_card = pi.RUN / f"before-{len(boots)}.img"; pi.sh("cp", "--sparse=always", pi.RUN / "card.img", start_card); logged_power_on(); time.sleep(3); net()
                if what == "back": say("back:", ssh("back"))
                else:
                    v, new = kernels[7 if what == "first keep" else 8]; r = try_it(new); assert not r[0]; wait_version(v); net(); time.sleep(max(0, 64 - pi.state()["up"])); r = ssh("keep"); say("keep:", r); assert not r[0]
                pi.power_off(); w = writes(); b = bytearray(start_card.read_bytes()); last = None; intact = None
                for k in range(len(w) + 1):
                    if k: sector, data = w[k - 1]; b[sector * 512:sector * 512 + len(data)] = data
                    # What a name means depends on the table of clusters, on the folder, and on the clusters of its own file. Other writes change none of it
                    if k and k < len(w) and sector * 512 >= f.data and not any(f.data + (c - 2) * f.spc * 512 < sector * 512 + len(data) and sector * 512 < f.data + (c - 1) * f.spc * 512 for c in care): continue
                    f, d, now = look(b); care = f.chain(f.root) + [c for n in names if n in d for c in f.chain(d[n][0])]
                    if k in (0, len(w)):
                        rest = {n: sha(f.read(*x)) for n, x in d.items() if n.endswith((".txt", ".bin", ".elf", ".dat"))}
                        intact = intact or rest; assert intact == rest
                    assert now[".img"][0] in versions, (k, now)
                    if now != last: say(f"{what}, after {k} of {len(w)} writes: " + ", ".join(f"{e} {x} at {c}" for e, (x, c) in now.items())); last = now; boots.append((what, k, now, start_card, w[:k]))
                tell(True, f"{what}: power off after each of {len(w)} writes: {base}.img is a whole kernel every time, and all other files are as before"); after = (pi.RUN / "card.img").read_bytes(); assert b == after; del after
            for what, k, now, card_then, done in boots:
                pi.sh("cp", "--sparse=always", card_then, pi.RUN / "card.img")
                with open(pi.RUN / "card.img", "r+b") as c:
                    for sector, data in done: c.seek(sector * 512); c.write(data)
                pi.power_on(); s = wait_version(versions[now[".img"][0]]); net()
                for again in range(10):                     # 255: ssh itself found no way to the Pi. An older card has no ssh.key, so the Pi makes a new one
                    r = ssh("back")
                    if r[0] != 255: break
                    say("  no connection yet:", r[1].strip().splitlines()[-1][:120]); (pi.RUN / "known_hosts").unlink(missing_ok=True); time.sleep(2)
                assert r[0] != 255; pi.power_off(); f, d, then = look((pi.RUN / "card.img").read_bytes())
                say(f"cut in {what} after {k} writes: starts as {now['.img'][0]}, {s['screen']['fps']} fps; back: {r}; then " + ", ".join(f"{e} {x}" for e, (x, c) in then.items()))
                assert ".new" not in then and then[".img"][0] in versions and (".old" not in then or (then[".old"][0] in versions and not set(f.chain(d[base + ".img"][0])) & set(f.chain(d[base + ".old"][0])))); assert r[0] or then[".old"][0] == now[".img"][0]; tell(True, f"cut in {what} after {k} writes: it starts as {now['.img'][0]}, and after \"back\" the card is in order")
    except BaseException as e:
        tell(False, f"it stopped: {e!r}"); print(pi.serial()[-3500:]); print((pi.RUN / "qemu.log").read_text()[-1500:] if (pi.RUN / "qemu.log").exists() else ""); raise
    finally:
        for f in ("serial.log", "qemu.log"):
            if (pi.RUN / f).exists(): shutil.copy(pi.RUN / f, W / f)
        pi.rm()
    print(f"{bad} bad"); sys.exit(bool(bad))
