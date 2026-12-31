#!/usr/bin/env python3
"""A command for "bridge.py --voice": Thai text on the standard input -> WAV on the standard output, with a voice of VachanaTTS, on the processor alone.

  vachana.py [--voice th_f_1] [--speed 1.0] FOLDER < TEXT > WAV

FOLDER has th_f_1.onnx and speaker_config.json from https://huggingface.co/VIZINTZOR/VachanaTTS (its card says: MIT). README.md says how to get them.
Nothing goes to the network, and nothing of the text stays on the disk."""
import argparse, pathlib, re, sys, wave

RATE = 48000                                                   # as the Pi wants it


def only_read(file, mode="r", **more):
    """The package writes each new English word into its own dictionary: that would be a list of what was said"""
    if mode != "r":
        raise PermissionError(mode)
    return open(file, mode, **more)


def readable(text):
    """The package leaves out all signs, and so "14:30" would be 1430 and "3-5" would be 35. It reads a number well only if it stands alone"""
    for sign, words in ((r"(\d{4})-(\d\d)-(\d\d)", r"\3 \2 \1"), (r"\b(\d{1,2}):(\d\d)(?::\d\d)?\b", r"\1 นาฬิกา \2 นาที"), (r"(?<=\d)\s*[-–]\s*(?=\d)", " ถึง "),
                        (r"(?<!\w)[-−](?=\d)", " ลบ "), (r"°\s*[C]\b", " องศาเซลเซียส "), ("°", " องศา "), ("%", " เปอร์เซ็นต์ "), (r"(?<![A-Za-z])\+\s*(?=\d)", " บวก "), (r"\+", " "), ("=", " เท่ากับ "),
                        (r"(?<=\d)\s*/\s*(?=\d)", " ทับ "), ("[/\\-]", " "), (r"\b0+(?=\d)", ""), (r"(?<=\d)[.,](?!\d)", " "), (r"(?<=\d)(?=[^\d\s.,])|(?<=[^\d\s.,])(?=\d)", " ")):
        text = re.sub(sign, words, text)
    return text


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("folder", type=pathlib.Path)
    a.add_argument("--voice", default="th_f_1")
    a.add_argument("--speed", type=float, default=1.0)
    o = a.parse_args()
    import numpy
    from vachanatts import en2th
    from vachanatts.config import SpeechConfig
    from vachanatts.voice import Voice
    en2th.open = only_read
    voice = Voice.load(o.folder / f"{o.voice}.onnx", o.folder / "speaker_config.json")
    settings = SpeechConfig(length_scale=1 / o.speed)
    list(voice.synthesize("พร้อม", settings))                  # the first one takes longer
    text = readable(sys.stdin.buffer.read().decode())          # only now: the bridge starts us long before it has something to say
    if not text.strip():
        return
    pause, parts = numpy.zeros(voice.config.sample_rate // 5), []
    for line in filter(str.strip, text.splitlines()):
        parts += [part.audio_float_array for part in voice.synthesize(line, settings)] + [pause]
    if not parts:
        sys.exit("nothing of it can be said")
    a = numpy.concatenate(parts)
    n = round(len(a) * RATE / voice.config.sample_rate)        # all of its frequencies, and no others
    wide = numpy.zeros(n // 2 + 1, complex)
    few = numpy.fft.rfft(a)
    wide[:len(few)] = few[:len(wide)]
    a = numpy.fft.irfft(wide, n) * n / len(a)
    sound = (numpy.clip(a * .9, -1, 1) * 32767).astype("<i2").tobytes()
    with wave.open(sys.stdout.buffer, "wb") as w:
        w.setparams((1, 2, RATE, len(sound) // 2, "NONE", ""))
        w.writeframes(sound)


if __name__ == "__main__":
    main()
