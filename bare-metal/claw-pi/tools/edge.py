#!/usr/bin/env python3
"""A command for "bridge.py --voice": Thai text on the standard input -> WAV on the standard output, with a voice of Microsoft Edge.

  edge.py [--voice th-TH-NiwatNeural] < TEXT > WAV

THE TEXT GOES TO A SERVICE OF MICROSOFT. No key, no account, and nobody promises that it answers: so it gives up when there is no sound after 2.5 s, or
not all of it after 9 s, and the bridge asks the next voice. The longer a text, the later its first sound: so a long one goes there in pieces. Needs edge-tts (7.4.3 or newer: older ones are refused) and miniaudio, which reads MP3."""
import argparse, asyncio, sys, wave

RATE, FIRST, ALL = 48000, 2.5, 9                               # as the Pi wants it; s
PIECE, MOST, AT_ONCE = 120, 900, 4                             # letters; more than the minute that the bridge takes


def pieces(text):
    """Cut at the ends of lines, and at spaces: Thai has them between its sentences"""
    out = []
    for line in filter(str.strip, text.splitlines()):
        out.append("")
        for word in line.split():
            if len(out[-1]) + len(word) > PIECE and out[-1]:
                out.append("")
            out[-1] = (out[-1] + " " + word).strip()
    n = 0
    return [p for p in out if (n := n + len(p)) - len(p) < MOST]


async def said(talk, few, sounds):
    out = b""
    async with few:
        async for part in talk.stream():
            if part["type"] == "audio":
                out += part["data"]
                sounds.set()
    return out


async def everything(texts, talk):
    few, sounds = asyncio.Semaphore(AT_ONCE), asyncio.Event()
    async with asyncio.timeout(ALL), asyncio.TaskGroup() as g:
        work = [g.create_task(said(talk(t), few, sounds)) for t in texts]
        async with asyncio.timeout(FIRST):                     # of all of them
            await sounds.wait()
    return [w.result() for w in work]


def trimmed(a):
    """Without the second of silence that the service puts behind each piece: 0.25 s are enough"""
    end = len(a)
    while end > 480 and max(map(abs, a[end - 480:end])) < 200:
        end -= 480
    return a[:end + RATE // 4]


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--voice", default="th-TH-NiwatNeural")
    o = a.parse_args()
    import edge_tts, miniaudio
    text = sys.stdin.buffer.read().decode()                    # only now: the bridge starts us long before it has something to say
    if not text.strip():
        return
    try:
        got = asyncio.run(everything(pieces(text), lambda t: edge_tts.Communicate(t, o.voice)))
        sound = b"".join(trimmed(miniaudio.decode(mp3, miniaudio.SampleFormat.SIGNED16, 1, RATE).samples).tobytes() for mp3 in got)
    except Exception as e:                                     # and not its words: they may have the text in them
        sys.exit(f"no sound: {type(e.exceptions[0] if isinstance(e, ExceptionGroup) else e).__name__}")
    with wave.open(sys.stdout.buffer, "wb") as w:
        w.setparams((1, 2, RATE, len(sound) // 2, "NONE", ""))
        w.writeframes(sound)


if __name__ == "__main__":
    main()
