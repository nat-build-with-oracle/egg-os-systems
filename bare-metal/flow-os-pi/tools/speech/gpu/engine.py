#!/usr/bin/env python3
"""A speech model on an Intel GPU: it gets a phrase over HTTP and answers with the text. ../start.sh starts it in a box of its own.

It reads the same model file as the Raspberry Pi (tools/ears/FORMAT.md), so the two can be compared. The whole network runs on the GPU,
through OpenVINO; if there is none, the engine does not start. The processor only makes the mel bands before it (a hundredth of the work)
and puts the words together behind it.

  engine.py MODEL.ears SOCKET [--on CPU] [--way ctc]
  engine.py MODEL.ears --hear CLIP.wav ...       writes what is said in these files, and ends

  POST /v1/audio/transcriptions   multipart/form-data with the field file: a WAV of 16000 Hz, 16 bits, one channel, at most 30 s
                                  -> {"text": "...", "ms": the time for it, "gpu_ms": how long the GPU worked on it}
  GET  /health                    which model, on what, and the GPU's own count of its work so far

Nothing is stored. The log has times and lengths, never a text."""
import argparse, glob, http.server, json, os, pathlib, re, signal, socketserver, struct, sys, time, zlib
import numpy as np, openvino as ov
from openvino import opset13 as op
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
import sound

# Sound gets silence behind it until it has one of these lengths, in mel frames of 10 ms. Each new length costs half a second, because the
# GPU's programs are compiled for it: so there are only these, and all are tried once at the start. Whole multiples of 5.12 s, because the
# kernels work on blocks of 8 rows, and one row is 8 mel frames.
LENGTHS = 512, 1024, 1536, 2048, 3072
LOUD = 10 ** (-46 / 20)                                        # every phrase is made so loud. 1 is the loudest that a file can have
PATIENCE = 40                                                  # seconds for a phrase: longer than server.py waits, also when all is busy
AHEAD = 6                                                      # the search looks at so many frames at once: the weights' way is what costs
F32, F16, BF16, I8, I4, BYTES, U32 = range(7)


# ---- the model file

class Ears:
    """What is in it: tools/ears/FORMAT.md"""
    def __init__(self, path):
        self.file = f = np.memmap(path, np.uint8, "r")
        if len(f) < 256 or bytes(f[:12]) != b"ears\r\n\x1a\n\1\0\0\0":
            raise SystemExit(f"{path} is no model file of version 1")
        crc, size, entries, at = struct.unpack_from("<IQII", f, 12)
        if size != len(f) or crc != zlib.crc32(f[16:]):
            raise SystemExit(f"{path} is broken: it was cut off, or something in it has changed")
        (self.rate, _, self.hop, self.fft, self.mels, self.emphasis, self.guard, self.spread, self.channels, self.width, self.heads,
         self.layers, _, self.taps, self.left, self.right, self.tokens, self.ways, self.blocks, self.memory, self.join, self.steps,
         self.most) = struct.unpack_from("<5I3f15I", f, 32)
        self.name = bytes(f[128:192]).rstrip(b"\0").decode()
        self.table = {}
        for i in range(entries):
            name, *what = struct.unpack_from("<24s4I2HI2Q", f, at + 64 * i)
            self.table[name.rstrip(b"\0").decode()] = what

    def parts(self, name):
        """offsets, scales (one for each row and group), and the values as rows x columns, in the format in which they are stored"""
        form, flags, rows, columns, pack, deep, group, at, _ = self.table[name]
        R, C, G = -(-rows // pack) * pack, -(-columns // deep) * deep, -(-columns // group) if group else 0
        full = lambda n: -(-n // 64) * 64
        def take(kind, n):
            nonlocal at
            a = np.frombuffer(self.file, kind, n, at)
            at += full(a.nbytes)
            return a
        offsets = take("<f4", R)[:rows] if flags & 1 else None
        scales = take("<f4", R * G).reshape(-1, G, pack).swapaxes(1, 2).reshape(R, G)[:rows] if G else None
        if form == I4:                                         # two in a byte: column i in the low half, i + deep / 2 in the high one
            b = take(np.int8, R * C // 2).reshape(-1, deep // 2)
            a = np.concatenate([(b << 4) >> 4, b >> 4], 1)
        else:
            a = take({F32: "<f4", F16: "<f2", BF16: "<u2", I8: "i1", BYTES: "u1", U32: "<u4"}[form], R * C)
        if pack > 1 or deep > 1:                               # rows lie together in bands, for the loops of the Pi
            a = a.reshape(R // pack, C // deep, pack, deep).swapaxes(1, 2).reshape(R, C)
        a = a.reshape(R, C)[:rows, :columns]
        if form == BF16:
            a = (a.astype("<u4") << 16).view("<f4")
        return offsets, scales, a

    def numbers(self, name):
        """a tensor as plain float32"""
        _, scales, a = self.parts(name)
        a = a.astype(np.float32)
        return a if scales is None else a * scales.repeat(self.table[name][6], 1)[:, :a.shape[1]]

    def words(self):
        ends, letters = self.parts("words")[2][0], self.parts("letters")[2][0].tobytes()
        return [letters[a:b].decode() for a, b in zip(ends, ends[1:])]


# ---- the network

def const(a, kind=np.float32):
    return op.constant(np.asarray(a, kind))


def ints(*a):
    return const(a, np.int64)


def turn(x, *order):
    return op.transpose(x, ints(*order))


def shaped(x, *shape):
    return op.reshape(x, ints(*shape), True)                   # 0: this one stays, -1: what is left


def network(ears, way):
    """The model as OpenVINO wants it, for any length. In: the mel bands, with silence behind them, and which frames are real.
    Out: for ctc the best token of each frame, else what the search needs of each frame. The formulas: FORMAT.md, 4 to 7"""
    d, heads, each = ears.width, ears.heads, ears.width // ears.heads
    mel = op.parameter([1, -1, ears.mels], np.float32, name="mel")
    real = [op.parameter([1, -1], np.float32, name=f"real{i}") for i in (1, 2, 3)]                 # 1 or 0 for a frame, after each halving
    n = op.gather(op.shape_of(real[2], "i64"), ints(1), const(0, np.int64))                        # frames, with the silence

    def weights(*names):
        """matrices below each other. They stay as small as they are in the file"""
        kinds = {ears.table[name][0] for name in names}
        if kinds == {I8}:
            _, scales, a = zip(*map(ears.parts, names))
            return op.multiply(op.convert(op.constant(np.concatenate(a)), "f32"), const(np.concatenate(scales)))
        a = op.convert(op.constant(np.concatenate([ears.numbers(name) for name in names]).astype(np.float16)), "f32")
        a.get_rt_info()["decompression_0"] = True              # f16 is only how it is stored
        return a

    def times(x, *names):
        x = op.matmul(x, weights(*names), False, True)
        offsets = [ears.parts(name)[0] for name in names]
        return x if offsets[0] is None else op.add(x, const(np.concatenate(offsets)))

    def norm(x, name):
        gains, offsets = ears.numbers(name)
        return op.add(op.multiply(op.mvn(x, ints(2), True, 1e-5, "inside_sqrt"), const(gains)), const(offsets))

    def only_real(x):
        return op.multiply(x, shaped(real[2], 1, -1, 1))

    # the first convolutions: a picture of time and bands gets 8 times shorter and narrower
    def taps3(name):
        t = ears.numbers(name)
        return t[:9].T.reshape(-1, 1, 3, 3), const(t[9].reshape(1, -1, 1, 1))
    taps, offsets = taps3("sub.0")
    x = op.relu(op.add(op.convolution(op.unsqueeze(mel, const(1, np.int64)), const(taps), [2, 2], [1, 1], [1, 1], [1, 1]), offsets))
    for i in (1, 2):
        taps, offsets = taps3(f"sub.{2 * i - 1}")
        x = op.multiply(x, shaped(real[i - 1], 1, 1, -1, 1))
        x = op.add(op.group_convolution(x, const(taps[:, None]), [2, 2], [1, 1], [1, 1], [1, 1]), offsets)
        x = op.relu(times(turn(x, 0, 2, 3, 1), f"sub.{2 * i}"))                                    # channels last: a matrix with many rows
        x = turn(x, 0, 3, 1, 2) if i == 1 else shaped(x, 1, -1, ears.mels // 8 * ears.channels)
    x = times(x, "sub.out")

    # how far apart two frames are, as sines and cosines. Row r of the table: the distance most - 1 - r
    most = LENGTHS[-1] // 8
    far = np.arange(most - 1, -most, -1)[:, None] * 10000.0 ** (-np.arange(0, d, 2) / d)
    places = np.stack([np.sin(far), np.cos(far)], 2).reshape(-1, d).astype(np.float32)
    one, two = ints(1), ints(2)
    first, last = op.subtract(ints(most), n), op.subtract(op.add(ints(most), n), one)
    row = op.subtract(op.multiply(n, two), two)
    hide = op.multiply(op.subtract(shaped(real[2], 1, 1, 1, -1), const(1)), const(1e4))            # nobody looks at the silence at the end
    if min(ears.left, ears.right) < most:
        i, j = np.ogrid[:most, :most]
        window = const(np.where((i - j <= ears.left) & (j - i <= ears.right), 0, -1e4))
        hide = op.add(hide, op.slice(window, ints(0, 0), op.concat([n, n], 0), ints(1, 1), ints(0, 1)))

    def attention(x, l):
        # one large matrix is faster than three
        q, k, v = op.split(times(x, *(f"{l}.att.{c}" for c in "qkv")), const(2, np.int64), 3).outputs()
        q = shaped(q, 1, -1, heads, each)
        k, v = (turn(shaped(y, 1, -1, heads, each), 0, 2, 1, 3) for y in (k, v))
        u, w = (turn(op.add(q, const(y.reshape(heads, each))), 0, 2, 1, 3) for y in ears.numbers(f"{l}.att.uv"))
        p = (places @ ears.numbers(f"{l}.att.pos").T).reshape(-1, heads, each).swapaxes(0, 1)[None]
        # a row for each frame i, in it the distances n - 1 to 1 - n. Wanted: those to the frames j. (i, j) is number
        # i * (2n - 1) + (n - 1 - i) + j, which is i * (2n - 2) + j after the first n - 1: so cut those off, and read the rest with
        # rows that are one shorter
        s = op.matmul(w, op.slice(const(p), first, last, one, two), False, True)
        s = op.reshape(s, op.concat([ints(1, heads), ints(-1)], 0), False)
        s = op.slice(s, op.subtract(n, one), op.add(op.subtract(n, one), op.multiply(n, row)), one, two)
        s = op.slice(op.reshape(s, op.concat([ints(1, heads), n, row], 0), False), ints(0), n, one, ints(3))
        y = op.scaled_dot_product_attention(u, k, v, op.add(s, hide), const(1), False)             # the softmax of u . k + s, times v
        return times(shaped(turn(y, 0, 2, 1, 3), 1, -1, d), f"{l}.att.out")

    def forward(x, l):
        return times(op.swish(times(x, f"{l}.in")), f"{l}.out")

    def convolution(x, l):
        a, b = op.split(times(x, f"{l}.in"), const(2, np.int64), 2).outputs()
        x = only_real(op.multiply(a, op.sigmoid(b)))
        t = ears.numbers(f"{l}.deep")
        x = op.group_convolution(turn(x, 0, 2, 1), const(t[:-1].T.reshape(d, 1, 1, -1)), [1], [ears.taps // 2], [ears.taps // 2], [1])
        return times(op.swish(op.add(turn(x, 0, 2, 1), const(t[-1]))), f"{l}.out")

    for l in (f"{i:02}" for i in range(ears.layers)):
        x = op.add(x, forward(norm(x, f"{l}.ff1.norm"), f"{l}.ff1"))
        x = op.add(x, attention(norm(x, f"{l}.att.norm"), l))
        x = op.add(x, convolution(norm(x, f"{l}.conv.norm"), f"{l}.conv"))
        x = op.add(x, forward(norm(x, f"{l}.ff2.norm"), f"{l}.ff2"))
        x = norm(x, f"{l}.norm")
    if way == "ctc":
        for i in range(ears.blocks):
            x = op.add(x, convolution(x, f"ctc.{i}"))
        x = op.topk(times(x, "ctc.score"), const(1, np.int64), 2, "max", "none", "i32").output(1)
    else:
        x = times(x, "join.enc")
    return ov.Model([op.result(op.squeeze(x, ints(0)))], [mel, *real], ears.name)


# ---- from the network's frames to tokens

def ctc(best):
    """The same token in frames that follow each other counts once"""
    best = best.reshape(-1)
    return best[np.r_[True, best[1:] != best[:-1]][:len(best)]]


class Transducer:
    """The search behind a transducer: which token comes next depends on those before. Small steps, one after the other:
    for the processor"""
    def __init__(self, ears, core):
        m, j, none = ears.memory, ears.join, ears.tokens
        embed = ears.numbers("pred.embed").copy()
        embed[none] = 0
        self.known = embed @ ears.numbers("pred.x").T + ears.parts("pred.x")[0]                    # what the LSTM makes of each token
        self.none, self.most, self.steps = none, ears.most, ears.steps

        def times(x, name):
            _, scales, a = ears.parts(name)
            w = const(ears.numbers(name)) if scales is None else op.multiply(op.convert(op.constant(a.copy()), "f32"), const(scales))
            return op.matmul(x, w, False, True)

        def look(e, a):                                        # the best token for each of the next frames, and how far to go from there
            y = op.add(times(op.relu(op.add(e, a)), "join.score"), const(ears.parts("join.score")[0]))
            y = (op.split(y, const(1, np.int64), 1) if not self.steps else
                 op.variadic_split(y, const(1, np.int64), ints(none + 1, self.steps)))
            return [op.topk(part, const(1, np.int64), 1, "max", "none", "i32").output(1) for part in y.outputs()]
        known, h, c, a = (op.parameter([1, size], np.float32) for size in (4 * m, m, m, j))
        e = op.parameter([AHEAD, j], np.float32)
        i, f, z, o = op.split(op.add(known, times(h, "pred.h")), const(1, np.int64), 4).outputs()
        c2 = op.add(op.multiply(op.sigmoid(f), c), op.multiply(op.sigmoid(i), op.tanh(z)))
        h2 = op.multiply(op.sigmoid(o), op.tanh(c2))
        a2 = times(h2, "join.pred")

        def program(out, *given):
            model = ov.Model([op.result(y) for y in out], [*given], "search")
            return core.compile_model(model, "CPU", {"PERFORMANCE_HINT": "LATENCY", "INFERENCE_NUM_THREADS": 1}).create_infer_request()
        self.token = program([*look(e, a2), h2, c2, a2], e, known, h, c)
        self.frames = program(look(e, a), e, a)

    def __call__(self, e):
        """e: a row for each frame -> the tokens"""
        def run(request, *given):
            request.infer(given, share_inputs=True)
            out = [request.get_output_tensor(i).data.copy() for i in range(len(request.model_outputs))]
            return (out[0], out[1] if self.steps else None, *out[2 if self.steps else 1:])
        frames, out, last, t, same = len(e), [], self.none, 0, 0
        e = np.concatenate([e, np.zeros((AHEAD, e.shape[1]), np.float32)])
        h = c = np.zeros((1, self.token.model_inputs[2].shape[1]), np.float32)
        a = None
        while t < frames:
            at = t                                             # these frames are looked at together
            if a is None:
                best, step, h, c, a = run(self.token, e[at:at + AHEAD], self.known[last][None], h, c)
            else:
                best, step = run(self.frames, e[at:at + AHEAD], a)
            while t < min(at + AHEAD, frames):
                token, go = int(best[t - at, 0]), int(step[t - at, 0]) if self.steps else 0
                if token == self.none:
                    t, same = t + max(go, 1), 0
                    continue
                out.append(token)
                last, a, same = token, None, 0 if go else same + 1
                t += go
                if same == self.most:                          # so many in one frame are too many
                    t, same = t + 1, 0
                break
        return out


# ---- all of it

def level(x):
    """A quiet voice and a loud one, a near microphone and a far one: no difference any more. NeMo does not do this. It costs nothing. A
    microphone that is much too quiet needs it; with all others it changes nothing that we could measure, see tools/ears/RESULTS.md"""
    return x * (LOUD / max(x.std(), 1e-9))


def busy():
    """Milliseconds that the GPU has worked for this process, by the count of the kernel's driver"""
    clients = {}
    for file in glob.glob("/proc/self/fdinfo/*"):
        try:
            text = pathlib.Path(file).read_text()
        except OSError:                                        # closed meanwhile
            continue
        if "drm-driver" in text:                               # several descriptors can be the same client: count it once
            clients[re.search(r"drm-client-id:\s*(\d+)", text)[1]] = sum(
                map(int, re.findall(r"drm-engine-(?:render|compute):\s*(\d+) ns", text)))
    return sum(clients.values()) / 1e6


class Engine:
    def __init__(self, path, device="GPU", way=None, lengths=LENGTHS):
        begin = time.perf_counter()
        ears, core = Ears(path), ov.Core()
        ways = [name for bit, name in ((2, "transducer"), (1, "ctc")) if ears.ways & bit]
        self.way = way or ways[0]
        if self.way not in ways:
            raise SystemExit(f"{ears.name} has no way {way}, only {' and '.join(ways)}")
        how = {"PERFORMANCE_HINT": "LATENCY"}
        # LOW: the processor sleeps while the GPU works, and does not ask all the time whether it is ready
        how |= {"GPU_QUEUE_THROTTLE": "LOW", "COMPILATION_NUM_THREADS": 2} if device == "GPU" else {"INFERENCE_NUM_THREADS": 3}
        self.name, self.tokens, self.words, self.lengths = ears.name, ears.tokens, ears.words(), lengths
        self.device = core.get_property(device, "FULL_DEVICE_NAME")                                # this fails if there is none: good
        self.network = core.compile_model(network(ears, self.way), device, how).create_infer_request()
        self.search = ctc if self.way == "ctc" else Transducer(ears, core)
        self.window, self.bands = ears.numbers("window")[0], ears.numbers("bands").T.copy()
        self.emphasis, self.guard, self.spread = (np.float32(x) for x in (ears.emphasis, ears.guard, ears.spread))
        self.phrases = self.seconds = 0
        noise = np.random.default_rng(0)
        for length in lengths:                                 # with loud noise, so that the search has something to do as well
            for _ in range(2):
                self.hear(noise.normal(0, 3000, length * 160).astype(np.int16))
        self.phrases = self.seconds = 0
        self.ready_after = time.perf_counter() - begin

    def mel(self, x):
        """samples from -1 to 1 -> frames x 80 bands: FORMAT.md, 1 to 3"""
        n = len(x) // 160
        y = np.zeros(len(x) + 512, np.float32)
        y[256] = x[0]
        np.subtract(x[1:], self.emphasis * x[:-1], out=y[257:-256])
        z = np.fft.rfft(np.lib.stride_tricks.sliding_window_view(y, 512)[:n * 160:160] * self.window).view(np.float32)
        z *= z
        m = np.log((z[:, ::2] + z[:, 1::2]) @ self.bands + self.guard)
        m -= m.mean(0)
        return m / (np.sqrt((m * m).sum(0) / (n - 1)) + self.spread)

    def hear(self, x):
        """samples -> text"""
        if len(x) < 1600:                                      # a tenth of a second
            return ""
        m = self.mel(level(x.astype(np.float32) / 32768))
        length = next((l for l in self.lengths if len(m) <= l), None)
        if not length:
            raise sound.Wrong(f"at most {self.lengths[-1] / 100:.1f} seconds at a time, not {len(x) / sound.RATE:.1f}")
        given, n = {"mel": np.zeros((1, length, m.shape[1]), np.float32)}, len(m)
        given["mel"][0, :n] = m
        for i in (1, 2, 3):
            length, n = (length + 1) // 2, (n + 1) // 2
            given[f"real{i}"] = (np.arange(length)[None] < n).astype(np.float32)
        self.network.infer(given, share_inputs=True)
        tokens = self.search(np.array(self.network.get_output_tensor().data[:n]))
        self.phrases, self.seconds = self.phrases + 1, self.seconds + len(x) / sound.RATE
        return "".join(self.words[t] for t in tokens if t < self.tokens).strip()

    def health(self):
        return {"ok": True, "model": self.name, "way": self.way, "on": self.device, "phrases": self.phrases,
                "seconds_of_sound": round(self.seconds, 1), "gpu_busy_ms": round(busy()),
                "processor_ms": round(time.process_time() * 1e3), "ready_after_s": round(self.ready_after, 1)}


class Handler(http.server.BaseHTTPRequestHandler):
    timeout = 20

    def answer(self, status, what):
        body = json.dumps(what, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def handle(self):
        try:
            super().handle()
        except (ConnectionError, TimeoutError):                # nobody waits any more
            pass

    def do_GET(self):
        self.answer(200 if self.path == "/health" else 404, engine.health())

    def do_POST(self):
        size, most = self.headers.get("Content-Length", ""), 1 << 22
        if not size.isdigit() or int(size) > most:             # four times the longest phrase. What is between them is read, then refused
            return self.answer(413, {"error": {"message": f"at most {most} bytes, and say how many"}})
        body = self.rfile.read(int(size))
        begin, before = time.perf_counter(), busy()
        signal.alarm(PATIENCE)                                 # a GPU can hang. Then Linux ends us, and start.sh starts us again
        try:
            text = engine.hear(np.frombuffer(sound.samples(sound.form(self.headers.get("Content-Type", ""), body).get("file", b"")), "<i2"))
        except sound.Wrong as e:
            return self.answer(400, {"error": {"message": str(e)}})
        except Exception as e:                                 # so can its driver fail, and then it fails for good: a new start helps
            print(f"the model has failed: {type(e).__name__}: {e}", flush=True)
            try:
                self.answer(500, {"error": {"message": "the model has failed, and starts again"}})
            finally:
                os._exit(1)                                    # at once: cleaning up needs the driver
        finally:
            signal.alarm(0)
        ms, gpu = (time.perf_counter() - begin) * 1e3, busy() - before
        self.answer(200, {"text": text, "ms": round(ms, 1), "gpu_ms": round(gpu, 1)})
        print(f"{len(body) / 2 / sound.RATE:.1f} s of sound took {ms:.0f} ms" + (f", and the GPU worked {gpu:.0f} ms" if gpu else ""),
              flush=True)

    def log_message(self, *_):
        pass


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    options.add_argument("model")
    options.add_argument("socket", nargs="?", help="where it listens: a unix socket, so nobody can reach it over a network")
    options.add_argument("--on", default="GPU", choices=("GPU", "CPU"), help="CPU: only to compare")
    options.add_argument("--way", choices=("ctc", "transducer"), help="how the text is found, if the model knows both")
    options.add_argument("--hear", nargs="+", metavar="CLIP.wav")
    options = options.parse_args()
    if not options.socket and not options.hear:
        sys.exit("where should it listen? engine.py MODEL.ears SOCKET")
    engine = Engine(options.model, options.on, options.way)
    print(f"{engine.name} on {engine.device}, ready after {engine.ready_after:.0f} s", flush=True)
    for clip in options.hear or ():
        print(clip, engine.hear(np.frombuffer(sound.samples(pathlib.Path(clip).read_bytes()), "<i2")), sep="\t", flush=True)
    if options.socket:
        pathlib.Path(options.socket).unlink(missing_ok=True)
        with socketserver.UnixStreamServer(options.socket, Handler) as server:                     # one phrase at a time: there is one GPU
            signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
            os.chmod(options.socket, 0o600)
            server.serve_forever()
