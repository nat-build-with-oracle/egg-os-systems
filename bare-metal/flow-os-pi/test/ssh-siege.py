#!/usr/bin/env python3
"""A siege of an emulated Pi that has ssh switched on: longer and ruder than the part "ssh" of ./prove. Takes a quarter of an hour.

  ssh-siege.py [--board 3a+] [PART ...]      strangers printers cut reboot hear key; all of them if none is named

It starts a Pi of its own, with the card image from ./build. RPI_FLOW_NAME, RPI_FLOW_VIEW and RPI_FLOW_TOOLS as for ./run.
"""
import importlib.machinery, importlib.util, itertools, os, pathlib, random, re, sys, threading, time

PARTS = "strangers printers cut reboot hear key".split()
numbers = itertools.count()                             # the Pi never writes over a recording


def quiet(P, near):                                     # nobody is in, and it works as before
    P.within(200, lambda: P.pi.state()["ssh"]["inside"] == 0)
    return P.client(near, "mem").returncode == 0


def watch(P, near, stop, seen):                         # what everybody else gets from the Pi meanwhile
    while not stop.is_set():
        start = time.time()
        s = P.seen(near)
        seen.append((time.time() - start, s.get("ssh", {}).get("inside")) if s else None)
        stop.wait(0.5)


def under(P, near, what):
    """Runs what() and records noise beside it. Says whether the page, the shell at the serial port, the picture and the microphone went on."""
    stop, seen, sent, name = threading.Event(), [], P.noise(8, random.randrange(1 << 30)), f"siege{next(numbers)}.wav"
    fps, start = P.frames(), time.time()
    with P.during(watch, P, near, stop, seen):
        with P.during(what, seen) as did, P.during(P.pi.ask, f"record 11 {name}", 90) as shell:
            time.sleep(1)
            P.pi.play(sent)
        stop.set()
    good, why = P.fast_enough((P.frames() - fps) / (time.time() - start))
    lost = seen.count(None)
    P.check(good and not lost and isinstance(shell.result, str),
            f"meanwhile {len(seen) - lost} of {len(seen)} pages come, each in at most {max([s[0] for s in seen if s] or [0]):.1f} s, the serial shell answers, the picture goes on{why}")
    _, got = P.recording(name)
    at = got.find(sent[:4000])
    P.check(at >= 0 and got[at:at + len(sent)] == sent, "a recording of 8 s of noise is right, bit for bit")
    return did.result


def strangers(P, line, near):
    before = P.free()
    tasks = len(P.pi.ask("ps").splitlines())

    def flood(last): return P.pi.inside("python3", "-I", "/lab/test/ssh-strangers.py", line, near, "60", "30", str(last), user="root").stdout.strip()

    def three(_):
        with P.during(flood, 97) as a, P.during(flood, 98) as b, P.during(flood, 99) as c:
            time.sleep(5)
            tries = []
            for _ in range(10):
                start, r = time.time(), P.client(near, "mem", options=("-o", "ConnectTimeout=10"))
                tries.append("" if not r.returncode else f"{time.time() - start:.1f} s: {r.stderr.strip()}")
        return [a.result, b.result, c.result], tries
    opened, tries = under(P, near, three)
    P.check(all(re.match(r"\d+ ", str(o)) and int(o.split()[0]) > 40 for o in opened), f"three strangers for 60 s, each from an address of its own: {opened} (opened, refused)")
    P.check(tries.count("") >= 9, f"and who has a key gets in {tries.count('')} of 10 times {[t for t in tries if t] or ''}")
    P.memory_back(before, 2)
    P.check(len(P.pi.ask("ps").splitlines()) <= tasks + 1, f"tasks before and after: {tasks}, {len(P.pi.ask('ps').splitlines())}")


def printers(P, line, near):
    before, text = P.free(), (P.LAB / "LICENCES.md").read_text()

    def eight(seen):
        out = [None] * 8

        def one(i): out[i] = P.client(near, typed="cat LICENCES.txt\nstate\n" * 25, options=("-o", "RekeyLimit=64K") if i % 2 else ())
        them = [threading.Thread(target=one, args=(i,)) for i in range(8)]
        [t.start() for t in them]
        more = None
        while any(t.is_alive() for t in them):
            if more is None and seen and seen[-1] and seen[-1][1] == 8:
                more = P.client(near, "mem").returncode
            time.sleep(0.2)
        return out, more
    out, more = under(P, near, eight)
    good = [r is not None and r.returncode == 0 and r.stdout.count(text) == 25 and r.stdout.count('"system":"rpi-flow-baremetal"') == 25 for r in out]
    P.check(all(good), f"eight logins print at the same time, half of them with new keys all the time: {sum(good)} of 8 get every byte, {sum(len(r.stdout) for r in out) // 1000} KB together")
    P.check(more != 0, f"a ninth, while eight are in: {'finds no place' if more else 'nobody saw eight at once'}" if more != 0 else "a ninth came in")
    P.memory_back(before, 2)


def cut(P, line, near):                                 # the network goes away and comes back
    pi = P.pi
    for name, _, address in P.networks():
        def up(there):
            pi.qmp("qom-set", path=pi.AIR, property="up", value=there) if name == "air" else pi.qmp("set_link", name="cable", up=there)
        before = P.free()
        s = P.Session(address)
        s.sees("flow> ")
        s.type("log\r" * 60)
        up(False)
        time.sleep(20)
        up(True)
        r = P.within(P.JOIN, lambda: P.client(address, "mem", options=("-o", "ConnectTimeout=5")).returncode == 0)
        P.check(bool(r[0]), f"{name}: gone for 20 s in the middle of a long answer; the next login works {r[1]} s after it is back")
        s.type("gain 5\r")
        print(f"       ssh-siege  the one who was logged in {'goes on' if s.sees('5 dB', 30) else 'was cut off'}")
        s.type("gain 0\r")
        up(False)                                       # and this time it does not come back before the Pi gives up
        r = P.within(400, lambda: pi.state()["ssh"]["inside"] == 0)
        P.check(bool(r[0]), f"{name}: gone for good: the Pi sends them away after {r[1]} s")
        s.signal("KILL")
        up(True)
        r = P.within(P.JOIN, lambda: P.client(address, "mem", options=("-o", "ConnectTimeout=5")).returncode == 0)
        P.check(bool(r[0]), f"{name}: and is back again: a login works after {r[1]} s")
        P.memory_back(before, 2)
        pi.ask("gain 0")


def reboot(P, line, near):
    pi = P.pi
    them = [P.Session(near) for _ in range(3)]
    ins = all(s.sees("flow> ", 30) for s in them)
    them[1].type("log\r" * 100)
    starts, start = pi.serial().count("started on"), time.time()
    them[2].type("reboot\r")
    ends = [None] * 3
    while None in ends and time.time() < start + 30:
        ends = [e or (round(time.time() - start, 1) if s.p.poll() is not None else None) for s, e in zip(them, ends)]
        time.sleep(0.05)
    P.check(ins and None not in ends, f"three are in, one prints, the third says \"reboot\": all three are told and end after {ends} s")
    pi.wait_for(lambda: pi.serial().count("started on") > starts, 60, "restart")
    P.ready()
    pi.wait_for(lambda: P.seen(near), P.JOIN, "network")
    P.check(quiet(P, near), "it is back, and a login works")


def hear(P, line, near):                                # a file that is being heard, and whoever waits for it vanishes
    pi = P.pi
    if "ears.bin" not in P.model():
        return print("       ssh-siege  hear: not tried, there is no model on the card")
    with P.during(pi.ask, "record 8 words.wav", 60):
        time.sleep(0.5)
        pi.say(str(P.LAB / "test/moon.wav"))
    P.settled()                                             # the model takes a part of the memory when it comes
    before = P.free()
    s = P.Session(near)
    s.sees("flow> ")
    s.type("hear words.wav\r")
    time.sleep(3)
    s.signal("KILL")
    r = P.within(60, lambda: pi.state()["ssh"]["inside"] == 0)
    with P.during(pi.ask, "hear words.wav", 600) as asks:
        time.sleep(3)
        r2 = P.client(near, "speech off")
    P.check(bool(r[0]) and "another file" not in str(asks.result), f"whoever waits for \"hear\" vanishes: gone after {r[1]} s, and the next one may ask: {str(asks.result).strip()[:90]!r}")
    P.check(r2.returncode == 0 and P.client(near, "speech on").returncode == 0, "\"speech off\" and \"speech on\" over ssh")
    P.memory_back(before, 3)


def key(P, line, near):                                 # the Pi's own key on the card
    pi = P.pi

    def card(*steps): pi.inside("bash", "-c", "set -e; " + "; ".join(steps))
    gone = "for f in ssh.key ssh.key.new; do mdel -i /pi/card.img@@4M ::$f 2> /dev/null || true; done"

    def comes():                                        # on, until ssh is ready. What the log says about it
        pi.power_on()
        P.ready()
        pi.wait_for(lambda: re.search(r"ssh: (on|off)", pi.serial()), P.JOIN, "ssh")
        pi.wait_for(lambda: P.seen(near), P.JOIN, "network")
        return [l.split("] ", 1)[-1] for l in pi.serial().splitlines() if "ssh: " in l and "{" not in l]

    def login():
        pi.inside("rm", "-f", "/pi/known_hosts")
        return P.client(near, "mem").returncode == 0
    pi.power_off()
    for name, make in (("empty", ": > /pi/k"), ("of 200 KB", "head -c 200000 /dev/zero > /pi/k"), ("full of zeros", "head -c 400 /dev/zero > /pi/k")):
        card(gone, make, "mcopy -i /pi/card.img@@4M /pi/k ::ssh.key", "cp /pi/k /pi/k2", "mcopy -i /pi/card.img@@4M /pi/k2 ::ssh.key.new")
        said = comes()
        told = any("broken" in l for l in said) or name == "empty"
        P.check(told and any("ssh: on" in l for l in said) and login(), f"a key file that is {name}: {said[0] if said else said}")
        pi.power_off()
    card(gone, "n=0; for size in 4000000 256000 16000 1; do head -c $size /dev/zero > /pi/f; while mcopy -i /pi/card.img@@4M /pi/f ::full$n 2> /dev/null; do n=$((n+1)); done; done")
    said = comes()
    P.check(login(), f"a full card, and no key on it: a login works all the same. The log: {said[:3]}")
    pi.power_off()
    card("mdel -i /pi/card.img@@4M '::full*'", gone)
    start = time.time()
    comes()
    usual, bad = time.time() - start, []
    pi.power_off()
    for n in range(12):                                 # somebody pulls the plug while it is written for the first time
        card(gone)
        pi.power_on()
        end = time.time() + 60
        while "ssh" not in pi.serial() and not re.search(r"address 10\.0|is 10\.0", pi.serial()) and time.time() < end:
            time.sleep(0.01)
        time.sleep(random.uniform(0, 0.25))
        pi.power_off()
        said = comes()
        if not (any("ssh: on" in l for l in said) and login()):
            bad.append(said)
        pi.power_off()
    P.check(not bad, f"12 times off while the key is written for the first time: a login works after the next start {12 - len(bad)} times {bad[:1] or ''}")
    pi.power_on()


if __name__ == "__main__":
    wanted = sys.argv[1:]
    if wanted[:1] == ["--board"]:
        os.environ["RPI_FLOW_BOARD"], wanted = wanted[1], wanted[2:]
    if set(wanted) - set(PARTS):
        sys.exit(__doc__)
    lab = pathlib.Path(__file__).resolve().parent.parent
    loader = importlib.machinery.SourceFileLoader("prove", str(lab / "prove"))
    P = importlib.util.module_from_spec(importlib.util.spec_from_loader("prove", loader))
    sys.dont_write_bytecode = True
    loader.exec_module(P)
    P.pi, P.part = P.load(), "siege"
    P.PROOF = P.pi.WORK / "proof"
    P.PROOF.mkdir(parents=True, exist_ok=True)
    P.pi.new()
    try:
        P.pi.power_on()
        P.ready()
        (_, line, near), start = P.networks()[0], time.time()
        P.pi.wait_for(lambda: P.seen(near), P.JOIN, "network")
        P.settled()                                     # the model takes a part of the memory when it comes
        for p in wanted or PARTS:
            globals()[p](P, line, near)
        print(f"{'FAILED' if P.failed else 'all passed'}, {time.time() - start:.0f} s")
    finally:
        P.pi.rm()
    sys.exit(bool(P.failed))
