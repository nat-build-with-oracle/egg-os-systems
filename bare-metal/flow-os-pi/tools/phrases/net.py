#!/usr/bin/env python3
"""The net in src/core/phrase.c that knows a voice when it hears one: how phrase-net.h was made. Needs gcc, numpy, scipy, soundfile, pyarrow, onnxruntime
and the package silero-vad (no graphics card, no torch), 25 GB of disk, 1 GB of memory. FOLDER is a place of your own for the sounds.

  net.py get FOLDER         public collections of sounds: FLEURS (Thai sentences), FSD50K, DEMAND, a part of FMA. 10 GB
  net.py sounds FOLDER      decodes them once. Where somebody speaks in the sentences is what Silero says to them, clean as they are
  net.py mix FOLDER [N]     20 hours of sentences and single words among everything else that a room can sound like, N processes at a time
  net.py train FOLDER       train.c: ten minutes on one core
  net.py export FOLDER      -> src/core/phrase-net.h. 8 bits for a weight
"""
import collections, csv, ctypes, glob, io, json, math, os, random, subprocess, sys, tarfile, time, zipfile
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RATE, STEP, IN = 16000, 160, 49                                # IN: see phrase.c, look()
SECONDS, STEPS = 30, 3000                                      # one piece of the material
# the net: so many numbers, the distances of its layers; it says what was AHEAD steps ago
WIDE, APART, AHEAD = 48, (1, 2, 4, 8, 16, 32), 16
ROOMS = "DKITCHEN DLIVING OHALLWAY PRESTO STRAFFIC TCAR TMETRO".split()                # the others are for tests


def db(v): return 10 ** (np.asarray(v) / 20)


def loud(x):                                                   # rms of the loudest 60 % of its pieces of 20 ms
    e = np.sort((x[: len(x) // 320 * 320].reshape(-1, 320).astype(np.float64) ** 2).mean(1))[::-1]
    return np.sqrt(e[: max(1, int(len(e) * 0.6))].mean() + 1e-20)


def pcm(x): return np.clip(np.floor(np.asarray(x) * 32768 + 0.5), -32768, 32767).astype(np.int16)


# ---- get

def get(d):
    hf, demand = "https://huggingface.co/datasets", "https://zenodo.org/records/1227121/files"

    def fetch(url, to):
        os.makedirs(os.path.dirname(to), exist_ok=True)
        if not os.path.exists(to):
            subprocess.run(["curl", "-sSfL", "--retry", "6", "--retry-delay", "10", "--retry-all-errors", "-A", "curl/8", "-o", to + ".part", url], check=True)
            os.rename(to + ".part", to)
    for s in ("train", "dev"): fetch(f"{hf}/google/fleurs/resolve/main/data/th_th/audio/{s}.tar.gz", f"{d}/fleurs/{s}.tar.gz")
    fetch(f"{hf}/benjamin-paine/free-music-archive-commercial-16khz-full/resolve/main/data/train-00000-of-00013.parquet", f"{d}/fma/0.parquet")
    for r in ROOMS: fetch(f"{demand}/{r}_16k.zip?download=1", f"{d}/demand/{r}.zip")
    fetch(f"{hf}/Fhrozen/FSD50k/resolve/main/labels/dev.csv", f"{d}/fsd50k/dev.csv")
    fetch(f"{hf}/Fhrozen/FSD50k/resolve/main/metadata/dev_clips_info_FSD50K.json", f"{d}/fsd50k/info.json")
    for name, _ in chosen(d): fetch(f"{hf}/Fhrozen/FSD50k/resolve/main/clips/dev/{name}.wav", f"{d}/fsd50k/dev/{name}.wav")


# clips of FSD50K: free ones (CC0, CC-BY) without any human voice, more of what stands on a desk
def chosen(d):
    voice = set("Human_voice Speech Singing Laughter Shout Yell Whispering Chatter Crowd Cheering Child_speech_and_kid_speaking Conversation Speech_synthesizer Screaming "
                "Crying_and_sobbing Male_speech_and_man_speaking Female_speech_and_woman_speaking Male_singing Female_singing Giggle Chuckle_and_chortle Human_group_actions Applause".split())
    often = dict(Typing=170, Computer_keyboard=110, Typewriter=60, Mechanical_fan=80, Printer=70, Knock=70, Tap=70, Dishes_and_pots_and_pans=70, Cutlery_and_silverware=60, Door=60,
                 Drawer_open_or_close=50, Telephone=70, Ringtone=60, Alarm=60, Microwave_oven=60, Music=260, Mechanisms=60, Cough=60, Breathing=60, Sneeze=30, Walk_and_footsteps=60,
                 Clapping=50, Finger_snapping=40, Writing=60, Crumpling_and_crinkling=60, Buzz=50, Hiss=50, Engine=50, Car_passing_by=40, Traffic_noise_and_roadway_noise=50, Train=40,
                 Clock=50, Tick=40, Rain=40, Wind=40, Dog=60, Cat=50, Bird=60, Chewing_and_mastication=40, Camera=40)
    info = json.load(open(f"{d}/fsd50k/info.json"))
    rows = list(csv.DictReader(open(f"{d}/fsd50k/dev.csv")))
    random.Random(5).shuffle(rows)
    have, out = collections.Counter(), []
    for r in rows:
        labels, licence = r["labels"].split(","), info[r["fname"]]["license"]
        if voice & set(labels) or not ("publicdomain" in licence or "/by/" in licence): continue
        if any(have[l] < often.get(l, 14) for l in labels if l not in ("Musical_instrument", "Domestic_sounds_and_home_sounds")):
            out.append((r["fname"], r["labels"]))
            have.update(labels)
    return out


# ---- sounds: one file of 16-bit samples and an index, so that several mixers can map it and need no memory of their own

def decoded(b):
    import soundfile
    from scipy import signal
    x, r = soundfile.read(io.BytesIO(b) if isinstance(b, bytes) else b, dtype="float32", always_2d=True)
    g = math.gcd(r, RATE)
    return x[:, 0] if r == RATE else signal.resample_poly(x[:, 0], RATE // g, r // g).astype(np.float32)


def silero(x):                                                 # float32 -> how sure, for each step of 10 ms; twice, half a window apart
    import onnxruntime
    import silero_vad
    if not hasattr(silero, "net"):
        o = onnxruntime.SessionOptions()
        o.intra_op_num_threads = o.inter_op_num_threads = 1
        silero.net = onnxruntime.InferenceSession(glob.glob(f"{os.path.dirname(silero_vad.__file__)}/data/silero_vad_16k_sequence.onnx")[0], o, providers=["CPUExecutionProvider"])
    steps, out = len(x) // STEP, 0
    for late in (0, 256):
        y = np.concatenate([np.zeros(64 + (512 - late) % 512, np.float32), x, np.zeros(1024, np.float32)])
        w = np.lib.stride_tricks.sliding_window_view(y[: 64 + (len(y) - 64) // 512 * 512], 576)[::512]
        p = silero.net.run(None, {"input": np.ascontiguousarray(w), "h": np.zeros((1, 1, 128), np.float32), "c": np.zeros((1, 1, 128), np.float32)})[0]
        out = out + p[np.minimum((np.arange(steps) * STEP + 80 + (512 - late) % 512) // 512, len(p) - 1)] / 2
    return out


def sounds(d):
    import pyarrow.parquet as pq
    index, at = {"train": [], "dev": [], "event": [], "room": [], "music": []}, 0
    with open(f"{d}/sounds.i16", "wb") as f, open(f"{d}/sounds.u8", "wb") as g:         # .u8: whether somebody speaks, for each step
        def put(kind, y, p=None, more=""):
            nonlocal at
            y = y[: len(y) // STEP * STEP]
            if len(y) < 4 * STEP or not y.any(): return
            y.tofile(f)
            (np.zeros(len(y) // STEP, np.uint8) if p is None else p[: len(y) // STEP]).tofile(g)
            index[kind].append((at, len(y), float(loud(y / 32768.0)), more))
            at += len(y)
        for s in ("train", "dev"):
            with tarfile.open(f"{d}/fleurs/{s}.tar.gz") as t:
                for m in t:
                    if not m.name.endswith(".wav"): continue
                    x = decoded(t.extractfile(m).read())
                    p = silero(x)
                    on = np.flatnonzero(p > 0.5)
                    if len(on) < 10: continue
                    a, b = max(0, on[0] - 8), min(len(p), on[-1] + 9)
                    put(s, pcm(x[a * STEP: b * STEP]), (np.clip(p[a:b], 0, 1) * 255).astype(np.uint8))
        fit = lambda x: pcm(np.asarray(x, np.float64) * 0.7 / (np.abs(x).max() + 1e-9))
        for name, labels in chosen(d): put("event", fit(decoded(f"{d}/fsd50k/dev/{name}.wav")[: 15 * RATE]), None, labels)
        for r in ROOMS:
            z = zipfile.ZipFile(f"{d}/demand/{r}.zip")
            put("room", fit(decoded(z.read([n for n in z.namelist() if n.endswith("ch01.wav")][0]))))
        have = 0
        for b in pq.ParquetFile(f"{d}/fma/0.parquet").iter_batches(batch_size=1, columns=["audio"]):
            x = decoded(b.column(0)[0].as_py()["bytes"])
            k = min(len(x), 60 * RATE)                         # a minute out of the middle of each
            put("music", fit(x[(len(x) - k) // 2:][:k]))
            have += k
            if have > 6 * 3600 * RATE: break
    json.dump(index, open(f"{d}/sounds.json", "w"))
    print({k: (len(v), f"{sum(n for _, n, _, _ in v) / RATE / 3600:.1f} h") for k, v in index.items()})


# ---- mix

class Mixer:
    def __init__(self, d, seed, voices):
        self.R, self.who = np.random.default_rng(seed), voices
        self.x, self.p = np.memmap(f"{d}/sounds.i16", np.int16, "r"), np.memmap(f"{d}/sounds.u8", np.uint8, "r")
        self.index = json.load(open(f"{d}/sounds.json"))
        desk = ("Typing", "Typewriter", "keyboard,", "Mechanical_fan", "Printer", "Dishes", "Cutlery", "Door", "Tap", "Knock")
        self.weights = np.array([2.0 if any(w in n for w in desk) else 1.0 for *_, n in self.index["event"]])
        self.weights /= self.weights.sum()

    def sound(self, kind, i, a=0, n=1 << 40):                  # float64, its loud parts at 1
        at, length, level, _ = self.index[kind][i]
        return self.x[at + a: at + min(length, a + n)] / (32768.0 * level)

    def chain(self, kind, n):                                  # pieces, one after the other
        out, have, R = [], 0, self.R
        while have < n:
            i = int(R.integers(len(self.index[kind])))
            out.append(self.sound(kind, i, int(R.integers(max(1, self.index[kind][i][1] - n // 2))), int(R.integers(n // 4, n + 1))))
            have += len(out[-1])
        return np.concatenate(out)[:n]

    def colour(self, x):                                       # another microphone, another place: a gentle random curve
        R, f = self.R, np.fft.rfftfreq(len(x), 1 / RATE)
        curve = np.interp(np.log2(np.maximum(f, 40) / 40), np.linspace(0, 7.7, 8), R.uniform(-6, 6, 8))
        if R.random() < .3: curve -= 24 * np.maximum(0, np.log2(R.uniform(60, 250) / np.maximum(f, 10)))       # no bass
        if R.random() < .12: curve -= 60 * np.maximum(0, np.log2(np.maximum(f, 1) / R.uniform(3400, 7000)))    # a telephone
        return np.fft.irfft(np.fft.rfft(x) * db(np.maximum(curve, -80)), len(x))

    def echo(self, x):                                         # a room around it: noise that fades
        from scipy import signal
        R = self.R
        n = int(R.uniform(0.1, 0.9) * RATE)
        h = R.standard_normal(n) * 10 ** (-3 * np.arange(n) / n) * db(-R.uniform(3, 20)) / np.sqrt(n / 14)
        h[: int(R.uniform(1, 10) * 16)] = 0
        h[0] = 1
        return signal.fftconvolve(x, h)[: len(x)]

    # notes, one after the other: toys, telephones, machines that beep, songs without words
    def tune(self, n):
        R, x, at = self.R, np.zeros(n), 0
        scale = R.choice([110, 220, 440, 880]) * 2 ** (np.sort(R.choice(24, int(R.integers(1, 9)), replace=False)) / 12)
        many, soft, fades, shakes, beat = int(R.integers(1, 12)), R.uniform(.5, 2.5), R.uniform(0, 8), R.uniform(0, .02) * (R.random() < .4), R.uniform(.06, .8)
        while at < n:
            long = int(beat * R.choice([.5, 1, 1, 1, 2]) * RATE)
            t = np.arange(min(int(long * R.uniform(.5, 1.6)), n - at)) / RATE
            if R.random() < .85 and len(t):
                for f in R.choice(scale, int(R.choice([1, 1, 1, 2, 3]))):
                    turn = 2 * np.pi * f * (t + shakes / 30 * np.sin(2 * np.pi * 5 * t))
                    x[at: at + len(t)] += sum(np.sin(k * turn) / k ** soft for k in range(1, many + 1) if k * f < 7800) * np.exp(-fades * t) * np.minimum(1, t * 200) * np.minimum(1, (t[-1] - t) * 200)
            at += long
        return x

    def bed(self, n):                                          # a noise that goes on, rms 1
        R, k, t = self.R, self.R.random(), np.arange(n) / RATE
        if k < .21:
            f = np.fft.rfftfreq(n, 1 / RATE)
            x = np.fft.irfft(np.fft.rfft(R.standard_normal(n)) / np.maximum(f, R.uniform(30, 400)) ** R.uniform(0, 1.6), n)
            if R.random() < .4: x = x * (1 + R.uniform(0, .6) * np.sin(2 * np.pi * R.uniform(.3, 12) * t))
            if R.random() < .3:
                f0 = R.uniform(40, 400)
                x = x / x.std() + R.uniform(.1, 2) * sum(np.sin(2 * np.pi * f0 * j * t + j * j) / j ** R.uniform(.5, 2) for j in range(1, 8))
        elif k < .41: x = self.chain("room", n)
        elif k < .64: x = self.chain("music", n)
        elif k < .73: x = self.tune(n)
        else:                                                  # many people who do not speak to us
            x = np.zeros(n)
            for _ in range(int(R.integers(3, 9))): x += self.chain(self.who, n) * db(R.uniform(-6, 0))
            x = self.echo(x)
        if R.random() < .15:                                   # switched on or off
            r = np.clip((np.arange(n) - int(R.uniform(.1, .9) * n)) / (int(R.uniform(.001, .5) * RATE) + 1), 0, 1)
            x = x * (r if R.random() < .6 else 1 - r)
        return x / np.sqrt((x ** 2).mean() + 1e-12)

    def piece(self):                                           # -> int16, for each step whether somebody speaks
        R, n = self.R, SECONDS * RATE
        x, truth, talk = np.zeros(n), np.zeros(STEPS, np.uint8), self.R.random() < .7
        if talk:
            at = 0 if R.random() < .1 else R.uniform(0, 4) * RATE
            while at < n - RATE // 4:
                i = int(R.integers(len(self.index[self.who])))
                start, length, _, _ = self.index[self.who][i]
                steps, a, s = length // STEP, 0, int(at) // STEP
                if R.random() < .4:                            # only a word or two
                    k = int(min(steps, R.uniform(25, 180)))
                    a, steps = int(R.integers(0, steps - k + 1)), k
                steps = min(steps, STEPS - s)
                y = self.x[start + a * STEP: start + (a + steps) * STEP] / 32768.0
                e = min(80, len(y) // 4)
                level = loud(y) if len(y) > 640 else 1
                if e: y[:e] *= np.linspace(0, 1, e); y[-e:] *= np.linspace(1, 0, e)
                x[s * STEP: (s + steps) * STEP] += y / (level + 1e-6) * db(R.normal(0, 3))
                truth[s: s + steps] = np.maximum(truth[s: s + steps], self.p[start // STEP + a: start // STEP + a + steps])
                at = (s + steps) * STEP + min(R.exponential(1.0) + .08, 7) * RATE
            x = self.colour(x)
            if R.random() < .4: x = self.echo(x)
            on = np.repeat(truth > 127, STEP)
            x /= np.sqrt((x[on] ** 2).mean() + 1e-9) if on.any() else 1
        if R.random() < .85: x += self.bed(n) * db(-(R.uniform(-2, 40) if R.random() < .7 else R.uniform(0, 15)))
        for _ in range(int(R.poisson(2.5 if talk else 12)) if R.random() < .75 else 0):
            y = self.sound("event", int(R.choice(len(self.weights), p=self.weights)))
            at = int(R.integers(-len(y) // 2, n))
            a, b = max(0, at), min(n, at + len(y))
            if b > a: x[a:b] += y[a - at: b - at] * db(R.uniform(-25, 6))
        if R.random() < .35:                                   # the hum of the mains: up to 20 tones, 50 Hz apart
            hz, soft, turn = R.choice([50, 60, 100]) * 2 * np.pi / RATE, R.uniform(.3, 2.5), np.arange(n)
            hum = sum(np.sin(j * hz * turn + R.uniform(0, 6.3)) / j ** soft for j in range(1, int(R.integers(2, 21))))
            x += hum / hum.std() * db(R.uniform(-45, 3))
        x = x * db(R.uniform(-50, -12)) + R.standard_normal(n) * db(R.uniform(-90, -62))
        if R.random() < .05: x *= db(R.uniform(5, 30))         # too loud for the microphone
        if R.random() < .1: x += R.uniform(-.02, .02)          # not quite centred
        return pcm(x), truth


def core(d):                                                   # the real phrase.c
    so = f"{d}/look.so"
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-shared", "-fPIC", "-o", so, f"{HERE}/look.c", "-lm"], check=True)
    return ctypes.CDLL(so)


def mix_one(d, name, count, seed, voices):
    os.environ.update(OMP_NUM_THREADS="1", OPENBLAS_NUM_THREADS="1")
    M, c, out = Mixer(d, seed, voices), ctypes.CDLL(f"{d}/look.so"), np.zeros((STEPS, IN), np.float32)
    with open(f"{d}/{name}.f16", "wb") as f, open(f"{d}/{name}.u8", "wb") as g:
        for _ in range(count):
            x, truth = M.piece()
            c.look_at(x.ctypes.data_as(ctypes.c_void_p), len(x), out.ctypes.data_as(ctypes.c_void_p))
            out.astype(np.float16).tofile(f)
            truth.tofile(g)


def mix(d, processes=3):
    import multiprocessing
    core(d)
    jobs = [(d, f"train{i}", 240, 11 + i, "train") for i in range(10)] + [(d, "valid", 100, 99, "dev")]
    with multiprocessing.Pool(int(processes)) as pool: pool.starmap(mix_one, jobs, 1)


# ---- train: in C, which is twenty times quicker here than any library

def train(d, epochs=10, seed=1):
    sizes = dict(IN=IN, WIDE=WIDE, LAYERS=len(APART), APART=",".join(map(str, APART)), AHEAD=AHEAD, RATE=0.004)
    subprocess.run(["gcc", "-std=gnu11", "-O3", "-march=native", "-ffast-math", *(f"-D{k}={v}" for k, v in sizes.items()), "-o", f"{d}/train", f"{HERE}/train.c", "-lm"], check=True)
    subprocess.run([f"{d}/train", "check"], check=True)
    subprocess.run([f"{d}/train", f"{d}/net.raw", str(epochs), str(seed), d, "valid", *(f"train{i}" for i in range(10))], check=True)


# ---- export

def table(name, a, kind):
    a = np.asarray(a)
    number = lambda v: str(int(v)) if kind != "float" else (lambda t: t + ("f" if "." in t or "e" in t else ".0f"))(f"{v:.6g}")

    def body(a, deep):
        if a.ndim > 1: return "".join("    " * (deep == 1) + "{ " + body(b, deep + 1) + " },\n" if a.ndim == 2 else "    {\n" + body(b, 1) + "    },\n" for b in a) if a.ndim == 2 else \
            "".join("    {\n" + body(b, 1) + "    },\n" for b in a)
        lines, line = [], ""
        for v in a:
            t = number(v) + ", "
            if len(line) + len(t) > 126: lines.append(line.rstrip()); line = ""
            line += t
        return "\n        ".join(lines + [line[:-2]])
    return f"static const {kind} {name}{''.join(f'[{n}]' for n in a.shape)} = {{\n" + (body(a, 1) if a.ndim > 1 else "    " + body(a, 1) + ",\n") + "};\n"


def export(d, raw="net.raw", to=f"{HERE}/../../src/core/phrase-net.h"):
    a, at, q = np.fromfile(f"{d}/{raw}", np.float32).astype(np.float64), 0, {}
    layers = len(APART)
    for k, shape in dict(first=(IN, WIDE), first_plus=(WIDE,), deep=(layers, 3, WIDE), wide=(layers, WIDE, WIDE), gain=(layers, WIDE), plus=(layers, WIDE), last=(WIDE,), last_plus=(1,)).items():
        n = int(np.prod(shape))                                # struct net of train.c
        q[k] = a[at: at + n].reshape(shape)
        at += n
    assert at == len(a)
    # 8 bits, a scale for each row
    small = lambda w: (lambda s: (np.clip(np.round(w / s[:, None]), -127, 127), s))(np.abs(w).max(1) / 127 + 1e-12)
    first, scale = small(q["first"].T)
    wide = [small(w.T) for w in q["wide"]]
    with open(to, "w") as f:
        f.write(f"""// Made by tools/phrases/net.py: do not edit. The net of phrase.c that knows a voice when it hears one, {WIDE} numbers wide, {layers} layers.
// Trained with sentences of FLEURS and with sounds of FSD50K, DEMAND and FMA: see LICENCES.md
enum {{ NET_IN = {IN}, NET_WIDE = {WIDE}, NET_LAYERS = {layers}, NET_AHEAD = {AHEAD}, NET_PAST = {2 * sum(APART)} }};
""" + table("net_apart", APART, "unsigned char") + table("net_first", first.T, "signed char") + table("net_first_scale", scale, "float") + table("net_first_plus", q["first_plus"], "float")
            + table("net_deep", q["deep"], "float") + table("net_wide", np.stack([w.T for w, _ in wide]), "signed char")
            + table("net_wide_scale", np.stack([s for _, s in wide]), "float") + table("net_wide_plus", q["plus"], "float") + table("net_last", q["last"], "float")
            + f"static const float net_last_plus = {q['last_plus'][0]:.6g}f;\n")


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] not in ("get", "sounds", "mix", "train", "export"): sys.exit(__doc__)
    globals()[sys.argv[1]](os.path.abspath(sys.argv[2]), *sys.argv[3:])
