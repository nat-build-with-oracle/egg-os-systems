#!/usr/bin/env python3
"""../src/g722.h against the G.722 of ffmpeg, bit for bit, both ways: tones, noise, silence, as loud as it gets, and bytes that nobody has coded. Needs numpy, a
C compiler and ffmpeg with g722.  test/g722.py"""
import pathlib, subprocess, sys, tempfile
import numpy
HERE, RATE = pathlib.Path(__file__).resolve().parent, 16000


def ffmpeg(data, *how): return subprocess.run(["ffmpeg", "-v", "error", *how, "-"], input=data, capture_output=True, check=True).stdout


def main():
    bad, R, t = 0, numpy.random.default_rng(722), numpy.arange(4 * RATE) / RATE
    with tempfile.TemporaryDirectory() as d:
        subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-o", f"{d}/g722", HERE / "g722.c", "-lm"], check=True)
        subprocess.run(["cc", "-std=gnu11", "-O2", "-o", f"{d}/fast", HERE / "g722.c", "-lm"], check=True)
        ours = lambda way, data: subprocess.run([f"{d}/g722", way], input=data, capture_output=True, check=True).stdout
        sweep = numpy.sin(2 * numpy.pi * (50 * t + 7950 * t ** 2 / 8))
        sounds = {"a tone that climbs to 8000 Hz": sweep * 12000, "noise": R.standard_normal(len(t)) * 5000, "very soft noise": R.standard_normal(len(t)) * 3, "silence": t * 0,
                  "a voice, more or less": sum(numpy.sin(2 * numpy.pi * 140 * k * t) / k for k in range(1, 40)) * (1 + numpy.sin(2 * numpy.pi * 4 * t)) * 4000,
                  "the two ends of the lower half": 6000 * numpy.cos(2 * numpy.pi * 5 * t) + 6000 * numpy.cos(2 * numpy.pi * 3990 * t), "the two ends of the upper half": 6000 * numpy.cos(2 * numpy.pi * 4010 * t) + 6000 * numpy.cos(2 * numpy.pi * 7990 * t),
                  "as loud as it gets": numpy.sign(numpy.sin(2 * numpy.pi * 311 * t)) * 32767, "louder and softer, all at once": R.integers(-32768, 32768, len(t)) * (numpy.sin(2 * numpy.pi * t) > 0)}
        for name, x in sounds.items():
            pcm = numpy.clip(numpy.rint(x), -32768, 32767).astype("<i2").tobytes()
            mine, theirs = ours("code", pcm), ffmpeg(pcm, "-f", "s16le", "-ar", "16000", "-ac", "1", "-i", "-", "-c:a", "g722", "-f", "g722")[:len(pcm) // 4]
            back, their_back = ours("sound", mine), ffmpeg(mine, "-f", "g722", "-i", "-", "-f", "s16le")
            same = mine[:len(theirs)] == theirs and len(theirs) > len(mine) - 200 and back[:len(their_back)] == their_back and len(their_back) > len(back) - 800; bad += not same
            a, b = numpy.frombuffer(pcm, "<i2").astype(float), numpy.frombuffer(back, "<i2").astype(float); n = 22                                        # so many samples it comes late: the filters
            left = 10 * numpy.log10((a[:-n] ** 2).sum() / (((b[n:] - a[:-n]) ** 2).sum() + 1) + 1e-9)
            print(f"{'ok ' if same else 'BAD'} g722: {name}: the same {len(mine)} bytes and {len(back) // 2} samples as ffmpeg" + (f"; what is different from the sound lies {left:.0f} dB below it" if left > 0 else ""))
        for k in range(20):                                                                     # a line full of faults
            junk = R.integers(0, 256, 4000, dtype=numpy.uint8).tobytes(); back, theirs = ours("sound", junk), ffmpeg(junk, "-f", "g722", "-i", "-", "-f", "s16le"); same = back[:len(theirs)] == theirs and len(theirs) > 15000; bad += not same
            if not same: print("BAD g722: bytes that nobody has coded sound different", k)
        print(f"ok  g722: 20 times 4000 bytes that nobody has coded, too. {float(subprocess.run([f'{d}/fast', 'time'], capture_output=True, text=True, check=True).stdout):.1f} ms for a second of sound, both ways, on this computer")
    return bad


if __name__ == "__main__": sys.exit(main() != 0)
