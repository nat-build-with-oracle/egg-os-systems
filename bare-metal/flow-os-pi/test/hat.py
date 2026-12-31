#!/usr/bin/env python3
"""The ReSpeaker 2-Mics HAT on the pins of an emulated Pi, both versions: found, heard, button and lights, and every sample in its place.

  hat.py [1] [2] [long] [PART ...]      these versions of the board, or both, and only these parts:
                                        sound crystal lights change restart turns others

"./prove hat" does all of it in the short form. "long" takes a minute of sound instead of 10 seconds, and 50 changes of the microphone
instead of 10.

What goes into the two microphones is known, and so is what the sound chip and our driver make of it. So what the Pi hears is compared
sample by sample: one that is lost, that comes twice or that has come to the wrong side cannot hide. It also counts what the chip gives,
against the Pi's own clock, and lets its crystal run too fast and too slow, as real ones do.
"""
import array, math, os, random, re, shutil, socket, sys, time

NAMES = {1: "ReSpeaker 2-Mics Pi HAT V1 (WM8960)", 2: "ReSpeaker 2-Mics Pi HAT V2.0 (TLV320AIC3104)"}


# ---- what the Pi must have for the samples that go in

def sound(version, seconds, seed):                              # left always odd, right always even: no frame has the same on both sides
    r, most = random.Random(seed), {1: 125, 2: 500}[version]    # half of the loudest: the converter is full there, after 41 dB or 28
    a = array.array("h")
    for _ in range(int(48000 * seconds)):
        a.append(2 * r.randrange(-most, most) + 1)
        a.append(2 * r.randrange(-most, most + 1))
    return a.tobytes()


def wanted(version, samples):
    """The gain and the high pass that hat.cpp gives the chip, in the 24 bits that it sends, and then the 16 bits that the Pi keeps."""
    def bits(v, n): return max(-(1 << n - 1), min((1 << n - 1) - 1, v))
    out = array.array("h", samples)
    for side in (0, 1):
        got, before, was = array.array("h", bytes(len(samples) // 2)), 0.0, 0.0
        if version == 1:                                        # WM8960: PGA 12 dB, boost 29 dB, its own high pass at 3.7 Hz (p. 24)
            factor, high = 10 ** (41 / 20) * 256, 1 - 2 * math.pi * 3.7 / 48000
            for i, s in enumerate(out[side::2]):
                v = bits(math.floor(s * factor), 24)
                was, before = high * (was + v - before), v
                got[i] = min((bits(round(was), 24) + 128) >> 8, 32767)
        else:                                                   # TLV320AIC3104: PGA 28 dB, and the 20 Hz of our own high pass (p. 29)
            factor, n, d = 10 ** (28 / 20), 32725 / 32768, 32682 / 32768
            for i, s in enumerate(out[side::2]):
                v = bits(math.floor(s / 32768 * factor * 8388608), 24) / 8388608
                was, before = n * v + -n * before + d * was, v
                got[i] = min((bits(math.floor(was * 8388608), 24) + 128) >> 8, 32767)
        out[side::2] = got
    return out.tobytes()


def difference(version, sent, got):                             # "" if every sample is there, one after the other
    want, i = wanted(version, sent), 0
    while i < len(got) and got[i:i + 4] == b"\0\0\0\0":         # silence comes before it, exactly 0
        i += 4
    if not i or i >= len(got):
        return "there is nothing but silence" if i else "the recording began after the sound: this computer is too busy"
    have = got[i:i + len(want)]
    if have == want:
        return ""
    if len(have) < len(want):
        return f"it ends {(len(want) - len(have)) // 4} frames too early"
    at = next(i for i in range(0, len(want), 4) if have[i:i + 4] != want[i:i + 4]) // 4
    here = have[4 * (at + 200):4 * (at + 300)]                  # from there on it may only have moved
    moved = [m for m in range(-6000, 6000) if m and here == want[4 * (at + 200 + m):4 * (at + 300 + m)]]
    swapped = b"".join(here[i + 2:i + 4] + here[i:i + 2] for i in range(0, 400, 4)) == want[4 * (at + 200):4 * (at + 300)]
    a, b = (array.array("h", x[4 * at:4 * at + 8]).tolist() for x in (have, want))
    return f"frame {at} is {a[:2]} and must be {b[:2]}" + (f"; from there on it is {-moved[0]:+d} frames away" if moved else
                                                           "; left and right have changed places" if swapped else "")


# ---- what the emulated board counts

class Board:
    def __init__(self, p): self.p = p

    def look(self, name): return self.p.pi.qmp("qom-get", path=self.p.pi.HAT, property=name)

    def set(self, name, value): self.p.pi.qmp("qom-set", path=self.p.pi.HAT, property=name, value=value)

    def counted(self):                                          # frames that the chip has given, and the Pi's own clock, in us
        qmp, at, late = self.p.pi.qmp, {"4": 0xfe003004, "3a+": 0x3f003004}[getattr(self.p.pi, "BOARD", "4")], [0, None]
        qmp("stop")                                             # both at the same moment, however busy this computer is
        try:
            clock = int(qmp("human-monitor-command", **{"command-line": f"xp /1xw {at:#x}"}).split(":")[1], 16)
            while late[-1] != late[-2]:                         # each look brings wires that are late a little further
                late.append(self.look("late"))
            missing = late[-1] * 0.048 * (1 + self.look("drift") / 1e6)         # on the board nothing is late
            return self.look("delivered") + self.look("lost") + missing, clock
        finally:
            qmp("cont")

    def play(self, samples):                                    # as they are; "run say" makes them quieter first
        with self.p.pi.connect("hat.sock") as s:
            s.settimeout(len(samples) / 4 / 48000 * 5 + 30)
            s.sendall(samples)
            s.shutdown(socket.SHUT_WR)
            s.recv(1)                                           # QEMU has taken all of it. What it has not read when we go away, it forgets


class Ring:
    """All that comes to the kernel's ring of samples from now on, read out of the Pi's memory again and again. A file on the SD card would
    make a shorter test, but on a busy computer the emulated card takes less than a microphone gives, and soon the Pi gives up."""
    def __init__(self, p):
        self.p, self.got = p, bytearray()
        kernel = "kernel8-rpi4.elf" if getattr(p.pi, "BOARD", "4") == "4" else "kernel8.elf"
        shutil.copy(next(p.pi.WORK.glob(f"kernel/**/{kernel}")), p.pi.RUN / "kernel.elf")
        names = p.pi.inside("/opt/arm/bin/aarch64-none-elf-nm", "-S", "/pi/kernel.elf").stdout
        def place(name): return [int(n, 16) for n in re.search(rf"^(\w+) (\w+) . {name}$", names, re.M).groups()]
        (self.counter, _), (self.ring, self.size) = place("_ZL7written"), place("_ZL4ring")
        self.at = self.written()
        if not 0 <= p.pi.state()["mic"]["frames"] - self.at < 48000 * 60:
            sys.exit("the kernel on the card is not the one in .work/kernel; run ./build")

    def written(self):                                          # frames since the start of the Pi
        return int(self.p.pi.qmp("human-monitor-command", **{"command-line": f"xp /1xg {self.counter:#x}"}).split(":")[1], 16)

    def read(self):
        end = self.written()
        if 4 * (end - self.at) > self.size - 100000:
            sys.exit("this computer is too busy: the test did not come to the Pi's memory for five seconds")
        while self.at < end:
            first = 4 * self.at % self.size
            size = min(4 * (end - self.at), self.size - first)
            self.p.pi.qmp("pmemsave", val=self.ring + first, size=size, filename="ring")
            self.got += (self.p.pi.RUN / "ring").read_bytes()
            self.at += size // 4
        return len(self.got.lstrip(b"\0")) & ~3                 # so much since the first sound


# ---- the parts

def exact(p, b, version, seconds):                               # a sound of so many seconds, from the microphones into the kernel
    silence = b.look("silence")
    p.within(60, lambda: b.look("silence") - silence > 1.5 * 48000)     # the filter of version 1 still remembers what was before
    sent, ring, quiet = sound(version, seconds, version * 1000 + seconds), Ring(p), []
    lost, before = b.look("lost"), b.look("delivered") - b.look("silence")
    time.sleep(0.2)
    n, us = b.counted()
    with p.during(b.play, sent) as r:
        end = time.time() + seconds * 5 + 30
        while ring.read() < len(sent) and time.time() < end:
            delivered, silence, waiting = (b.look(name) for name in ("delivered", "silence", "waiting"))
            if waiting and delivered - silence > before:         # silence in the middle of the sound: the test was late, and not the Pi
                quiet.append(silence)
            time.sleep(0.05)
        m, then = b.counted()
    wrong, lost = difference(version, sent, bytes(ring.got)), b.look("lost") - lost
    if isinstance(r.result, BaseException):
        wrong += f"; the test could not play it: {r.result!r}"
    if quiet and quiet[-1] != quiet[0]:
        wrong += f"; the test was late, {quiet[-1] - quiet[0]} frames of silence came in between"
    if lost:
        wrong += f"; {lost} frames found the Pi's FIFO full"
    return not wrong, (m - n) * 1e6 / ((then - us) % 2 ** 32), wrong.removeprefix("; ")


def listens(p, seconds=60):                                      # so many seconds later the Pi hears with the HAT; None: never
    r, took = p.within(seconds, lambda: p.pi.state()["mic"]["hat"])
    return took if r else None


PARTS = "sound crystal lights change restart turns others".split()


def both(p, versions=(1, 2), parts=PARTS, long=False):
    b = Board(p)
    for version in versions:
        if set(parts) == {"others"}:
            break
        if p.pi.running():
            p.pi.rm()
        p.on("--hat", str(version), "-global", "respeaker-2mic.buffer=3000")    # so much may this test be late with its sound
        r = p.within(30, lambda: (s := p.pi.state())["hat"]["there"] and s["mic"]["there"] and not s["mic"]["hat"])     # USB of a 3 A+: 4 s
        name = p.pi.state()["hat"]["name"]
        p.check(name == NAMES[version] and bool(r[0]), f"\"{name}\" is found, and the USB microphone comes first")
        p.pi.qmp("device_del", id="mic")
        took = listens(p)
        p.check(took is not None, f"without that one the HAT listens after {took} s")
        p.check(b.look("path").count("dB") == 2, f"the way from the microphones: {b.look('path').replace(chr(10), ', ')}")
        for part, f in (("sound", sound_and_card), ("crystal", crystal), ("lights", lights_and_button), ("change", comes_and_goes),
                        ("restart", restarts), ("turns", by_turns)):
            if part in parts:
                f(p, b, version, long)
        p.check(not b.look("complaints"), f"what the chip complains about: {b.look('complaints') or 'nothing'}")
    if "others" in parts:
        others(p, b, versions[-1])


def sound_and_card(p, b, version, long):
    seconds = 60 if long else 10
    good, rate, wrong = exact(p, b, version, seconds)
    p.check(good, f"{seconds} s of sound: {wrong or f'all {48000 * seconds:,} frames are there, bit for bit, and left is left'}")
    p.check(b.look("rate") == 48000 and abs(rate - 48000) < 1, f"the chip gives {rate:.2f} frames a second, by the Pi's clock")
    sent = sound(version, 1, "card")
    for name in (f"hat{version}.wav", f"hat{version}b.wav", f"hat{version}c.wav"):
        with p.during(p.pi.ask, f"record 4 {name}", 120) as r:
            time.sleep(1.5)
            b.play(sent)
        if "too slow" not in str(r.result):                     # the emulated card, on a busy computer: the Pi says so, and that is right
            break
    kind, got = p.recording(name)
    wrong = difference(version, sent, got) if kind == (2, 2, 48000) else f"the file has {kind}"
    says = f"{wrong}; the Pi says: {r.result}".rstrip() if wrong else "the same is true for what is on the card"
    p.check(not wrong, f"record 4: {says}")


def crystal(p, b, version, long):                                # 0.02 %: 9.6 frames a second
    for ppm in (200, -200):
        b.set("drift", ppm)
        good, rate, wrong = exact(p, b, version, 20 if long else 5)
        p.check(good and abs(rate - 48000 * (1 + ppm / 1e6)) < 2, f"its crystal {abs(ppm)} millionths too "
                f"{'fast' if ppm > 0 else 'slow'}: {rate:.2f} frames a second, {wrong or 'every sample is there'}")
    b.set("drift", 0)


def lights_and_button(p, b, version, long):
    time.sleep(1)
    dark = b.look("lights")
    with p.during(p.pi.play, p.wave_of(440, 3, 0.3), "hat"):
        p.within(3, lambda: b.look("lights") != dark)
        time.sleep(0.5)
        shine = b.look("lights")
    p.check(re.fullmatch(r"(000000/\d+ ?){3}", dark) and shine != dark, f"the lights: \"{dark}\" in silence, \"{shine}\" with a tone")
    voice = [p.pi.state()["look"]["voice"]]
    for down in (True, False, True, False):
        b.set("button", down)
        p.soon(lambda: p.pi.state()["hat"]["button"] == down)
        voice.append(p.pi.state()["look"]["voice"])
    p.check(voice == [False, True, True, False, False], f"its button changes the look, once for each time: {voice}")


def comes_and_goes(p, b, version, long):
    b.play(sound(version, 2.5, "meanwhile"))
    p.soon(lambda: b.look("waiting") < 48000)
    p.plug("mic")                                                # in the middle of that
    r = p.within(60, lambda: (m := p.pi.state()["mic"])["there"] and not m["hat"])
    p.check(bool(r[0]) and p.works("mic"), f"the Go Mic is plugged in while the HAT hears something: it counts after {r[1]} s")
    p.pi.qmp("device_del", id="mic")
    took = listens(p)
    p.soon(lambda: not b.look("waiting"))                        # the rest of it
    good, _, wrong = exact(p, b, version, 3) if took is not None else (False, 0, "it does not")
    p.check(good, f"pulled out again: the HAT listens after {took} s, and {'every sample is there' if good else wrong}")


def orb(p, since):                                              # the system is up again, and the shell answers
    p.within(60, lambda: p.pi.serial().rfind(p.pi.PROMPT) > since)
    p.pi.wait_for(lambda: p.pi.state()["screen"]["frames"], 60, "orb")


def again(p, b, version, how):                                   # no Go Mic this time: the HAT is the only one
    n = len(p.pi.serial())
    if how == "reboot":
        with p.pi.connect("serial.sock") as port:
            port.sendall(b"reboot\n")
            p.within(60, lambda: "started on" in p.pi.serial()[n:])
    elif how == "system_reset":                                  # the chip has no line for it, so it goes on as it was
        p.pi.qmp("system_reset")
        p.within(60, lambda: "started on" in p.pi.serial()[n:])
    else:                                                        # a new one, with a new log
        p.pi.power_off()
        p.pi.power_on()
        n = 0
        p.pi.wait_for(lambda: "started on" in p.pi.serial(), 60, "start")
    orb(p, n + p.pi.serial()[n:].find("started on"))
    if how == "power":
        p.pi.qmp("device_del", id="mic")
    took = listens(p)
    good, _, wrong = exact(p, b, version, 3) if took is not None else (False, 0, "it does not listen")
    what = {"reboot": "after \"reboot\"", "system_reset": "after a reset of the Pi alone, not of the chip", "power": "power off and on"}
    p.check(good, f"{what[how]}: the HAT listens after {took} s, and {'every sample is there' if good else wrong}")


def restarts(p, b, version, long):
    for how in ("reboot", "system_reset", "power"):
        again(p, b, version, how)


def memory(p): return float(re.search(r"([\d.]+) MB free", p.pi.ask("mem"))[1])


def pictures(p, seconds):                                        # for a second of processor time: a busy computer gives now more, now less
    def now(): return p.frames(), int(re.search(r"usage_usec (\d+)", p.pi.inside("cat", "/sys/fs/cgroup/cpu.stat").stdout)[1]) / 1e6
    n, used = now()
    time.sleep(seconds)
    m, end = now()
    return (m - n) / (end - used)


def by_turns(p, b, version, long):                               # Go Mic, HAT, Go Mic ... The picture, too: the load of a computer changes
    times, free, fps = 25 if long else 5, [], {True: [], False: []}
    p.settled()                                                   # the model takes 53 MB of the memory when it comes
    for i in range(times):
        for hat in (False, True):
            if hat:
                p.pi.qmp("device_del", id="mic")
                good = listens(p) is not None
            else:
                p.plug("mic")
                good = p.within(60, lambda: (m := p.pi.state()["mic"])["there"] and not m["hat"])[0]
            if not good:
                return p.check(False, f"{2 * i + hat} times another microphone, and then the {'HAT' if hat else 'Go Mic'} does not listen")
            if not long or i % 3 == 0:
                fps[hat].append(pictures(p, 1.5))
        free.append(memory(p))
    first = 4 if long else 1                                      # what the first times take for ever, they take only once
    kept = free[first] - free[-1] < 0.07                          # the heap takes 64 KB at a time. A leak shows in the long form
    p.check(kept, f"{2 * times} times another microphone: {free[first]} -> {free[-1]} MB of memory free, "
            f"after the first {2 * first + 2}{'' if kept else f'. All: {free}'}")
    usb, own = (sorted(f)[len(f) // 2] for f in (fps[False], fps[True]))
    p.check(own > (0.85 if long else 0.75) * usb, f"the picture keeps its speed: for a second of processor time {own:.1f} pictures with "
            f"the HAT, {usb:.1f} with the Go Mic")


def others(p, b, version):                                       # flow.txt decides, or no HAT is there
    if p.pi.running():
        p.pi.rm()
    p.pi.new("--hat", str(version))
    p.pi.settings("microphone = hat")
    p.pi.power_on()
    p.ready()
    p.check(listens(p) is not None, "microphone = hat in flow.txt: the Go Mic does not count")
    p.pi.power_off()
    p.pi.settings("microphone = usb")
    p.pi.power_on()
    p.ready()
    s = p.within(20, lambda: (s := p.pi.state())["mic"]["there"] and s)[0] or p.pi.state()
    good = s["mic"]["there"] and not s["hat"]["there"] and not b.look("rate")
    p.check(good, f"microphone = usb: nobody touches the HAT ({s['hat']['name']})")
    p.pi.rm()
    p.on()
    s = p.within(20, lambda: (s := p.pi.state())["mic"]["there"] and "looked for" not in s["hat"]["name"] and s)[0] or p.pi.state()
    p.check(s["mic"]["there"] and not s["hat"]["there"], f"without a HAT: \"{s['hat']['name']}\", and all the rest works")


if __name__ == "__main__":
    import importlib.machinery, importlib.util, pathlib
    lab = pathlib.Path(__file__).resolve().parent.parent
    versions = [int(v) for v in sys.argv[1:] if v in ("1", "2")] or [1, 2]
    parts = [w for w in sys.argv[1:] if w not in ("1", "2", "long")] or PARTS
    if set(parts) - set(PARTS):
        sys.exit(__doc__)
    sys.dont_write_bytecode = True
    loader = importlib.machinery.SourceFileLoader("prove", str(lab / "prove"))
    prove = importlib.util.module_from_spec(importlib.util.spec_from_loader("prove", loader))
    loader.exec_module(prove)
    os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-hat")
    prove.pi, prove.part = prove.load(), "hat"
    prove.PROOF = prove.pi.WORK / "proof"
    prove.PROOF.mkdir(parents=True, exist_ok=True)
    prove.pi.rm()
    try:
        both(prove, versions, parts, "long" in sys.argv)
    finally:
        prove.pi.rm()
    sys.exit(bool(prove.failed))
