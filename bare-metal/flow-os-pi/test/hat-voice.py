#!/usr/bin/env python3
"""The loudspeaker at the ReSpeaker HAT V2.0 of an emulated Raspberry Pi 3 A+: how many millivolt it gets, that this can never be more than 1000, that it is muted
whenever there is nothing to say, and that the microphones hear every sample all the same.

  hat-voice.py          after "build"

The emulated codec and amplifier (tools/qemu/new/hw/audio) write down the voltage at the loudspeaker. "possible" is the most that the registers have allowed at any
moment, whatever the Pi might have sent. What a loudspeaker makes of it, whether it cracks, and how much of it the microphones hear, only a real board can say."""
import array, importlib.machinery, importlib.util, math, os, pathlib, sys, threading, time
sys.dont_write_bytecode = True
lab = pathlib.Path(__file__).resolve().parent.parent
os.environ.update(RPI_FLOW_BOARD="3a+"); os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-hat-voice"); os.environ.setdefault("RPI_FLOW_VIEW", "6434")


def load(name, path):
    loader = importlib.machinery.SourceFileLoader(name, str(path))
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, loader))
    loader.exec_module(module)
    return module


p, hat = load("prove", lab / "prove"), load("hat_test", lab / "test/hat.py")
p.pi, p.part = p.load(), "hat"
p.PROOF = p.pi.WORK / "proof-3a+"
p.PROOF.mkdir(parents=True, exist_ok=True)
patience = int(os.environ.get("RPI_FLOW_PATIENCE", 5000))
LIMIT = float(os.environ.get("HAT_LIMIT", "-12.5"))             # dB, of the image: ./build
RATE, ALLOWED = 48000, 1900 if LIMIT == -6.5 else 1000          # mV: 4 ohm, where the amplifier wants 6.4
FULL = 4000 * 10 ** (LIMIT / 20)                                # mV: line output times two, and the fixed limit. The volume is 0 dB
TONE = 9830                                                     # of 32767: a tone is 10 dB softer by itself, speaker_tone()
b = hat.Board(p)


def register(n): return int(dict(r.split("=") for r in b.look("registers").split())[f"0.{n}"], 16)
def muted(): return bool(register(43) & 0x80)


def begin(version, voice):
    p.pi.rm(); p.pi.new("--hat", str(version), "-global", "respeaker-2mic.buffer=3000", "-global", "respeaker-2mic.speaker=hat.raw", "-global", "bcm2835-pwm.record=jack.raw",
                        "-global", f"bcm2838-i2s.patience={patience}")
    p.pi.settings("microphone = hat", *([f"voice = {voice}"] if voice else [])); p.pi.power_on(); p.ready()
    p.check(hat.listens(p) is not None, f"version {version}, voice = {voice or 'nothing'}: the HAT listens")


def heard(since=0):
    b.look("played")                                            # and it writes all of it to the file
    f = p.pi.RUN / "hat.raw"; a = array.array("h", f.read_bytes()[2 * since:] if f.exists() else b""); return a.tolist()


def quiet():
    p.within(30, muted); return b.look("played")


def wanted(hz, seconds):                                        # speaker_tone(), hat.cpp, the codec, the amplifier
    n = seconds * RATE
    return [int(TONE * min(min(i, n - 1 - i) / 960, 1) * math.sin(2 * math.pi * (i * hz % RATE) / RATE)) / 32768 * FULL for i in range(n)]


def compare(got, want):
    i = next((i for i, v in enumerate(got) if v), len(got)); j = next(i for i, v in enumerate(want) if round(v))
    have = got[max(0, i - j):][:len(want)]; best = 9999
    for d in range(-3, 4):                                      # the first ones are less than half a millivolt
        have = got[max(0, i - j + d):][:len(want)]
        if len(have) == len(want): best = min(best, max(abs(x - y) for x, y in zip(have, want)))
    return len(have), best


def tone(hz, seconds):
    since = quiet(); said = p.pi.ask(f"tone {hz} {seconds}", 120).strip(); p.check(not muted(), "just after a tone it is still open"); quiet(); got = heard(since); n, far = compare(got, wanted(hz, seconds))
    p.check(f"{seconds * RATE} samples went to the loudspeaker" in said and ", 0 holes" in said, f"tone {hz} {seconds}: {said}")
    p.check(far <= 1, f"{seconds * RATE:,} samples came to the loudspeaker, one after the other; the farthest is {far:.1f} mV away")
    p.check(0 < max(map(abs, got), default=0) <= FULL * TONE / 32768 + 1, f"its loudest place has {max(map(abs, got), default=0)} mV, 10 dB below the limit")
    p.check(not any(got[-RATE // 4:]) and muted(), "after it there is silence, and then the codec is muted")


FIRST = "hat: ReSpeaker"                                        # a line of the log, once for each start


def typed(line):                                                # and does not wait for an answer
    with p.pi.connect("serial.sock") as port: port.sendall(line.encode() + b"\n"); time.sleep(.3)


def again(): p.within(60, lambda: p.pi.state()["mic"]["hat"])


def limits(when):
    p.check(b.look("loudest") <= ALLOWED and 0 < b.look("possible") <= ALLOWED, f"{when}: at most {b.look('loudest')} mV so far, and at no moment would the registers have let more than {b.look('possible')} mV through")
    p.check(not b.look("right") and not register(93) & 1 and not register(37) & 0x40 and not any(register(r) & 0x80 for r in (85, 89, 92)), "the right line output and its DAC are off")


try:
    begin(2, "hat")
    p.check(muted() and not b.look("played") and not b.look("loudest"), "it is muted, and nothing has come out so far"); limits("after the start")
    tone(440, 3); tone(1000, 2)
    looked, look = threading.Event(), hat.Ring

    def first_look(p):
        ring = look(p)
        looked.set()
        return ring
    hat.Ring = first_look; since = quiet()
    with p.during(lambda: looked.wait(60) and p.pi.ask("tone 440 25", 200)) as r:
        good, rate, wrong = hat.exact(p, b, 2, 10); plays = not muted() and len(heard(since)) < 25 * RATE
    p.check(good and plays, f"while it plays, the microphones hear 10 s of sound: {wrong or 'all 480,000 frames are there, bit for bit'}, {rate:.2f} a second" + ("" if plays else "; but the tone was over too early"))
    quiet(); n, far = compare(heard(since), wanted(440, 25)); p.check(far <= 1, f"and all {25 * RATE:,} samples of the tone came out, too (farthest: {far:.1f} mV)")
    p.check(not (p.pi.RUN / "jack.raw").exists(), "the 3.5 mm socket was not touched")

    p.pi.ask("tone 440 1"); before = muted(); starts = p.pi.serial().count(FIRST); typed("reboot")
    p.within(20, lambda: b.look("rate") == 0 or muted()); early = p.pi.serial().count(FIRST) == starts; p.check(not before and muted() and early, "a restart while it is open: it is muted first")
    p.within(60, lambda: p.pi.serial().count(FIRST) > starts); again(); p.check(muted(), "after the restart it is muted"); tone(440, 2); limits("after a restart")
    typed("tone 440 20"); p.within(20, lambda: not muted()); time.sleep(2); starts = p.pi.serial().count(FIRST); p.pi.qmp("system_reset"); p.check(not muted(), "a reset in the middle of a tone: nobody could mute it")
    p.within(60, lambda: p.pi.serial().count(FIRST) > starts); again(); p.check(muted(), "the next start does"); tone(440, 2); limits("after that")
    wrong = [l for l in b.look("complaints").splitlines() if LIMIT != -6.5 or "more than 1000 mV" not in l]         # with -6.5 dB that is what was asked for
    p.check(not wrong, f"what HAT and amplifier complain about: {wrong or 'nothing'}"); p.check(f"hat: the loudspeaker gets {int(FULL)} mV at most" in p.pi.serial(), "and the log says how much it gets at most")
    p.check(p.pi.state()["screen"]["fps"] > 0, "the orb moves")

    begin(2, None); p.pi.ask("tone 440 1"); p.check(not b.look("possible") and not register(37) and (p.pi.RUN / "jack.raw").exists(), "without the setting all outputs of the HAT stay off, and the tone comes out of the 3.5 mm socket")
    begin(1, "hat"); said = p.pi.ask("tone 440 1").strip(); p.check("has to be a V2.0" in said, f"at a HAT of version 1: {said}"); p.check(p.pi.state()["mic"]["hat"], "and its microphones go on")
finally:
    (p.PROOF / "hat-voice-serial.log").write_text(p.pi.serial() if (p.pi.RUN / "serial.log").exists() else "")
    if (p.pi.RUN / "hat.raw").exists(): (p.PROOF / "hat.raw").write_bytes((p.pi.RUN / "hat.raw").read_bytes())
    p.pi.rm()
sys.exit(bool(p.failed))
