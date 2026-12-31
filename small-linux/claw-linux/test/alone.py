#!/usr/bin/env python3
"""The package for the first look at a real board (./build pack --false-model): the model is inside the Pi, and nothing that is said leaves it.
  test/alone.py SYSTEM [card]        SYSTEM: its name in .work/serve. card: with a claw.txt, a key of a model and a door that waits, all of which it must leave alone"""
import array, importlib.util, pathlib, re, subprocess, sys, time
s = importlib.util.spec_from_file_location("hat", pathlib.Path(__file__).with_name("hat.py")); h = importlib.util.module_from_spec(s); s.loader.exec_module(h)
r, until, feed = h.r, h.until, h.feed; bad = 0; KEY = "a-key-that-nobody-may-read-0123456789"


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", f"alone: {what}", flush=True)


def main(system, card):
    r.new(system=system, settings=None if card else False, old=True)      # the loader of 28 December 2026, as in the card of the board: it keeps nothing
    if card: r.model_key(KEY)
    r.power(True); r.plug(); sh = r.shell; log = lambda what: sh(f"dmesg | grep '{what}'"); raw = r.RUN / "said.raw"; size = lambda: raw.stat().st_size if raw.exists() else 0
    tell(until(lambda: "HAT are through" in h.awake(), 300) and until(lambda: "TALK: listening" in log("TALK") and "hat: listening" in log("hat:"), 90), "it starts, and listens")
    tell(until(lambda: "FALSE MODEL, in this Pi" in sh("cat /run/state/line"), 60), f"the line on the monitor: {sh('cat /run/state/line').strip()}")
    tell("TRIAL: restarts" in log("TRIAL"), f"{log('TRIAL').strip()[-90:]}")
    tell(sh("cat /run/state/model").strip() == "oai/false-model" and sh("cat /run/talk/view").strip() == "F", "its own settings, and the page Flow")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", h.SENTENCE, "-af", "volume=-22dB,adelay=700,apad=pad_dur=2", "-ar", "48000", "-f", "s16le", "-ac", "1", r.RUN / "one.raw"], check=True, stdin=subprocess.DEVNULL)
    one = array.array("h", (r.RUN / "one.raw").read_bytes()); (r.RUN / "said-to-it.raw").write_bytes(array.array("h", (v for x in one for v in (x, x))).tobytes())
    for n, words in ((1, "โมเดลปลอม"), (2, "ไม่ได้มาจากโมเดลจริง")):
        # Somebody waits until it has spoken, and then a moment longer: what it hears while it speaks, and 0.6 s after that, is its own voice
        began = time.time(); quiet = until(lambda: sh("cat /run/talk/show.is").strip() == "L", 300); tell(quiet, f"it listens for sentence {n}, after {time.time() - began:.0f} s"); time.sleep(2); start = size(); feed("said-to-it.raw")
        came = until(lambda: log("TALK").count(": an answer") >= n, 90)       # not by its number: each voice takes one, too
        tell(came and words in sh("cat /run/talk/words"), f"answer {n} stands on the monitor: {log('TALK').strip().splitlines()[-1][-60:]}")
        if not came: print("     " + "\n     ".join(log("TALK").splitlines()[-6:])); print(sh("cat /run/talk/show.is; ps -o user,time,args | grep -E 'usr/bin/(hat|listen|voice|orb)'"))
        tell(until(lambda: size() > start + 96000, 90), f"and it is spoken: {(size() - start) // 1000} KB of sound")
    m = log("FALSE MODEL"); tell(m.count("all of it") >= 2 and "BROKEN" not in m and "MB available" in m, "the log has times and memory: " + " | ".join(re.sub(r".*FALSE MODEL: ", "", l) for l in m.splitlines()[-4:]))
    tell(not r.asked(), f"nobody outside was asked: {len(r.asked())} questions at the door"); whole = sh("dmesg"); tell("ดวง" not in whole and "ปลอม" not in whole, "no word of question or answer in the log")
    if card:
        tell(KEY not in whole and "0" == sh(f"grep -rlF {KEY[:20]} /run/state /run/look /tmp /claw 2>/dev/null | wc -l").strip(), "the key on the card has not been read")
    tell("mmcblk0p" not in sh("cat /proc/mounts") and "0" == sh("cat /sys/block/mmcblk0/stat | awk '{print $5}'").strip(), "the card is closed, and Linux has not written to it once")
    print("     " + "\n     ".join(l[:150] for l in sh("dmesg | grep -iE ' Memory: |rootfs image|Freeing initrd|wdt|watchdog|recorder|rc begins|rc is done|keeper|claw-linux '").splitlines())); print("     " + sh("free -m | sed -n 2p"))
    r.picture(); print(f"{bad} BAD"); return bad


if __name__ == "__main__": sys.exit(1 if main(sys.argv[1], "card" in sys.argv[2:]) else 0)
