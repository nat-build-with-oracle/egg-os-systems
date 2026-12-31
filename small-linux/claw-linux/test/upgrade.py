#!/usr/bin/env python3
"""src/upgrade.c on images of cards, on this computer, in the tool box: the power goes off at EACH single write, and every card that this leaves still starts. Then "go" once more ends it.
  upgrade.py CARD.img WORK [I/N]    CARD.img: the old layout. It is not changed. I/N: only the accesses that fail, and of those that are tried each N-th from number I on"""
import gc, hashlib, http.server, os, pathlib, re, shutil, struct, subprocess, sys, threading

image, work = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]); work.mkdir(exist_ok=True); share = sys.argv[3] if len(sys.argv) > 3 else None
new = pathlib.Path("/work/in/new-loader.img"); want, known = pathlib.Path("/lab/tools/LOADER").read_text().split()[::2]
card, program = work / "card.img", work / "upgrade"; bad = 0; S = 512; PART = 8192 * S
subprocess.run(["gcc", "-std=gnu17", "-O1", "-g", "-fsanitize=address,undefined", "-Wall", "-Wextra", "-DTEST", f'-DCARD="{card}"', f'-DLOADER="{new}"', f'-DLOADER_SUM="{want}"', f'-DOLD_LOADER_SUM="{known}"', f'-DCLAW="{work / "claw"}"', f'-DHOLD="{work / "hold"}"', f'-DBROKEN="{work / "broken"}"', "-DO_DIRECT=0", "-I/net-boot/src", "-o", program, "/lab/src/upgrade.c", "/lab/src/card.c", "/net-boot/src/door.c", "/net-boot/src/sha256.c"], check=True)


def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True)
def out(*c, **more): return subprocess.run([str(x) for x in c], capture_output=True, **more)
def run(*args, **env): r = out(program, *args, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", **{k: str(v) for k, v in env.items()}}); return r.returncode, r.stdout.decode(), r.stderr.decode()
def read(name): r = out("mcopy", "-n", "-i", f"{card}@@4M", f"::{name}", "-"); return r.stdout if not r.returncode else None
def go(*claw, **env):                                         # as a person does it: look, and then go for what it has shown
    c, o, e = run("look", *claw); m = re.search("list ([0-9a-f]{64})", o); return run("go", m[1], **env) if m else (c, o, e)
def head():                                                    # all that it may write, and some more; behind that the image has never had anything
    with open(card, "rb") as f: return f.read(80 << 20)
def fresh(change=None):
    shutil.copy(image, card); os.truncate(card, 512 << 20)
    if change: change()
def poke(at, data):
    with open(card, "r+b") as f: f.seek(at); f.write(data)
def every(): return sorted(l[2:] for l in out("mdir", "-b", "-/", "-i", f"{card}@@4M", "::").stdout.decode().splitlines())


def tables():                                                  # what is wrong in the FAT32: a cluster with two owners, a chain that leads nowhere. And whether both tables are the same
    gc.collect()                                               # the functions below know each other, and keep 60 MB alive
    with open(card, "rb") as f: f.seek(PART); b = f.read(60 << 20)
    res, per, fat_n, root = struct.unpack_from("<H", b, 14)[0], b[13], struct.unpack_from("<I", b, 36)[0], struct.unpack_from("<I", b, 44)[0]; one, data = per * S, (res + 2 * fat_n) * S
    fat = [x & 0x0fffffff for x in struct.unpack_from(f"<{fat_n * 128}I", b, res * S)]; owner, faults = {}, []
    def chain(c, who):
        got = []
        while c < 0x0ffffff8:
            if c < 2 or c >= len(fat) or not fat[c]: faults.append(f"{who} leads to {c}"); break
            if c in owner: faults.append(f"{who} and {owner[c]} both have {c}"); break
            owner[c] = who; got.append(c); c = fat[c]
        return b"".join(b[data + (c - 2) * one:data + (c - 1) * one] for c in got)
    def folder(c, who):
        lines = chain(c, who)
        for i in range(0, len(lines), 32):
            l = lines[i:i + 32]
            if not l[0]:
                if any(lines[k] for k in range(i, len(lines), 32)): faults.append(f"{who} goes on behind its end")
                break
            if l[0] == 0xe5 or l[11] & 8 or l[0] == 0x2e: continue
            first, n, name = struct.unpack_from("<H", l, 20)[0] << 16 | struct.unpack_from("<H", l, 26)[0], struct.unpack_from("<I", l, 28)[0], who + l[:11].decode("latin1")
            if l[11] & 16: folder(first, name + "/")
            elif n and not n <= len(chain(first, name)) < n + one: faults.append(f"{name} has another length")
    folder(root, "/"); return faults, b[res * S:(res + fat_n) * S] == b[(res + fat_n) * S:(res + 2 * fat_n) * S]


fresh(); names = [n for n in every() if not n.endswith("/")]; before = {n: read(n) for n in names}; old = before["/kernel8.img"]; fresh_loader = new.read_bytes(); mbr = head()[:S]
others = {n: b for n, b in before.items() if n != "/kernel8.img"}


def starts(cut):                                               # what the firmware and either loader need: the MBR, and every file as it was, but for kernel8.img, which is one of the two, whole
    with open(card, "rb") as f: is_mbr = f.read(S)
    first = is_mbr[:462] == mbr[:462] and is_mbr[478:] == mbr[478:]; place = is_mbr[462:478]
    k = read("/kernel8.img")
    good = first and k in (old, fresh_loader) and all(read(n) == b for n, b in others.items()) and (place[4] == 0xda if k == fresh_loader else place in (bytes(16), bytes([0, 0xfe, 0xff, 0xff, 0xda, 0xfe, 0xff, 0xff]) + struct.pack("<II", 131072, 548864)))
    for n, b in (("/kernel8.old", old), ("/mbr.old", mbr), ("/claw.txt", claw)):
        if n in others: continue
        if (r := read(n)) is not None and r != b: good = False
    if (faults := tables()[0]): good = False; print("    ", faults[:3])
    if not good: print(f"     after write {cut}: MBR {first}, kernel8.img {'old' if k == old else 'new' if k == fresh_loader else 'NEITHER'}")
    return good, "new" if k == fresh_loader else "old", place != bytes(16)


claw = b"door = http://192.0.2.1:6417/v1\r\ntoken = " + b"t" * 40 + b"\r\nmodel = m\r\n"
class Answer(http.server.BaseHTTPRequestHandler):
    def do_GET(self): self.send_response(200); self.end_headers(); self.wfile.write(claw)
    def log_message(self, *_): pass
server = http.server.HTTPServer(("127.0.0.1", 0), Answer); threading.Thread(target=server.serve_forever, daemon=True).start()
with_claw = ("127.0.0.1", server.server_port, hashlib.sha256(claw).hexdigest())

def silent(i, n_):                                             # the card does not answer at one access: once, and from then on for good. It starts each time, nothing is said that is not so, and go once more ends it
    fresh(); b = head(); m = re.search("list ([0-9a-f]{64})", run("look")[1])[1]; kinds = re.findall(r"access \d+ ([rw])", run("go", m, ACCESSES=1)[2]); wrong, ends = [], {}
    # Some 35000, nearly all of them a sector of a table that is read. All writes, what comes right before and after each, and of the others every 700th
    which = sorted({k + d for k, w in enumerate(kinds, 1) if w == "w" for d in (-1, 0, 1)} | set(range(1, len(kinds) + 1, 700)) | {len(kinds)}); which = [k for k in which if 1 <= k <= len(kinds)]
    for first in which[i::n_]:
        for times in (1, 10 ** 6):
            fresh(); o = ""; p = subprocess.Popen([program, "go", m], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "FAIL": f"{first} {times}"})
            for l in p.stdout:                                 # with a sector that the start needs it tries for ever, as it should: it says so, and only then it is stopped from outside
                o += l
                if times > 1 and "DO NOT RESTART" in l: p.kill()
            p.wait(300); (work / "broken").unlink(missing_ok=True); last = (o.strip().splitlines() or ["nothing"])[-1]; good = starts(f"access {first}, {times} times")[0]
            kind = "done" if "DONE" in last else "nothing written" if "Nothing was written" in last else "goes on trying" if p.returncode == -9 and "DO NOT RESTART" in o else "stopped" if "STOP" in last else "?"; ends[kind] = ends.get(kind, 0) + 1
            if not good or kind == "?" or (kind == "nothing written" and head() != b) or (kind == "done" and read("/kernel8.img") != fresh_loader): wrong.append((first, times, last[-160:]))
            c, o, e = go()
            if c or read("/kernel8.img") != fresh_loader or read("/kernel8.old") != old: wrong.append((first, times, "then: " + o.strip()[-160:]))
    tell(not wrong and ends, f"the card does not answer, share {i + 1} of {n_} of {len(which)} accesses out of {len(kinds)}, with all {kinds.count('w')} writes, once and for good: {ends} {wrong[:4]}")


if share:
    silent(*map(int, share.split("/"))); print(f"{bad} BAD" if bad else "good, this share"); sys.exit(bool(bad))
whole = head(); c, o, e = run("look", *with_claw); tell(not c and "LOOK: ready" in o and head() == whole, "look: " + o.replace("\n", " | ")); tell(all(x not in o + e for x in ("server =", "wifi")), "nothing of boot.txt in what it says")
c, o, e = go(*with_claw, WRITES=1); print("     " + o.replace("\n", "\n     ")); tell(not c and f"DONE: loader {want[:16]}" in o, "go"); tell(starts("the last one") == (True, "new", True), "every file is there and right: " + " ".join(every()))
writes = [tuple(map(int, l.split())) for l in e.splitlines() if l.replace(" ", "").isdigit()]; n = len(writes)
tell(tables() == ([], True), f"no cluster has two owners, both tables are the same")
now = head(); changed = {i for i in range(0, len(now) // S) if now[i * S:i * S + S] != (whole[i * S:i * S + S])}; allowed = {s + i for s, k in writes for i in range(k)}; tell(changed <= allowed, f"{len(changed)} sectors are others than before, all of them written by it in {n} writes")
boot = out("mdir", "-i", f"{card}@@4M", "::boot.txt").stdout; tell(b"boot" in boot.lower(), "boot.txt has its size and date")
subprocess.run(["/net-boot/tools/upgrade-card.sh", card, new], check=False, stdout=(log := open(work / "script.log", "w")), stderr=log, env={**os.environ, "XDG_CACHE_HOME": str(work / "cache")}); o = (work / "script.log").read_text(); tell("ok: kernel8.img " + want[:16] in o, "upgrade-card.sh of net-boot-pi takes it for done: " + o.strip()[-160:]); tell(starts("the script") == (True, "new", True), "and changes nothing that counts")
same = head(); c, o, e = run("look"); tell(not c and "nothing to do" in o and head() == same, "go once more: " + o.splitlines()[-1])

turns, wrong = [], 0
for cut in range(1, n + 1):                                    # where the switch from old to new comes, and that it never goes back
    fresh(); c, o, e = go(*with_claw, CUT=cut); good, which, place = starts(cut); wrong += not good or c != 99; turns.append(which + ("+place" if place else ""))
    c, o, e = go(*with_claw)
    if c or starts(f"{cut} and go again") != (True, "new", True) or (read("/kernel8.old") != old) or (read("/mbr.old") != mbr) or read("/claw.txt") != claw: wrong += 1; print(f"     cut {cut}, then go again: {o.strip()[-200:]}")
tell(not wrong, f"the power off at each of the {n} writes: the card starts each time, and go once more ends it"); tell(turns == sorted(turns, key=["old", "old+place", "new+place"].index) and turns.count("old+place") == 1, f"the old loader {turns.count('old')} times, once with the partition already; the last cut hits the switch itself")

def root():                                                    # where the lines of the root are, one sector for each cluster as in our cards
    with open(card, "rb") as f: f.seek(PART); b = f.read(60 << 20)
    res, fat_n, c = struct.unpack_from("<H", b, 14)[0], struct.unpack_from("<I", b, 36)[0], struct.unpack_from("<I", b, 44)[0]; at = []
    while c < 0x0ffffff8: at += [PART + (res + 2 * fat_n + c - 2) * S + 32 * i for i in range(16)]; c = struct.unpack_from("<I", b, res * S + 4 * c)[0] & 0x0fffffff
    return at, PART + res * S, fat_n * S
def lines(free): spare = [a for a in root()[0][:16] if head()[a] in (0, 0xe5)]; [poke(a, b"FILL%04d  X" % i + b"\x20" + bytes(20)) for i, a in enumerate(spare[:len(spare) - free])]
def chain_of(name): b = head(); at = next(a for a in root()[0] if b[a:a + 11] == name); return struct.unpack_from("<H", b, at + 26)[0]
def fat(c, value, which=(0, 1)): _, at, n = root(); [poke(at + w * n + 4 * c, struct.pack("<I", value)) for w in which]
def pieces():
    at, start, n = root(); used = head()[start:start + n]
    for s_ in range(n // S):
        if not any(used[s_ * S:s_ * S + S]) and s_ % 8 == 0: fat(s_ * 128 + 5, 0x0fffffff)
def stops(what, change, words, args=(), order=None):
    fresh(change); b = head(); c, o, e = run(*order) if order else run("look", *args); tell(c == 1 and words in o and "Nothing was written" in o and head() == b, f"{what}: {o.strip().splitlines()[-1]}")
stops("another card", lambda: poke(440, b"\1\2\3\4"), "another card"); stops("no MBR", lambda: poke(510, b"\0\0"), "another card")
stops("another first partition", lambda: poke(458, struct.pack("<I", 1 << 20)), "first partition is another one"); stops("something behind it", lambda: poke(478, b"\0\0\0\0\x83\0\0\0" + struct.pack("<II", 700000, 1000)), "other partitions")
stops("a small card", lambda: os.truncate(card, 300 << 20), "smaller than 332 MB"); stops("no FAT32", lambda: poke(PART + 510, b"\0\0"), "no FAT32"); stops("no boot.txt", lambda: out("mdel", "-i", f"{card}@@4M", "::boot.txt"), "no boot.txt")
stops("a kernel8.img of somebody else", lambda: out("mcopy", "-o", "-i", f"{card}@@4M", "-", "::kernel8.img", input=b"x" * 5000), "another loader than the one I know"); stops("another kernel8.old", lambda: out("mcopy", "-o", "-i", f"{card}@@4M", "-", "::kernel8.old", input=b"x" * 5000), "kernel8.old already")
stops("claw.txt is another one", None, "is not the one of the order", (*with_claw[:2], "0" * 64)); stops("nobody has claw.txt", None, "does not answer", ("127.0.0.1", 1, "0" * 64))
stops("no free line beside kernel8.img", lambda: lines(0), "no free line"); stops("one free line only", lambda: lines(1), "no free line for mbr.old"); stops("two, and a claw.txt", lambda: lines(2), "no free line for claw.txt", with_claw)
stops("two tables that differ", lambda: fat(chain_of(b"BOOTCODEBIN"), 0x0fffffff, (1,)), "two tables differ"); stops("a chain that ends too early", lambda: fat(chain_of(b"START   ELF"), 0x0fffffff), "chain of another length"); stops("a chain that leads into another file", lambda: fat(chain_of(b"START   ELF"), chain_of(b"BOOTCODEBIN")), "broken chain")
stops("free room only in pieces", pieces, "no room"); stops("a list that nobody has seen", None, "another one than that of the order", order=("go", "0" * 64)); stops("go without a list", None, "upgrade look", order=("go",))
fresh(); m = re.search("list ([0-9a-f]{64})", run("look")[1])[1]; poke(100, b"\x55"); b = head(); c, o, e = run("go", m); tell(c == 1 and "another one" in o and head() == b, "the card is another one since look: " + o.strip())
fresh(lambda: lines(2)); c, o, e = go(); tell(not c and "DONE" in o and starts("two lines")[0], "two free lines are enough without claw.txt")
fresh(); go(); c, o, e = go(*with_claw); tell(not c and "DONE" in o and starts("claw later") == (True, "new", True) and read("/claw.txt") == claw, "claw.txt afterwards, on a card that is done")
def deleted(): out("mdel", "-i", f"{card}@@4M", next("::" + n[1:] for n in names if n.upper().endswith("COPYING.TXT")))
kept = dict(others); others = {n: b for n, b in others.items() if not n.upper().endswith("COPYING.TXT")}
fresh(deleted); c, o, e = go(*with_claw); tell(not c and "DONE" in o and starts("a deleted line") == (True, "new", True), "a line was deleted before that of boot.txt, and kernel8.old goes in there: " + o.strip().splitlines()[-1]); others = kept
def last_place(): spare = [a for a in root()[0][:16] if head()[a] in (0, 0xe5)]; [poke(a, b"FILL%04d  X" % i + b"\x20" + bytes(20)) for i, a in enumerate(spare[:-1])]
def longer(byte):                                              # the root gets a second cluster, which begins with this
    at, start, n = root(); b = head(); free = next(c for c in range(20000, 30000) if not any(b[start + 4 * c:start + 4 * c + 4])); first = struct.unpack_from("<I", b, PART + 44)[0]
    fat(first, free), fat(free, 0x0fffffff); poke(root()[0][16], byte + b"LD  DUST" + b"\0" * 23)
def dust(): last_place(); longer(b"O")
def clean(): longer(b"\0")
stops("the end of the folder would move to where old bytes lie", dust, "no free line")
fresh(clean); c, o, e = go(*with_claw); tell(not c and "DONE" in o and starts("a longer root") == (True, "new", True), "the end of the folder moves into the next cluster: " + o.strip().splitlines()[-1])
fresh(); root_at = next(a for a in root()[0] if head()[a:a + 11] == b"KERNEL8 IMG") // S
for name, where in (("the MBR", 0), ("the sector of the switch", root_at)):
    fresh(); c, o, e = go(SPOIL=f"{where} 3"); tell(not c and "DONE" in o and starts(name) == (True, "new", True), f"the card spoils {name} three times and says yes: written again, " + o.strip().splitlines()[-1])
    fresh(); c, o, e = go(SPOIL=f"{where} 8"); tell(c == 1 and "The old state is there" in o and starts(name)[:2] == (True, "old"), f"eight times: the old one is put back, " + o.strip().splitlines()[-1])
    fresh(); c, o, e = go(SPOIL=f"{where} 18"); tell(c == 1 and "DO NOT RESTART" in o and "mended" in o and starts(name)[:2] == (True, "old") and not (work / "broken").exists(), f"18 times: it says so and goes on trying, " + " | ".join(o.strip().splitlines()[-2:]))
print(f"{bad} BAD" if bad else "all good, on images"); sys.exit(bool(bad))
