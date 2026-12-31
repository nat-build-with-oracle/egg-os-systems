#!/usr/bin/env python3
"""Speech to text in the finished system: what ./prove speech has no time for. On emulated Pis of its own, with the image of ./build.

  test/speech.py [PART ...]        all of them take about three quarters of an hour
    cards      a card without a model, and with an empty, cut, broken or foreign one; words.bin alone, broken, or of another model
    files      WAV files that do not know how long they are, or are cut off; and a loud room while the Pi hears a file
    off        what "speech off" stops, what does not come back with "speech on", and what a stranger in the network can read
    strangers  three computers at once: one answers, one is not there, one sends a byte a second or a gigabyte. The network goes away in
               the middle, and is back somewhere else
    pulled     somebody pulls the card out while the Pi reads its model, or a WAV file
    many       100 phrases, answered in all the ways that test/speech-server.py knows: does the memory stay as it is?
    rush       one sentence directly after the other: does anything get lost that nobody counts?
    start      with a model and without, in turn: how soon are picture, microphone and networks there?
    stop       the system breaks while three cores write down a phrase: the screen still says why
  --minutes N        so long is the rush (3)
  --clips FOLDER     its sentences: WAV files, 16000 Hz, one channel. If there is none: test/moon.wav again and again

It ends with 0 only if every line says ok. Without .work/ears.bin it tries what can be tried without a model. RPI_FLOW_NAME, RPI_FLOW_VIEW,
RPI_FLOW_WORK and RPI_FLOW_BOARD count as they do for ./run.
"""
import importlib.machinery, importlib.util, json, os, pathlib, random, re, shutil, statistics, struct, sys, threading, time, wave, zlib

LAB = pathlib.Path(__file__).resolve().parent.parent
PARTS = "cards files off strangers pulled many rush start stop".split()
failed = 0


def load():                                                    # ./run
    os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-speech-test")
    os.environ.setdefault("RPI_FLOW_VIEW", "6418")
    loader = importlib.machinery.SourceFileLoader("run", str(LAB / "run"))
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", loader))
    sys.dont_write_bytecode = True
    loader.exec_module(module)
    return module


def check(good, text):
    global failed
    failed += not good
    print(f"{'ok    ' if good else 'FAILED'} {part:6} {text}", flush=True)
    return good


def within(seconds, found):                                    # what found() says as soon as it says something, and after how long
    start = time.time()
    while not (r := found()) and time.time() - start < seconds:
        time.sleep(0.05)
    return r, time.time() - start


# ---- the card, the Pi, and the computer that writes down what it gets

def on_card(name, data=None):                                  # None: away with it
    if data is None:
        return pi.inside("mdel", "-i", "/pi/card.img@@4M", f"::{name}", check=False)
    (pi.RUN / "new-file").write_bytes(data)
    pi.inside("mcopy", "-o", "-i", "/pi/card.img@@4M", "/pi/new-file", f"::{name}")


def new(*settings, **files):
    """A Pi with a new card, and power on. files: name_wav=BYTES puts name.wav onto the card, ears_bin=None takes ears.bin away"""
    pi.rm()
    pi.new()
    for name, data in {"moon_wav": (LAB / "test/moon.wav").read_bytes(), **files}.items():
        on_card(name.replace("_", "."), data)
    pi.settings(*settings)
    pi.inside("python3", "-B", "/lab/test/speech-server.py", SERVER, detach=True)
    pi.power_on()
    pi.wait_for(lambda: pi.PROMPT in pi.serial(), 60, "shell")


def server(path, *more): return pi.inside("curl", "-s", "-m", "20", *more, f"http://{SERVER}{path}").stdout


def web(path): return pi.inside("curl", "-s", "-m", "20", f"http://{ADDRESS}{path}", check=False).stdout                    # as a stranger in the network sees it


def counts(): return json.loads(web("/state"))["speech"]       # pi.state() asks the shell, and that is busy as long as it hears a file


def writers(): return {w["name"]: w for w in pi.state()["speech"]["by"]}


def log(word): return [l for l in pi.serial().splitlines() if word in l and re.match(r"(flow> )*\[ *\d+\.\d\]", l)]


def loaded():                                                  # the Pi has looked at all of its model
    pi.wait_for(lambda: log("speech: words.bin" if WORDS else "is ready"), 600, "model")


def listens():
    pi.wait_for(lambda: (s := pi.state())["speech"]["on"] and s[NETWORK]["address"] and s["mic"]["there"], 60, "microphone and network")


def picture_goes_on():
    n = pi.state()["screen"]["frames"]
    return bool(within(20, lambda: pi.state()["screen"]["frames"] > n + 10)[0])


def quiet():                                                   # nobody has anything left to write down
    within(900, lambda: not any(w["busy"] for w in writers().values()))


def free():                                                    # MB. Connections that have ended keep a little for ten more seconds
    time.sleep(12)
    return float(re.search(r"([\d.]+) MB free", pi.ask("mem"))[1])


def wav(samples, rate=16000, says=None):                       # 16 bits, one channel. says: the length in its head, in bytes
    says = len(samples) if says is None else says
    head = struct.pack("<4sI4s", b"RIFF", min(36 + says, 0xffffffff), b"WAVE")
    return head + struct.pack("<4sIHHIIHH", b"fmt ", 16, 1, 1, rate, rate * 2, 2, 16) + struct.pack("<4sI", b"data", says) + samples


def moon():
    with wave.open(str(LAB / "test/moon.wav")) as w:
        return w.readframes(w.getnframes())


# ---- the parts

def cards():
    new(ears_bin=None, words_bin=None)
    r = within(20, lambda: log("speech: nobody could write it down"))
    s, heard = pi.state()["speech"], pi.ask("hear moon.wav")
    check(bool(r[0]) and not s["on"] and not s["by"] and "off" in heard and picture_goes_on(),
          "neither a model nor an address: the log says that nobody could write it down, and all the rest works")
    if not EARS:
        return print("--     cards  not tried: broken models. There is none, .work/ears.bin", flush=True)
    broken = bytearray(EARS)
    broken[len(EARS) // 2] ^= 4
    for name, ears, words, why in (
            ("ears.bin is empty", b"", None, None),
            ("half of ears.bin", EARS[:len(EARS) // 2], None, "broken"),
            ("one bit of ears.bin is wrong", bytes(broken), None, "broken"),
            ("ears.bin is a file of another kind", (LAB / "test/moon.wav").read_bytes(), None, "broken"),
            ("words.bin, but no ears.bin", None, WORDS or b"x", None)):
        new(ears_bin=ears, words_bin=words)
        r = within(600, lambda: log("speech: nobody could" if not why else "speech: ears.bin on the card is of no use"))
        heard = pi.ask("hear moon.wav", 60)
        good = r[0] and ("its model is of no use" in heard if why else "off" in heard)
        check(bool(good) and picture_goes_on(), f"{name}: \"{r[0] and r[0][0].partition('speech: ')[2]}\", after {r[1]:.0f} s")
    if not WORDS:
        return
    broken = bytearray(WORDS)
    broken[len(WORDS) // 2] ^= 4
    other = bytearray(WORDS)
    other[32] ^= 1                                             # the checksum of the tokens that it was made for
    other[12:16] = struct.pack("<I", zlib.crc32(other[16:]))
    for name, words, why in (("one bit of words.bin is wrong", bytes(broken), "broken"),
                             ("words.bin of another model", bytes(other), "another ears.bin")):
        new(words_bin=words)
        loaded()
        r = (log("speech: words.bin on the card is of no use") or [""])[0]
        text = (re.findall(r"(?m)^  Pi +[\d.]+ s  (.*)$", pi.ask("hear moon.wav", 200)) or [""])[0]
        check(why in r and len(text) > 60, f"{name}: \"{r.partition('speech: ')[2]}\", and the Pi writes without it: {text[:40]} ...")


def files():
    all_ = moon()
    voice = all_[:2 * (60 * 1024 + 1000)]                      # ends in the middle of a word, and 1000 samples after a whole block
    eight = bytearray(wav(bytes(16000)))
    eight[32:36] = struct.pack("<HH", 1, 8)                    # 8 bits
    new("send_to = test http://" + SERVER, ears_bin=None, words_bin=None, whole_wav=wav(voice), stream_wav=wav(voice, says=0xffffffff),
        cut_wav=wav(voice, says=len(all_)), eight_wav=bytes(eight), none_wav=wav(b"")[:12], noise_wav=random.Random(1).randbytes(40000),
        back_wav=wav(b"")[:12] + b"LIST" + struct.pack("<I", 2**32 - 8) + wav(voice)[12:])
    listens()

    def sound(name):                                           # what the computer in the network gets if the Pi hears this file
        n = len(json.loads(server("/got")))
        pi.ask(f"hear {name}.wav", 60)
        got = json.loads(server("/got"))[n:]
        return [g["sound"]["samples"] for g in got]
    whole = sound("whole")
    check(len(whole) == 1 and sound("stream") == whole and sound("cut") == whole,
          f"a WAV file that does not know its length, and one that is cut off: all {whole and whole[0]} samples up to the end are heard")
    r = [pi.ask(f"hear {name}.wav") for name in ("eight", "none", "noise", "back", "not-there")]
    check(all("no WAV file" in x for x in r[:4]) and "no such file" in r[4] and picture_goes_on(),
          "8 bits, an empty one, noise, a part so long that 32 bits lead back to its own beginning, and one that is not there: refused")

    # Loud steps in the room while the Pi hears a file: nothing of them may get into it
    loud = b"".join(struct.pack("<hh", v, v) for i in range(48000) for v in [30000 if i // 24 % 2 else -30000])
    n, room = len(json.loads(server("/got"))), []
    stop = threading.Event()

    def noise():
        while not stop.is_set():
            pi.play(loud)
    t = threading.Thread(target=noise)
    t.start()
    for i in range(12):
        pi.ask("hear whole.wav", 60)
        time.sleep(0.013 * i)
    stop.set()
    t.join()
    clean = [g["sound"] for g in json.loads(server("/got"))[n:] if g["sound"]["samples"] == whole[0]]
    loudest = max((s["loudest"] for s in clean), default=0)
    check(len(clean) >= 12 and loudest < 29000,
          f"12 times the same file while the room is loud: {len(clean)} times the same length, loudest {loudest} (the room: 30000)")


def many():
    piece = moon()[2 * 8000:2 * 24000] + bytes(2 * 14000)      # a second of voice, and a pause
    new("send_to = test http://" + SERVER, ten_wav=wav(piece * 10), hundred_wav=wav(piece * 100))
    listens()
    if EARS:
        loaded()
    ways = [w for w in json.loads(server("/list")) if not re.match("deaf|never|lazy|drip|slow", w)]
    pi.ask("hear ten.wav", 600)
    before, was = free(), writers()
    server("/plan", "-X", "PUT", "-d", " ".join((ways * 100)[:100] + ["right"]))
    t = time.time()
    pi.ask("hear hundred.wav", 1800)
    t = time.time() - t
    after, w = free(), writers()
    n = {name: [w[name][k] - was[name][k] for k in ("written", "failed")] for name in w}
    check(all(sum(v) == 100 for v in n.values()) and not any(x["lost"] for x in w.values()),
          f"100 phrases in {t:.0f} s, the server answers in {len(ways)} ways: "
          + ", ".join(f"{name} has {a} written, {b} failed" for name, (a, b) in n.items()))
    check(before - after < 0.1, f"memory: {before:.2f} MB free before, {after:.2f} MB after them")
    check("น้ำแข็ง" in pi.ask("hear moon.wav", 200), "the next sentence is written down as ever")


def aloud(samples, quiet=1.0):                                 # for the microphone, 48000 Hz and two channels, by steps: good enough here
    return b"".join(struct.pack("<h", v) * 6 for (v,) in struct.iter_unpack("<h", samples)) + bytes(int(48000 * quiet) * 4)


def texts(answer): return {m[1]: (float(m[2]), m[3]) for m in re.finditer(r"(?m)^  (\w+) +([\d.]+) s  ?(.*)$", answer)}


def letters():                                                 # so many pixels have the colour of a text on the picture
    pi.picture("letters.ppm")
    n = (pi.RUN / "letters.ppm").read_bytes().count(b"\xf4\xec\xd8")
    return n if n > 99 else 0                                  # a few may be in the orb


def off():
    hidden = "nobody-may-read-this"
    ten = (moon()[2 * 8000:2 * 24000] + bytes(2 * 14000)) * 10
    new(f"send_to = test http://{SERVER}/v1/audio/transcriptions?key={hidden}", ears_bin=None, words_bin=None, ten_wav=wav(ten))
    listens()
    said = pi.ask("hear moon.wav", 60)
    text = texts(said).get("test", (0, ""))[1]
    places = {"/state": web("/state"), "/": web("/"), "/log": web("/log"), "the log": pi.ask("log"), "flow.txt in the shell": pi.ask("cat flow.txt")}
    check(len(text) > 20 and all(places.values()) and not any(x in p for p in places.values() for x in (hidden, text[:12], "starry-night")),
          f"neither what was said nor the key of the server nor the password of the Wi-Fi stands in {', '.join(places)}")
    def phrases(): return counts()["phrases"]
    n = len(re.findall(r"(?m)^\d+: ", pi.ask("hear ten.wav", 200)))
    check(n == 10, f"a file with ten phrases: the shell shows {n} of them")
    pi.press(["f1"])                                           # the other shell, on the screen: the order stands there already, only Enter is missing
    pi.type_text("speech off")
    first, answer = phrases(), []
    t = threading.Thread(target=lambda: answer.append(pi.ask("hear ten.wav", 200)))
    t.start()
    within(60, lambda: phrases() >= first + 2)
    pi.type_text("\n")
    t.join()
    n = phrases() - first
    quiet()
    time.sleep(2)
    check('"speech off" has stopped it' in answer[0] and n < 8 and phrases() == first + n, f"\"speech off\" in the other shell while a file is heard: it ends after {n} of ten phrases")
    pi.press(["f1"])
    pi.ask("speech on")

    within(30, lambda: not letters())
    first, n = phrases(), len(json.loads(server("/got")))
    server("/plan", "-X", "PUT", "-d", "slow/15 right")
    pi.play(aloud(moon()) * 2)                                 # the second one waits, because the server needs its time for the first
    within(20, lambda: phrases() >= first + 2)
    lost = writers()["test"]["lost"]
    pi.ask("speech off")
    quiet()
    time.sleep(1)
    got, w = len(json.loads(server("/got"))) - n, writers()["test"]
    check(got == 1 and w["lost"] == lost + 1 and "switched off" in pi.ask("said"), f"\"speech off\" while the second of two sentences waits: the server gets {got} of them")
    pi.play(aloud(moon()))
    pi.ask("speech on")
    time.sleep(2)
    check(not letters() and phrases() == first + 2, "\"speech on\" again: nothing of what was said before comes back onto the screen")
    server("/plan", "-X", "PUT", "-d", "right")
    pi.play(aloud(moon()))
    check(bool(within(30, letters)[0]), "and the next sentence is there")


# What test/speech-server.py cannot do: it never stops
ENDLESS = """import asyncio, sys
async def answer(r, w, first, piece, pause):
    try:
        head = await r.readuntil(b'\\r\\n\\r\\n')
        await r.readexactly(int(head.lower().split(b'content-length:')[1].split(b'\\r')[0]))
        w.write(b'HTTP/1.1 200 OK\\r\\n' + first + b'\\r\\n{"text": "')
        for _ in range(1000000000 // len(piece)):
            w.write(piece)
            await w.drain()
            await asyncio.sleep(pause)
    except (OSError, asyncio.IncompleteReadError):
        pass
async def main():
    await asyncio.start_server(lambda r, w: answer(r, w, b'', b'a', 1), sys.argv[1], 6421)
    await asyncio.start_server(lambda r, w: answer(r, w, b'Content-Length: 1000000000\\r\\n', b'\\\\u0e01' * 10000, 0), sys.argv[1], 6422)
    await asyncio.Event().wait()
asyncio.run(main())"""


def network(up):                                               # the first one that the board has
    if NETWORK == "ethernet":
        pi.qmp("set_link", name="cable", up=up)
    else:
        pi.qmp("qom-set", path=pi.AIR, property="up", value=up)


def strangers():
    room, tap = SERVER.split(":")[0], "tap0" if NETWORK == "ethernet" else "tap1"

    def three(**addresses):
        new("\r\n".join(f"send_to = {name} http://{at}" for name, at in addresses.items()), ears_bin=None, words_bin=None)
        pi.inside("python3", "-c", ENDLESS, room, detach=True)
        listens()
    three(right=SERVER, nobody=room[:-1] + "99:6417", slowly=room + ":6421")
    n, t = pi.state()["screen"]["frames"], time.time()
    pi.play(aloud(moon()))
    r = within(20, lambda: writers()["right"]["written"])
    first = writers()
    check(bool(r[0]) and first["slowly"]["busy"], f"one answers, one is not there, one sends a byte a second: the first text is there after {first['right']['ms'] / 1000:.1f} s")
    quiet()
    s, w = texts(pi.ask("said")), writers()
    fps = (pi.state()["screen"]["frames"] - n) / (time.time() - t)
    check(w["nobody"]["failed"] == w["slowly"]["failed"] == 1 and "too long" in s["slowly"][1] and s["slowly"][0] < 35,
          f"the others: \"{s['nobody'][1]}\" after {s['nobody'][0]} s, \"{s['slowly'][1]}\" after {s['slowly'][0]} s; {fps:.1f} pictures a second meanwhile")

    three(right=SERVER, giga=room + ":6422")
    pi.ask("hear moon.wav", 90)                                # the first time it takes memory, which it uses again after that
    before = free()
    s = [texts(pi.ask("hear moon.wav", 90)) for _ in range(3)]
    check(all(x["right"][0] < 10 and x["giga"][1] for x in s) and before - free() < 0.1,
          f"one sends a gigabyte, three times: \"{s[0]['giga'][1][:30]}\", the other text is there after {', '.join(str(x['right'][0]) for x in s)} s, and so is the memory")

    server("/plan", "-X", "PUT", "-d", "lazy/60 right")        # it takes 60 KB a second, so the phrase needs some seconds
    pi.play(aloud(moon()))
    within(20, lambda: writers()["right"]["busy"])
    time.sleep(1)
    network(False)
    r = within(60, lambda: not writers()["right"]["busy"])
    s = texts(pi.ask("said"))["right"]
    check(bool(r[0]) and writers()["right"]["failed"] == 1 and s[0] < 45, f"the network goes away in the middle: \"{s[1]}\", {s[0]} s after the last word")
    pi.inside("sh", "-c", "kill $(pidof dnsmasq); sleep 0.5; dnsmasq --interface=" + tap + " --bind-interfaces --except-interface=lo --user=root --dhcp-leasefile=/tmp/leases2 "
              f"--no-resolv --no-hosts --dhcp-range={room[:-1]}30,{room[:-1]}50,1h --dhcp-authoritative", user="root")
    network(True)
    r = within(90, lambda: (a := pi.state()[NETWORK]["address"]) and a != ADDRESS and a)
    s = texts(pi.ask("hear moon.wav", 90)).get("right", (0, ""))
    check(bool(r[0]) and len(s[1]) > 20, f"it is back where the Pi gets another address, {r[0]}: the next sentence is written down after {s[0]} s")


def pulled():
    if EARS:
        new("send_to = test http://" + SERVER)
        free = pi.state()["memory_mb"]["free"]
        within(90, lambda: pi.state()["memory_mb"]["free"] < free - 30)       # it takes the memory for the model, then it reads it
        time.sleep(1)
        early = not log("is ready")
        pi.card_out()
        r = within(60, lambda: log("speech: ears.bin on the card is of no use"))
        check(early and bool(r[0]) and picture_goes_on(), f"the card comes out while ears.bin is read: \"{r[0] and r[0][0].partition('speech: ')[2]}\", and the picture goes on")
        pi.play(aloud(moon()))
        r = within(30, lambda: writers()["test"]["written"])
        check(bool(r[0]), "the computer in the network still writes down what is said")
        pi.card_in()
        check("moon.wav" in pi.ask("ls") + pi.ask("ls") and "น้ำแข็ง" in pi.ask("hear moon.wav", 60), "it is in again: its files are there")
    else:
        print("--     pulled not tried: while ears.bin is read. There is none, .work/ears.bin", flush=True)
    long_ = wav((moon() + bytes(32000)) * 12)
    new("send_to = test http://" + SERVER, ears_bin=None, words_bin=None, long_wav=long_)
    listens()
    said = []
    t = threading.Thread(target=lambda: said.append(pi.ask("hear long.wav", 300)))
    t.start()
    within(60, lambda: counts()["phrases"] >= 3)
    pi.card_out()
    t.join()
    check("the card does not answer" in said[0] and texts(said[0]) and picture_goes_on(), f"it comes out in the middle of a WAV file: \"{said[0].strip().splitlines()[-1]}\"")
    pi.card_in()


# In the tool box, which has numpy. All sentences in a row, for the microphone and as they should arrive
TRACK = """import glob, json, numpy as np, struct, sys
seconds, gap, out, files = float(sys.argv[1]), float(sys.argv[2]), [], sorted(glob.glob(sys.argv[3]))
def read(path):
    d = open(path, 'rb').read(); at, kind = 12, (1, 16)
    while at + 8 <= len(d):
        name, n = d[at:at + 4], struct.unpack_from('<I', d, at + 4)[0]
        if name == b'fmt ':
            kind = struct.unpack_from('<H', d, at + 8)[0], struct.unpack_from('<H', d, at + 22)[0]
            assert struct.unpack_from('<HI', d, at + 10) == (1, 16000), path + ' is not one channel with 16000 Hz'
        if name == b'data':
            d = d[at + 8:at + 8 + n]
            return np.frombuffer(d, '<f4') * 32767 if kind == (3, 32) else np.frombuffer(d, '<i2').astype('f4')
        at += 8 + n + (n & 1)
np.random.default_rng(5).shuffle(files)
places, at, k = [], 16000, 0
out.append(np.zeros(16000))
while at < seconds * 16000:
    x = read(files[k % len(files)]); k += 1
    places.append((at, at + len(x), files[(k - 1) % len(files)].split('/')[-1]))
    out += [x, np.zeros(int(gap * 16000))]
    at += len(x) + int(gap * 16000)
x = np.clip(np.concatenate(out + [np.zeros(32000)]), -32768, 32767)
x.astype('<i2').tofile('/pi/track.raw')
with open('/pi/track48.raw', 'wb') as f:
    for i in range(0, len(x) - 1, 160000):                     # little by little: the emulator needs the memory
        part = x[i:i + 160001]
        y = np.interp(np.arange(3 * len(part) - 3) / 3, np.arange(len(part)), part)
        f.write(np.repeat(y.astype('<i2'), 2).tobytes())
json.dump(places, open('/pi/places.json', 'w'))
print(len(places), round(len(x) / 960000, 1))"""

# Finds every phrase that arrived in what the microphone was given, one after the other. What of the voices is in none of them? The
# emulated microphone stumbles when this computer has too much to do: then there is a gap in a phrase, and the rest of it comes some ms
# later. That is no loss. So each half second is looked up for itself, and then each 30 ms at the places where halves were found
COVER = """import json, numpy as np, sys
x = np.fromfile('/pi/track.raw', '<i2').astype('f4')
places, n, f = json.load(open('/pi/places.json')), int(sys.argv[1]), 480
there, at, bad, gaps = np.zeros(len(x) // f, int), 0, [], 0
def find(part, p, near=0):                                     # near: the first place that is about as good as the best
    size = 1 << int(len(part) + len(p)).bit_length()
    c = np.fft.irfft(np.fft.rfft(part, size) * np.conj(np.fft.rfft(p, size)), size)
    c = c[:max(len(part) - len(p), 0) + 1]
    sums = np.concatenate([[0], np.cumsum(part.astype('f8') ** 2)])
    c = c / np.sqrt((sums[len(p):len(p) + len(c)] - sums[:len(c)] + 1) * (p @ p + 1))
    return int(np.argmax(c >= c.max() - near)), float(c.max())
for i in range(n):
    p = np.fromfile(f'/pi/got-{i}.raw', '<i2').astype('f4')
    a = max(0, at - 32000)
    k = a + find(x[a:at + len(p) + 90 * 16000], p, 0.01)[0]    # without --clips the same sentence comes again and again
    begins = []
    for j in range(0, len(p) - 7999, 8000):
        b = max(0, k + j - 24000)
        o, c = find(x[b:k + j + 32000], p[j:j + 8000])
        if c > 0.9 and b + o - j not in begins: begins.append(b + o - j)
    if not begins: bad.append(i); continue
    gaps += len(begins) - 1
    got = np.zeros(len(there), bool)
    for o in begins:
        t = np.arange(max(0, -(-o // f)), min(len(there), (o + len(p)) // f))
        u, v = x[(t[:, None] * f + np.arange(f))], p[(t[:, None] * f + np.arange(f)) - o]
        got[t] |= (u * v).sum(1) > 0.7 * np.sqrt((u * u).sum(1) * (v * v).sum(1) + 1)
    there += got; at = begins[-1] + len(p)
loud = np.sqrt((x[:len(there) * f].reshape(-1, f) ** 2).mean(1))
lost, edges, voice, twice = [], 0, 0, 0
for a, b, name in places:
    l, s = loud[a // f:b // f], there[a // f:b // f]
    v = l > np.percentile(l, 95) / 10
    voice += v.sum(); twice += (v & (s > 1)).sum()
    away = float((v & (s == 0)).sum()) * f / 16000
    if away < 0.5: edges += away
    else: lost.append((name, round(away, 2), round(a / 16000, 1)))
sec = lambda k: round(float(k) * f / 16000, 1)
print(json.dumps({'voice': sec(voice), 'lost': lost, 'edges': round(edges, 1), 'twice': sec(twice), 'bad': bad, 'gaps': gaps}))"""


def rush():
    new("send_to = test http://" + SERVER)
    if CLIPS:
        (pi.RUN / "clips").mkdir()
        for f in random.Random(5).sample(CLIPS, min(len(CLIPS), int(MINUTES * 12) + 1)):
            shutil.copy(f, pi.RUN / "clips")
    r = pi.inside("python3", "-c", TRACK, str(MINUTES * 60), "0.7", "/pi/clips/*.wav" if CLIPS else "/lab/test/moon.wav", check=False)
    if r.returncode:
        return check(False, r.stderr.strip().splitlines()[-1])
    sentences, minutes = r.stdout.split()
    listens()
    if EARS:
        loaded()
    n, t = pi.state()["screen"]["frames"], time.time()
    pi.play((pi.RUN / "track48.raw").read_bytes())
    took, pictures = time.time() - t, pi.state()["screen"]["frames"] - n
    quiet()
    s, got = pi.state(), json.loads(server("/got"))
    for i, g in enumerate(got):
        pi.inside("sh", "-c", f"curl -s http://{SERVER}/got/{i}.wav | tail -c +45 > /pi/got-{i}.raw")
    found = json.loads(pi.inside("python3", "-c", COVER, str(len(got))).stdout)
    n, missing = s["speech"]["phrases"], sum(l[1] for l in found["lost"])
    late = [float(l.partition("too late, ")[2].split()[0]) for l in log("too late")]                  # core 0 has said so
    # a hundredth may go: short words of a quiet voice after a loud one, which phrase.c takes for no voice
    check(missing <= 0.01 * found["voice"] + sum(late) + 0.3 * len(late) and not found["bad"] and found["twice"] < 0.5 and len(got) == n,
          f"{sentences} sentences in {minutes} minutes, 0.7 s between them ({took / 60:.1f} minutes here): {n} phrases, the server gets "
          f"{len(got)}, and of {found['voice']} s of voices it misses {missing:.1f} s {found['lost'][:5] or ''} {found['bad'][:5] or ''} "
          f"and {found['edges']:.1f} s at the edges, which count as silence; the emulated microphone stumbled {found['gaps']} times")
    for name, w in writers().items():
        check(w["written"] + w["failed"] + w["lost"] == n and not (name == "test" and w["written"] != n),
              f"{name}: {w['written']} written, {w['lost']} lost because the next ones came too soon, {w['failed']} failed; "
              f"together the {n} phrases")
    busy = os.getloadavg()[0] / os.cpu_count()
    check(not late or busy > 1, f"core 0 was too late for {sum(late):.1f} s of the sound, {pictures / took:.1f} pictures a second meanwhile"
          + f" (this computer has {busy:.1f} times as much to do as cores)" * (busy > 1))


def start():
    times = {True: [], False: []}
    for turn in range(3):
        for model in (True, False) if EARS else (False,):
            pi.rm()
            pi.new()
            if not model:
                on_card("ears.bin")
                on_card("words.bin")
            since, seen = pi.power_on(), {}

            def asks():                                        # a strange computer in the network
                r = within(90, lambda: not pi.inside("ping", "-c", "1", "-W", "1", ADDRESS, user="root", check=False).returncode)
                if r[0]:
                    seen["first ping"] = time.time() - since
            t = threading.Thread(target=asks)
            t.start()
            pi.wait_for(lambda: pi.PROMPT in pi.serial(), 60, "shell")

            def look():
                s, at = pi.state(), time.time() - since
                there = {"picture": s["screen"]["frames"], "microphone": s["mic"]["there"], "Wi-Fi": s["wifi"]["address"]}
                if NETWORK == "ethernet":
                    there["Ethernet"] = s["ethernet"]["address"]
                for what in there:
                    if there[what]:
                        seen.setdefault(what, at)
                return all(there.values())
            pi.wait_for(look, 90, "networks and microphone")
            t.join()
            times[model].append(seen)
    middle = {m: {k: statistics.median(t.get(k, 99) for t in ts) for k in ts[0]} for m, ts in times.items() if ts}
    good = not EARS or all(middle[True][k] < middle[False][k] * 1.5 + 1 for k in middle[False])
    for m, ts in middle.items():
        check(good, f"{'with a model on the card:   ' if m else 'without a model on the card:'} "
              + ", ".join(f"{k} {ts[k]:.1f} s" for k in sorted(ts, key=ts.get)) + " after power on")


def stop():
    if not EARS:
        return print("--     stop   not tried: there is no model, .work/ears.bin", flush=True)
    new()
    listens()
    loaded()
    pi.play(aloud(moon()))
    works = within(20, lambda: any(w["busy"] for w in writers().values()))
    with pi.connect("serial.sock") as port:
        port.sendall(b"crash\n")
    r = within(20, lambda: re.search(r"Synchronous exception .*0xDEAD00000000", pi.serial()))
    time.sleep(3)
    pi.picture("a.png")
    time.sleep(2)
    pi.picture("b.png")
    time.sleep(1)
    c = json.loads(pi.inside("python3", "-I", "/lab/tools/compare.py", "/pi/a.png", "/pi/b.png").stdout)
    check(bool(works[0] and r[0]) and c["differ"] == 0 and 20 < c["bright"][0] < 60,
          "it breaks while the model thinks: the serial port and the screen say why, and nothing moves any more")


if __name__ == "__main__":
    args = sys.argv[1:]
    if "-h" in args or "--help" in args:
        sys.exit(print(__doc__))
    MINUTES, CLIPS = 3.0, []
    for option in ("--minutes", "--clips"):
        if option in args:
            i = args.index(option)
            value, args[i:i + 2] = args[i + 1], []
            if option == "--minutes":
                MINUTES = float(value)
            else:
                CLIPS = sorted(pathlib.Path(value).glob("**/*.wav"))
    if set(args) - set(PARTS):
        sys.exit(__doc__)
    pi = load()
    room = pi.BOARDS[pi.BOARD]["room"]                         # that computer is on the first network that the board has
    SERVER, ADDRESS, NETWORK = room + ":6417", room[:-1] + "15", "ethernet" if pi.BOARD == "4" else "wifi"
    EARS, WORDS = ((pi.WORK / name).read_bytes() if (pi.WORK / name).exists() else None for name in ("ears.bin", "words.bin"))
    for part in args or PARTS:
        try:
            globals()[part]()
        except SystemExit as e:                                # ./run says so if something does not come in time
            check(False, str(e))
        finally:
            if pi.RUN.exists() and (pi.RUN / "serial.log").exists():
                shutil.copy(pi.RUN / "serial.log", pi.WORK / f"speech-{part}.log")
            pi.rm()
    print("all is well" if not failed else f"{failed} FAILED", flush=True)
    sys.exit(bool(failed))
