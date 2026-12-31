#!/usr/bin/env python3
"""The 3.5 mm socket of an emulated Raspberry Pi 3 A+: every sample of a tone comes out of its pins, how loud it is, and the HAT hears everything meanwhile.

  jack-pi.py [1|2]      the version of the HAT on the pins (2)

The emulated pins write down what they do (tools/qemu/new/hw/audio/bcm2835_pwm.c). That is what the driver and the DMA make. What a loudspeaker
makes of it, and whether it hums or cracks, only a real board can say."""
import array, importlib.machinery, importlib.util, math, os, pathlib, sys, threading, time
sys.dont_write_bytecode = True
lab = pathlib.Path(__file__).resolve().parent.parent
os.environ.update(RPI_FLOW_BOARD="3a+"); os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-jack"); os.environ.setdefault("RPI_FLOW_VIEW", "6432")


def load(name, path):
    loader = importlib.machinery.SourceFileLoader(name, str(path))
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, loader))
    loader.exec_module(module)
    return module


p, hat = load("prove", lab / "prove"), load("hat_test", lab / "test/hat.py")
p.pi, p.part = p.load(), "jack"
p.PROOF = p.pi.WORK / "proof-3a+"
p.PROOF.mkdir(parents=True, exist_ok=True)
version = int(sys.argv[1]) if len(sys.argv) > 1 else 2
patience = int(os.environ.get("RPI_FLOW_PATIENCE", 5000))          # ms that the emulated wires wait for a Pi that stands still on a busy computer
RATE, RANGE = 48000, 5208                                       # 250 MHz / 5208
MIDDLE = (RANGE - 1) // 2


def pins(name): return p.pi.qmp("qom-get", path="/machine/soc/peripherals/pwm", property=name)


def out(since=0):                                               # what the pins did, as the numbers that the driver wrote
    a = array.array("H", (p.pi.RUN / "jack.raw").read_bytes()[4 * since:])
    return [-(-v * RANGE // 65535) for v in a[0::2]], [-(-v * RANGE // 65535) for v in a[1::2]]


def wanted(hz, seconds):                                        # speaker_tone(), and then speaker.cpp
    n = seconds * RATE
    for i in range(n):
        edge = min(i, n - 1 - i)
        v = int(9830 * min(edge / 960, 1) * math.sin(2 * math.pi * (i * hz % RATE) / RATE))
        yield MIDDLE + int(v * MIDDLE / (32768 * 3))


def quiet():                                                    # nothing comes any more
    size = -1
    while size != (size := (p.pi.RUN / "jack.raw").stat().st_size if (p.pi.RUN / "jack.raw").exists() else 0): time.sleep(1)
    return size // 4


def tone(hz, seconds, since):
    said = p.pi.ask(f"tone {hz} {seconds}", 120).strip()
    quiet()
    left, right = out(since)
    want = list(wanted(hz, seconds))
    begin = next((i for i, v in enumerate(left) if v >= MIDDLE), len(left))
    have = left[begin:begin + len(want)]
    far = max((abs(a - b) for a, b in zip(have, want)), default=9999)
    p.check(f"{seconds * RATE} samples" in said and ", 0 holes" in said, f"tone {hz} {seconds}: {said}")
    p.check(left == right and len(have) == len(want) and far <= 1, f"{len(have):,} of {len(want):,} samples came out of both pins, one after the other; the farthest is {far} of {RANGE} steps away")
    loud = max(have, default=0) - MIDDLE
    p.check(0 < loud <= RANGE / 2 / 3, f"its loudest place is {200 * loud / RANGE:.1f} % of what the socket can do")
    steps = max(abs(a - b) for a, b in zip([0, *left], [*left, 0]))
    p.check(left[-1] == 0 and max(abs(a - b) for a, b in zip(left[:begin], left[1:begin])) <= 1, f"from 0 V to the middle in {begin / 48:.0f} ms and back, without a jump; the largest step of all is {steps}")


p.pi.rm()
try:
    p.on("--hat", str(version), "-global", "respeaker-2mic.buffer=3000", "-global", "bcm2835-pwm.record=jack.raw",
         "-global", f"bcm2835-pwm.patience={patience}", "-global", f"bcm2838-i2s.patience={patience}")
    b = hat.Board(p)
    p.pi.qmp("device_del", id="mic")
    p.check(hat.listens(p) is not None, "the HAT listens")
    p.check(not (p.pi.RUN / "jack.raw").exists() and pins("rate") < 100, "nobody has touched the socket so far")
    tone(440, 3, 0)
    p.check(abs(pins("rate") - RATE) < 10, f"{pins('rate')} samples a second")
    tone(1000, 2, quiet())
    before = p.pi.state()["screen"]["frames"], time.time()
    since = quiet()
    looked, look = threading.Event(), hat.Ring                  # it asks the shell something first, and later the shell is busy with the tone

    def first_look(p):
        ring = look(p)
        looked.set()
        return ring
    hat.Ring = first_look
    with p.during(lambda: looked.wait(60) and p.pi.ask("tone 440 25", 200)) as r:
        good, rate, wrong = hat.exact(p, b, version, 10)
        plays = (p.pi.RUN / "jack.raw").stat().st_size // 4 - since < 25 * RATE
    p.check(good and plays, f"while it plays, the HAT hears 10 s of sound: {wrong or 'all 480,000 frames are there, bit for bit'}, {rate:.2f} a second" + ("" if plays else "; but the tone was over too early"))
    quiet()
    left, right = out(since)
    begin = next(i for i, v in enumerate(left) if v >= MIDDLE)
    want = list(wanted(440, 25))
    far = max(abs(x - y) for x, y in zip(left[begin:], want))
    p.check(far <= 1 and len(left) - begin > len(want), f"and all {len(want):,} samples of the tone came out, too (farthest: {far})")
    p.check(p.pi.state()["screen"]["frames"] > before[0], "the orb still moves")
    p.check(not b.look("complaints"), f"what the chip of the HAT complains about: {b.look('complaints') or 'nothing'}")
    p.check(not pins("too_late"), f"the emulated Pi never stood still for more than {patience} ms: else sound is lost, and it says nothing about the Pi")
    print(f"    {pins('played')} periods with sound, {pins('starved')} without in the middle of it, {pins('waited') / 1000:.0f} ms waited for this busy computer")
    p.check(not pins("starved"), "the pins never had to wait for the DMA")
finally:
    (p.PROOF / "jack-serial.log").write_text(p.pi.serial() if (p.pi.RUN / "serial.log").exists() else "")
    if (p.pi.RUN / "jack.raw").exists(): (p.PROOF / "jack.raw").write_bytes((p.pi.RUN / "jack.raw").read_bytes())
    p.pi.rm()
sys.exit(bool(p.failed))
