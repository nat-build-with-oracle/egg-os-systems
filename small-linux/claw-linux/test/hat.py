#!/usr/bin/env python3
"""The HAT under Linux: does it hear, write down, speak, and never louder than it may? In the emulator, with the emulated HAT of Flow OS, which knows every voltage at the loudspeaker.
After ./build root and ./run up:   test/hat.py"""
import array, base64, importlib.machinery, importlib.util, json, math, os, pathlib, subprocess, sys, tempfile, threading, time
LAB = pathlib.Path(__file__).resolve().parent.parent; sys.dont_write_bytecode = True
l = importlib.machinery.SourceFileLoader("r", str(LAB / "run")); r = importlib.util.module_from_spec(importlib.util.spec_from_loader("r", l)); l.exec_module(r)
FEED = "import socket,sys\ns=socket.socket(socket.AF_UNIX); s.connect('/pi/hat.sock'); s.sendall(open('/pi/'+sys.argv[1],'rb').read())"
SENTENCE = LAB.parent.parent / "bare-metal/flow-os-pi/test/moon.wav"
bad = 0


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", f"hat: {what}", flush=True)


def get(what): return r.qmp("qom-get", path="/machine/peripheral/hat", property=what)
def until(f, seconds):
    end = time.time() + seconds
    while not (v := f()) and time.time() < end: time.sleep(.5)
    return v
def tone(hz, seconds, high, *more): return array.array("h", (int(high * math.sin(2 * math.pi * f * i / 48000)) for i in range(int(48000 * seconds)) for f in (hz, *more)))
def feed(name): r.inside("python3", "-c", FEED, name)
def main_tone(x, step, at):                                    # the strongest of some frequencies in 0.5 s of it
    piece = x[at::step][:24000]
    return max(range(100, 1000, 100), key=lambda f: abs(sum(v * complex(math.cos(2 * math.pi * f * i / 48000), math.sin(2 * math.pi * f * i / 48000)) for i, v in enumerate(piece))))


def awake():                                                   # the loader fetches the system first, and that has the model for the ears in it
    try: return r.shell("dmesg | grep 'HAT are'", 5)
    except (TimeoutError, OSError): return ""


def behind(command): r.shell(f"sh -c '{command}' > /dev/null 2>&1 < /dev/null & true")     # its own redirections may wait for each other; the shell does not


def main():
    sh = r.shell; until(lambda: "drivers of the HAT are through" in r.serial() or "HAT are through" in awake(), 240)
    sh("sed -i /talk/d /etc/inittab; kill -HUP 1; killall talk; true"); time.sleep(2)                                # it has the HAT otherwise
    tell("rror" not in sh("dmesg | grep -i initramfs") and "fonts" in sh("ls /usr/share"), f"all of the system is there: {sh('df -m / 2> /dev/null | tail -1; du -sm /usr | cut -f1').split()[-1]} MB below /usr")
    tell("hat" in sh("cat /proc/asound/cards"), "Linux has its sound card")
    for x in ("-3", "0", "nan", "-6.4", "-6.5x", ""): tell("rc 2" in sh(f"hat --limit '{x}' < /dev/null > /dev/null; echo rc $?"), f"--limit '{x}': refused")
    loud, may = get("loudest"), get("possible"); tell(loud == 0 and may <= 1000, f"and until now nothing has reached the loudspeaker ({loud} mV), and none of these limits holds: {may} mV possible")          # talk has opened the chip with the usual one
    # hears: both sides, in their places
    sh("killall hat listen; rm /tmp/voice /tmp/heard /tmp/words; mkfifo /tmp/voice /tmp/heard"); behind("sleep 600 > /tmp/voice"); behind("hat < /tmp/voice 2> /tmp/hat.log > /tmp/heard")
    (r.RUN / "two.raw").write_bytes(tone(300, 12, 300, 700).tobytes())
    behind("(dd of=/tmp/h bs=1920 skip=300 count=60; while [ ! -e /tmp/now ]; do dd of=/dev/null bs=1920 count=10; done; dd of=/tmp/h2 bs=1920 count=60; cat > /dev/null) < /tmp/heard"); feed("two.raw"); until(lambda: "115200" in sh("wc -c < /tmp/h"), 20)
    got = array.array("h", base64.b64decode(sh("base64 /tmp/h", 60)))
    tell((main_tone(got, 2, 0), main_tone(got, 2, 1)) == (300, 700), f"left hears the left microphone, right the right one: {main_tone(got, 2, 0)} and {main_tone(got, 2, 1)} Hz")
    log = sh("cat /tmp/hat.log"); tell("listening, 4" in log and "-12.5 dB" in log and get("lost") == 0, f"{log.strip()[:100]}, no frame lost")
    who = sh("ps -o user,args | grep '[h]at$'").split("\n"); tell(bool(who) and all(w.split()[:1] == ["hat"] for w in who), f"it does not stay root: {who}")
    tell(0 < get("possible") <= 1000, f"at the usual limit at most {get('possible')} mV could reach the loudspeaker")
    # held up for 0.1 s: the loudspeaker has 40 ms ahead and runs dry, the microphones have room for 200 ms and must not lose anything. 300 Hz repeats after 160 frames
    playing = threading.Thread(target=feed, args=("two.raw",)); playing.start(); time.sleep(4)
    sh("p=$(pidof hat); touch /tmp/now; usleep 150000; kill -STOP $p; usleep 100000; kill -CONT $p"); until(lambda: "115200" in sh("wc -c < /tmp/h2"), 20); log = sh("cat /tmp/hat.log")
    left = array.array("h", base64.b64decode(sh("base64 /tmp/h2", 60)))[::2]; jumps = sum(abs(a - b) > 60 for a, b in zip(left, left[160:])); playing.join()
    tell("the ears have not stopped" in log and "sound has stopped" not in log and len(left) == 28800 and max(left) > 200 and not jumps, f"held up for 0.1 s: only the loudspeaker begins again, and what it hears has no gap ({jumps} jumps; {[l[12:60] for l in log.splitlines() if 'stopped' in l]})")
    # writes down what is said, from the microphones on
    sh("killall hat dd sleep; true"); time.sleep(1)
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", SENTENCE, "-af", "volume=-22dB,adelay=700,apad=pad_dur=3", "-ar", "48000", "-f", "s16le", "-ac", "1", r.RUN / "one.raw"], check=True, stdin=subprocess.DEVNULL)
    one = array.array("h", (r.RUN / "one.raw").read_bytes()); (r.RUN / "said-to-it.raw").write_bytes(array.array("h", (v for x in one for v in (x, x))).tobytes())
    behind("hat 2> /tmp/hat.log | listen /usr/share/ears/ears.bin /usr/share/ears/words.bin > /tmp/words 2> /tmp/listen.log")
    if not until(lambda: "listening" in sh("cat /tmp/hat.log") and "ready" in sh("cat /tmp/listen.log"), 30): tell(False, sh("cat /tmp/hat.log /tmp/listen.log"))
    feed("said-to-it.raw"); said = until(lambda: (w := sh("cat /tmp/words")) and "SAID" in w and w, 40) or ""
    line = next((x for x in said.splitlines() if x.startswith("SAID")), ""); words = line.split(" ", 4)[-1]
    tell(said.startswith("BEGINS") and "ดวงจันทร์" in words and "เปลือก" in words, f"a sentence into the microphones comes out as words: {' '.join(line.split(' ')[:4])} ms, {len(words)} letters")
    tell("ดวง" not in sh("cat /tmp/hat.log /tmp/listen.log; dmesg"), "no word of it is in a log")
    tell("lost" not in sh("cat /tmp/hat.log /tmp/listen.log"), "nothing of the sound was lost while it wrote")
    # speaks, and is quiet at once
    sh("killall hat listen; true"); time.sleep(1); size = lambda: (r.RUN / "said.raw").stat().st_size if (r.RUN / "said.raw").exists() else 0; before = size()
    code = "i=0; while [ $i -lt 50 ]; do cat /tmp/wave; i=$((i+1)); done"          # 5 s
    wave = tone(500, .096, 20000).tobytes(); sh(f"echo {base64.b64encode(wave[:192]).decode()} | base64 -d > /tmp/w0; for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do cat /tmp/w0; done > /tmp/w1; for i in 1 2 3 4 5 6 7 8 9 10; do cat /tmp/w1; done > /tmp/wave")
    behind(f"(sleep 3; {code}) | hat --limit -6.5 2> /tmp/hat.log"); tell(until(lambda: size() > before + 48000, 20), "it speaks")
    loud, may = get("loudest"), get("possible"); tell(900 < loud <= may <= 1900, f"at -6.5 dB: {loud} mV heard, {may} mV possible at most, nothing on the right output ({get('right')})")
    sh("killall -USR1 hat; true"); time.sleep(.3); tell(get("right") == 0, "the right output stays shut")
    sh("killall hat; true"); time.sleep(1); tell(get("rate") == 0, "and when it ends, the chip is off")
    print(f"{bad} BAD", flush=True); return bad > 0


if __name__ == "__main__": sys.exit(main())
