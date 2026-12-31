"""What black must get for a sound that goes into the microphones of the emulated HAT, calculated without any code of the Pi.

The codec's gain and high pass, up to the 16 bits of 48000 Hz that the Pi has in its memory, come from ../../flow-os-pi/test/hat.py. The way from there to 16000 Hz is written anew here."""
import array, math, operator, pathlib, sys
for place in (pathlib.Path(__file__).resolve().parents[2] / "flow-os-pi/test",): sys.path.append(str(place))
import hat

TAPS = 128


def weights():
    def bessel(x):
        total = part = 1.0
        for k in range(1, 40): part *= x / (2 * k) * x / (2 * k); total += part
        return total
    w = []
    for k in range(TAPS):
        t = k - (TAPS // 2 - 1); x = math.pi * 2 * 7900 / 48000 * t; side = t / (TAPS // 2)
        w.append((math.sin(x) / x if x else 1) * bessel(9 * math.sqrt(1 - side * side if -1 < side < 1 else 0)))
    total = sum(w); whole = [math.floor(v / total * 32768 + .5) for v in w]
    whole[TAPS // 2 - 1] += 32768 - sum(whole)
    return whole


def shrink(frames, first=0):
    """frames: bytes, 48000 a second, two channels. first: which frame the first sample lies over"""
    x = array.array("h", frames); mono = [0] * (TAPS // 2 - 1) + [(a + b) >> 1 for a, b in zip(x[::2], x[1::2])] + [0] * TAPS; w = weights()
    n = (len(x) // 2 - first + 2) // 3
    return array.array("h", (max(-32768, min(32767, (sum(map(operator.mul, mono[first + 3 * i:first + 3 * i + TAPS], w)) + (1 << 14)) >> 15)) for i in range(n)))


def compare(version, sent, got):
    """sent: what went into the microphones, bytes of 48000 Hz, two channels. got: array of what black has. -> "" if it is the same, sample for sample, or what is different.
    The Pi began to listen at any of three places between two samples, so there are three right results"""
    known = hat.wanted(version, sent); silence = bytes(4 * 300)
    first = next((i for i, v in enumerate(got) if v), None)
    if first is None: return "there is nothing but silence"
    wrong = []
    for turn in range(3):
        want = shrink(silence + known, turn)
        begin = next(i for i, v in enumerate(want) if v)
        whole = len(sent) // 4 // 3 + 100 - 22          # up to where the filter reaches behind the end of the sound: from there on it depends on what the codec still remembers
        have, must = got[first:first + whole - begin], want[begin:whole]
        if have == must: return ""
        at = next((i for i, (a, b) in enumerate(zip(have, must)) if a != b), min(len(have), len(must)))
        wrong.append((at, f"sample {at} of {len(must)} is another one: {have[at:at + 3].tolist()}, not {must[at:at + 3].tolist()}"))
    return max(wrong)[1]
