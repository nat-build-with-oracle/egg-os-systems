#!/usr/bin/env python3
"""tools/speech/server.py, with engines that answer right, late, broken or never (speech-server.py), and with the Pi's own code as client.

  test/speech-api.py                 all parts, about a minute
  test/speech-api.py PART...         only these; "test/speech-api.py list" shows them
  test/speech-api.py --engine SOCKET CLIP.wav
                                     a real engine that runs (tools/speech/gpu/engine.py): what it makes of the clip, and of nonsense

It ends with 0 only if every line says ok. Needs Python, and gcc for the part "pi". No sound leaves this computer: the server runs under a
hook that stops every connection to another one before its first packet."""
import array, ast, concurrent.futures, ctypes, http.client, json, math, os, pathlib, random, re, signal, socket, struct
import subprocess, sys, tempfile, time, traceback

LAB = pathlib.Path(__file__).resolve().parent.parent
PATH = "/v1/audio/transcriptions"
KEY = "not-a-real-key-4711"
failed = []

# The server under test runs in here. Writing a file and leaving this computer are both things that it must never do
WATCH = """
import os, runpy, sys
def watch(event, args):
    writes = "os.mkdir", "os.rename", "os.link", "os.symlink", "subprocess.Popen", "os.exec", "os.posix_spawn"
    if event == "open":
        mode, flags = args[1] or "", args[2]
        writes = "open" if set(mode) & set("wax+") or (not mode and flags & (os.O_WRONLY | os.O_RDWR | os.O_CREAT)) else ()
    if event in writes:
        print("WATCH: writes", event, args[0], file=sys.stderr, flush=True)
    if event == "socket.connect" and isinstance(args[1], tuple):
        host, port = args[1][:2]
        if not host.startswith("127.") and host != "::1" and port != 9:
            print("WATCH: goes out to", args[1], file=sys.stderr, flush=True)
            raise PermissionError("the test stops this")
sys.dont_write_bytecode = True
sys.addaudithook(watch)
sys.argv = sys.argv[1:]
sys.path[0] = os.path.dirname(sys.argv[0])
runpy.run_path(sys.argv[0], run_name="__main__")
"""


def say(good, what, more=""):
    print(f"{'ok    ' if good else 'FAILED'} {what}{f': {more}' if more != '' else ''}", flush=True)
    if not good:
        failed.append(what)
    return good


# ---- a phrase, and the ways to send it. Not with the code of tools/speech: two that are wrong could agree

def tone(seconds=1.0, rate=16000, seed=0):
    dice = random.Random(seed)
    return array.array("h", (int(9000 * math.sin(i * 0.17) + dice.randint(-900, 900)) for i in range(int(seconds * rate)))).tobytes()


def wav(samples, rate=16000, channels=1, bits=16, code=1, before=b"", size=None):
    step = channels * bits // 8
    head = struct.pack("<4sIHHIIHH", b"fmt ", 16, code, channels, rate, rate * step, step, bits)
    data = struct.pack("<4sI", b"data", len(samples) if size is None else size) + samples
    return struct.pack("<4sI4s", b"RIFF", 4 + len(before) + len(head) + len(data), b"WAVE") + before + head + data


def alike(file, sound):
    """Is this WAV file the sound that was sent? But a phrase that is fainter than 46 dB below the loudest that there is gets so loud"""
    x, y = (array.array("h", s) for s in (sound, file[44:]))
    loud = math.dist(x, [math.fsum(x) / len(x)] * len(x)) / math.sqrt(len(x)) if x else 0
    factor = min(164.229 / loud, 32767 / max(map(abs, x))) if 1 <= loud < 164.229 else 1
    return file[:44] == wav(sound)[:44] and len(x) == len(y) and all(abs(a * factor - b) < 0.52 for a, b in zip(x, y))


def form(file, model="", edge="----x7", **more):
    parts = [(f'name="{k}"', v.encode()) for k, v in (*more.items(), *([("model", model)] if model else []))]
    parts += [('name="file"; filename="phrase.wav"\r\nContent-Type: audio/wav', file)] if file is not None else []
    return b"".join(b"--%b\r\nContent-Disposition: form-data; %b\r\n\r\n%b\r\n" % (edge.encode(), head.encode(), v)
                    for head, v in parts) + f"--{edge}--\r\n".encode()


class Unix(http.client.HTTPConnection):
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(self.timeout)
        self.sock.connect(self.host)


def ask(place, method, path, body=b"", timeout=30, **headers):
    """One request -> status, answer (as JSON if it is some). Status 0: there was none"""
    c = (Unix(str(place), timeout=timeout) if isinstance(place, pathlib.Path) else
         http.client.HTTPConnection("127.0.0.1", place, timeout=timeout))
    try:
        c.request(method, path, body, {k.replace("_", "-"): v for k, v in headers.items()})
        r = c.getresponse()
        data = r.read()
        return r.status, json.loads(data) if "json" in r.getheader("content-type", "") else data
    except (OSError, http.client.HTTPException) as e:
        return 0, {"error": {"message": repr(e)}}
    finally:
        c.close()


def send(place, file, model="", **kw):
    return ask(place, "POST", PATH, form(file, model), Content_Type="multipart/form-data; boundary=----x7", **kw)


def raw(place, data, wait=5):
    """These bytes -> all that comes back until the server hangs up, and what went wrong: it did not take all, or it did not hang up"""
    with socket.create_connection(("127.0.0.1", place)) as s:
        s.settimeout(wait)
        got, wrong = b"", None
        try:
            s.sendall(data)
        except ConnectionError as e:                           # there may still be an answer
            wrong = e
        try:
            while part := s.recv(1 << 16):
                got += part
        except (ConnectionError, TimeoutError) as e:
            wrong = e
        return got, wrong


def why(answer):
    return answer["error"]["message"] if isinstance(answer, dict) and "error" in answer else answer


# ---- the two servers

def free():
    with socket.create_server(("127.0.0.1", 0)) as s:
        return s.getsockname()[1]


class Program:
    def __init__(self, name, *command, port, env=()):
        self.log, self.port = OUT / f"{name}.log", port
        self.process = subprocess.Popen([sys.executable, *map(str, command)], stdout=open(self.log, "wb"), stderr=subprocess.STDOUT,
                                        env={**os.environ, **dict(env)}, cwd=OUT)
        end = time.monotonic() + 20
        while time.monotonic() < end and self.process.poll() is None:
            try:
                return socket.create_connection(("127.0.0.1", port), 1).close()
            except OSError:
                time.sleep(0.05)
        sys.exit(f"{name} does not start:\n{self.log.read_text()}")

    def said(self):
        return self.log.read_text()

    def end(self):
        self.process.terminate()
        self.process.wait(10)


def server(*args, env=()):
    port = free()
    program = Program(f"server-{port}", "-c", WATCH, LAB / "tools/speech/server.py", *args, "--listen", f"127.0.0.1:{port}",
                      port=port, env=env)
    servers.append(program)
    return program


def engine(way):
    return f"{re.sub('[^a-z0-9]+', '-', way.lower())}=http://127.0.0.1:{engines.port}/{way}"


def got():
    return ask(engines.port, "GET", "/got")[1]


# ---- the parts

def ways():
    """every way in which an engine can answer: the text, or an error that says which engine and why"""
    listed = ask(engines.port, "GET", "/list")[1]
    names = {way: engine(way).partition("=")[0] for way in listed}
    s = server(*map(engine, listed), "--patience", "5", env=[("SPEECH_KEY_RIGHT", KEY)])
    ask(engines.port, "DELETE", "/got")
    sound = tone(2.5)

    def one(way):
        begin = time.monotonic()
        return way, *send(s.port, wav(sound), names[way]), time.monotonic() - begin
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        for way, status, answer, seconds in pool.map(one, listed):
            text = listed[way]["text"]
            if text is None:                                   # only these two may use up the five seconds that they have
                message = str(why(answer))
                good = status == (504 if way in ("never", "deaf") else 502) and message.startswith(names[way]) and len(message) < 400
            else:
                good = status == 200 and answer["text"] == text and answer["engine"] == names[way] and 0 <= answer["ms"] < 5000
            say(good and seconds < 7, f"engine {way}",
                f"{status}, {str(answer['ms']) + ' ms' if good and text is not None else why(answer)}")
    whole = [e for e in got() if e["whole"] and "sound" in e]
    say(len(whole) > 30 and all(e["wrong"] == [] and e["sound"]["samples"] == 40000 for e in whole),
        "the engines get a request without a fault",
        f"{len(whole)} looked at" + "".join(f", {e['does']}: {e['wrong']}" for e in whole if e["wrong"]))
    say(alike(ask(engines.port, "GET", f"/got/{whole[0]['n']}.wav")[1], sound), "the sound that they get is the one that was sent, sample for sample")
    say(all(e["fields"] == {"model": names[e["does"]], "response_format": "json"} for e in whole), "and the name of the model")
    say(all(("authorization" in e["headers"]) == (e["does"] == "right") for e in whole),
        "the key goes to the engine that it belongs to, and to no other")
    say(KEY not in s.said() and "น้ำแข็ง" not in s.said() and "ice" not in s.said(), "neither a text nor a key is in the log")


def places():
    """a unix socket at both ends, engines that are not there, the pages, and what the field model does"""
    socket_ = OUT / "server.sock"
    s = server(f"tunnel=unix:{OUT}/engine.sock#thai-1", f"nobody=http://127.0.0.1:{free()}", "lost=unix:/nowhere/x.sock",
               "--listen", f"unix:{socket_}")
    ask(engines.port, "DELETE", "/got")
    status, answer = send(socket_, wav(tone()), "tunnel")
    say(status == 200 and answer["engine"] == "tunnel", "through a unix socket to a unix socket", f"{status} {answer}")
    say(socket_.stat().st_mode & 0o777 == 0o600, "nobody else on this computer can use that socket")
    say(got()[-1]["model"] == "thai-1", "a model behind # in the address goes to the engine", got()[-1]["model"])
    say(send(s.port, wav(tone()))[1].get("engine") == "tunnel", "no model in the request: the first engine")
    status, answer = send(s.port, wav(tone()), "gpt")
    say(status == 404 and all(n in why(answer) for n in ("gpt", "tunnel", "nobody", "lost")), "a model that is not there",
        f"{status}, {why(answer)}")
    for name in "nobody", "lost":
        status, answer = send(s.port, wav(tone()), name)
        say(status == 502 and why(answer).startswith(name) and not re.search(r"127\.|nowhere", why(answer)),
            f"an engine that is not there ({name})", f"{status}, {why(answer)}")
    status, answer = ask(s.port, "GET", "/health")
    say(status == 200 and answer["engines"]["tunnel"]["ok"] and not answer["engines"]["lost"]["ok"] and not answer["ok"],
        "/health knows who is there", json.dumps(answer))
    status, answer = ask(s.port, "GET", "/")
    say(status == 200 and b"curl" in answer and b"tunnel" in answer, "/ is a page for people")
    say(not re.search(r"unix:|127\.|/nowhere", answer.decode() + json.dumps(ask(s.port, "GET", "/health")[1])),
        "and neither of them says anything about addresses")
    say(f"--unix-socket {socket_} http://localhost{PATH}" in s.said(), "the log says how to try it, also through a unix socket")


def refuse():
    """what is too large, too long, too slow or no phrase is refused, and says why"""
    s = server(engine("right"), "--longest", "3", "--patience", "2")
    ask(engines.port, "DELETE", "/got")
    good, sound = wav(tone()), tone()
    for what, file, status, word in (
            ("3.1 seconds of 3", wav(tone(3.1)), 413, "3.1"),
            ("no WAV file", b"ID3" + bytes(5000), 400, "no WAV"),
            ("an empty file", b"", 400, "no WAV"),
            ("a WAV file without sound", good[:44 - 8], 400, "no sound"),
            ("44100 Hz", wav(sound, rate=44100), 400, "44100"),
            ("two channels", wav(sound, channels=2), 400, "2"),
            ("8 bits", wav(sound, bits=8), 400, "8"),
            ("floats in 16 bits", wav(sound, code=3), 400, "16000"),
            ("a data block before the format", b"RIFF" + bytes(4) + b"WAVE" + b"data" + struct.pack("<I", 4) + bytes(4) + good[12:],
             400, "no sound"),
            ("blocks that go nowhere", b"RIFF" + bytes(4) + b"WAVE" + b"LIST" + struct.pack("<I", 0xfffffff0) + bytes(400),
             400, "no sound")):
        code, answer = send(s.port, file)
        say(code == status and word in str(why(answer)), what, f"{code}, {why(answer)}")
    n = len(got())
    say(n == 0, "nothing of this went to an engine", n)
    for what, file in (("a WAV file with a LIST block and an odd length", wav(sound, before=b"LIST" + struct.pack("<I", 5) + b"INFO1\0")),
                       ("a WAV file that says 0xffffffff bytes, as programs do that write into a pipe", wav(sound, size=0xffffffff)),
                       ("an odd number of bytes", wav(sound + b"\1", size=len(sound) + 1))):
        code, answer = send(s.port, file)
        say(code == 200 and alike(ask(engines.port, "GET", "/got/-1.wav")[1], sound), what, code)
    code, answer = send(s.port, wav(b""))
    say(code == 200 and got()[-1]["sound"]["samples"] == 0, "no samples at all are a very short phrase", code)
    click = bytearray(32000)
    click[16000:16002] = struct.pack("<h", 20000)
    for what, sound_ in (("somebody far away", struct.pack("<16000h", *(v // 200 for v in array.array("h", sound)))), ("silence", bytes(32000)),
                         ("the loudest sound that there is", b"\xff\x7f\x00\x80" * 8000), ("one click, which must not be cut off", bytes(click))):
        code, answer = send(s.port, wav(sound_))
        heard = ask(engines.port, "GET", "/got/-1.wav")[1]
        say(code == 200 and alike(heard, sound_), f"{what}: as loud as it has to be", f"the loudest sample is {max(map(abs, array.array('h', heard[44:])))}")

    line, kind = f"POST {PATH} HTTP/1.1\r\nHost: x\r\n", "Content-Type: multipart/form-data; boundary=----x7\r\n"
    body = form(good, "right")
    for what, data, status in (
            ("no length", f"{line}{kind}\r\n".encode(), 411),
            ("chunked", f"{line}{kind}Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n".encode(), 411),
            ("a length that is no number", f"{line}{kind}Content-Length: -5\r\n\r\n".encode(), 400),
            ("two lengths", f"{line}{kind}Content-Length: 5\r\nContent-Length: 6\r\n\r\nhello".encode(), 400),
            ("a gigabyte, before any of it is sent", f"{line}{kind}Content-Length: 1000000000\r\n\r\n".encode(), 413),
            ("a gigabyte, and curl asks first", f"{line}{kind}Content-Length: 1000000000\r\nExpect: 100-continue\r\n\r\n".encode(), 413),
            ("a header of 100 KB", f"{line}X: {'x' * 100000}\r\n\r\n".encode(), 431),
            ("a line that is no header", f"{line}hello\r\n\r\n".encode(), 400),
            ("something that is no HTTP", b"\x16\x03\x01\x02\x00\x01\x00\x01\xfc\x03\x03\r\n\r\n", 400),
            ("a GET for the phrase's address", f"GET {PATH} HTTP/1.1\r\n\r\n".encode(), 405),
            ("a POST to the page", b"POST / HTTP/1.1\r\nContent-Length: 0\r\n\r\n", 405),
            ("another address", b"GET /etc/passwd HTTP/1.1\r\n\r\n", 404),
            ("a page in somebody's browser",
             f"{line}{kind}Origin: https://example.com\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body, 403),
            ("no form", f"{line}Content-Type: audio/wav\r\nContent-Length: {len(good)}\r\n\r\n".encode() + good, 400),
            ("a form without an edge",
             f"{line}Content-Type: multipart/form-data\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body, 400),
            ("a form with another edge",
             f"{line}Content-Type: multipart/form-data; boundary=y\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body, 400),
            ("a form without its end", f"{line}{kind}Content-Length: {len(body) - 10}\r\n\r\n".encode() + body[:-10], 400),
            ("a field without a name",
             f"{line}{kind}Content-Length: {len(body) - 5}\r\n\r\n".encode() + body.replace(b" name", b"", 1), 400),
            ("a field without an empty line",
             f"{line}{kind}Content-Length: {len(body) - 2}\r\n\r\n".encode() + body.replace(b"\r\n\r\n", b"\r\n", 1), 400),
            ("five megabytes, all sent before the first look at the answer",
             f"{line}{kind}Content-Length: 5000000\r\n\r\n".encode() + bytes(5000000), 413),
            ("a form without a file",
             f"{line}{kind}Content-Length: {len(form(None, 'right'))}\r\n\r\n".encode() + form(None, "right"), 400),
            ("an answer that is not JSON", f"{line}{kind}Content-Length: {len(form(good, 'right', response_format='srt'))}\r\n\r\n".encode()
             + form(good, "right", response_format="srt"), 400)):
        back, end = raw(s.port, data)
        code = int(back[9:12]) if back.startswith(b"HTTP/1.1 ") else 0
        say(code == status and not end and b'"message"' in back, what, back.partition(b"\r\n\r\n")[2].decode() or repr(end))
    code, answer = ask(s.port, "POST", PATH, form(good, "right", **{f"f{i}": "x" for i in range(30)}),
                       Content_Type="multipart/form-data; boundary=----x7")
    say(code == 400, "a form with 32 fields", f"{code}, {why(answer)}")
    back, _ = raw(s.port, f"{line}{kind}Content-Length: {len(body)}\r\nExpect: 100-continue\r\n\r\n".encode() + body)
    say(back.startswith(b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK"), "curl's question before a large body gets its answer", back[:21])
    begin = time.monotonic()
    back, _ = raw(s.port, f"{line}{kind}Content-Length: {len(body)}\r\n\r\n".encode() + body[:500])
    say(back[9:12] == b"408" and 1.5 < time.monotonic() - begin < 4, "a request that stops in the middle",
        f"{back[9:12].decode()} after {time.monotonic() - begin:.1f} s")
    begin = time.monotonic()
    back, _ = raw(s.port, line.encode(), 15)
    say(back[9:12] == b"408" and time.monotonic() - begin < 12, "a request that does not even begin",
        f"{back[9:12].decode()} after {time.monotonic() - begin:.1f} s")
    say(send(s.port, good)[0] == 200, "and after all this it works")


def busy():
    """one phrase at a time for each engine, a queue that ends, and what happens if somebody does not wait"""
    s = server(engine("slow/0.5"), engine("right"), engine("never"), "--patience", "20")
    ask(engines.port, "DELETE", "/got")
    with concurrent.futures.ThreadPoolExecutor(12) as pool:
        begin = time.monotonic()
        many = [pool.submit(send, s.port, wav(tone(seed=i)), "slow-0-5") for i in range(7)]
        time.sleep(0.2)
        status, answer = send(s.port, wav(tone()), "right")
        say(status == 200 and time.monotonic() - begin < 1.9, "another engine has time meanwhile: the queue of the first takes 2 s",
            f"{time.monotonic() - begin:.2f} s")
        codes = sorted(f.result()[0] for f in many)
    say(codes == [200] * 4 + [503] * 3, "seven phrases at once: four get their text, three hear that it is too much", codes)
    times = [(e["at_ms"], e["at_ms"] + e["answered_ms"]) for e in got() if e["does"].startswith("slow")]
    say(len(times) == 4 and all(b[0] >= a[1] for a, b in zip(times, times[1:])), "and the engine never has two at the same time", times)

    ask(engines.port, "DELETE", "/got")
    with socket.create_connection(("127.0.0.1", s.port)) as c:
        body = form(wav(tone()), "never")
        c.sendall(f"POST {PATH} HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=----x7\r\n"
                  f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        time.sleep(0.7)
    end = time.monotonic() + 3
    while not ((e := got()) and e[0].get("hung_up_ms")) and time.monotonic() < end:
        time.sleep(0.05)
    say(len(e) == 1 and e[0].get("hung_up_ms") and 500 < e[0]["hung_up_ms"] < 3000,
        "who hangs up does not leave work behind: the engine is told", e and e[0].get("hung_up_ms"))
    say("did not wait" in s.said(), "the log says so")


def crowd():
    """twenty at the same time, others that only hold a line, and the memory that all this takes"""
    s = server(engine("right"))
    memory = lambda what: int(re.search(rf"{what}:\s*(\d+) kB", pathlib.Path(f"/proc/{s.process.pid}/status").read_text())[1]) // 1024
    before = memory("VmHWM")
    body = form(wav(tone(29)), "right")
    head = (f"POST {PATH} HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=----x7\r\n"
            f"Content-Length: {len(body)}\r\n\r\n").encode()
    held = [socket.create_connection(("127.0.0.1", s.port)) for _ in range(20)]
    for c in held:
        c.sendall(head + body[:-1])                            # 19 MB in all, and none of them is ready
    time.sleep(0.5)
    back, end = raw(s.port, b"GET /health HTTP/1.1\r\n\r\n")
    say(back == b"", "the 21st is sent away", repr(end or back))
    held.pop().close()
    time.sleep(0.2)
    say(ask(s.port, "GET", "/health")[0] == 200, "as soon as one has gone, there is room again")
    for c in held:
        c.sendall(body[-1:])
    codes = []
    for c in held:
        c.settimeout(20)
        codes.append(c.recv(12)[-3:].decode())
        c.close()
    say(codes.count("200") + codes.count("503") == 19 and codes.count("200") >= 4, "each of them gets an answer",
        f"{codes.count('200')} texts, {codes.count('503')} times: too much to do")
    say(memory("VmHWM") - before < 130, "memory stays small", f"{before} MB, at most {memory('VmHWM')} MB")


def outside():
    """sound does not leave our own network, unless somebody wants it"""
    addresses = "http://8.8.8.8", "https://8.8.8.8", "http://[2606:4700:4700::1111]", "http://[::ffff:8.8.8.8]"
    names = [f"e{i}={a}" for i, a in enumerate(addresses)]
    s = server(*names, env=[("SPEECH_KEY_E0", KEY)])
    for i, a in enumerate(addresses):
        status, answer = send(s.port, wav(tone()), f"e{i}")
        say(status == 502 and "outside" in why(answer), f"{a} gets nothing", f"{status}, {why(answer)}")
    ask(s.port, "GET", "/health")
    say("goes out" not in s.said(), "there was not even a connection")
    s = server(*names, "--outside", env=[("SPEECH_KEY_E0", KEY)])
    status, answer = send(s.port, wav(tone()), "e0")
    say(status == 502 and "https" in why(answer) and "goes out" not in s.said(), "with --outside, but not without encryption",
        f"{status}, {why(answer)}")
    ask(s.port, "GET", "/health")
    say("goes out" not in s.said(), "/health does not ask a service outside")
    status, answer = send(s.port, wav(tone()), "e1")
    say(status == 502 and "goes out to ('8.8.8.8', 443)" in s.said(), "with --outside and https it would go (the test stops it)",
        f"{status}, {why(answer)}")

    near = ("127.0.0.1", "::1", "192.168.7.5", "10.0.2.15", "172.16.0.1", "100.100.1.2", "fd7a:115c:a1e0::1", "fe80::1%eth0",
            "::ffff:192.168.7.5")
    far = "8.8.8.8", "1.1.1.1", "2606:4700::1", "::ffff:8.8.8.8", "100.128.0.1"
    look = "import sys; sys.path[0] = sys.argv[1]; import server; print(*[a for a in sys.argv[2:] if server.ours(a)], sep='\\n')"
    probe = subprocess.run([sys.executable, "-B", "-c", look, LAB / "tools/speech", *near, *far], capture_output=True, text=True)
    say(tuple(probe.stdout.split()) == near, "which addresses are ours", " ".join(probe.stdout.split()) or probe.stderr[-300:])


def nonsense():
    """a thousand requests with something changed in them. The server must answer each one, and never stumble"""
    s = server(engine("right"), "--patience", "1")
    head = f"POST {PATH} HTTP/1.1\r\nHost: x\r\nContent-Type: multipart/form-data; boundary=----x7\r\nContent-Length: %d\r\n\r\n"
    body = form(wav(tone(0.2)), "right")
    dice, codes = random.Random(int(os.environ.get("SEED", 1))), {}
    words = [b"\r\n", b"\r\n\r\n", b"--", b"------x7", b"\0", b"\xff" * 9, b"data", b"fmt ", b"RIFF", b"name=\"", b";", b":", b" ",
             b"9" * 30, b"-1", b"boundary="]

    def one(seed):
        dice, in_head = random.Random(seed), seed < 0.3        # a third in the head, the others in the body, whose length is right then
        data = bytearray((head % len(body)).encode() if in_head else body)
        edges = [m.start() for m in re.finditer(rb"\r\n|WAVE|data", data)]
        for _ in range(dice.choice((1, 1, 2, 5))):
            at = min(len(data) - 1,
                     max(0, dice.choice(edges) + dice.randint(-12, 60)) if dice.random() < 0.9 else dice.randrange(len(data)))
            what = dice.randrange(4)
            if what == 0:
                data[at] ^= 1 << dice.randrange(8)
            elif what == 1:
                del data[at:at + dice.choice((1, 2, 4, 30))]
            elif what == 2:
                data[at:at] = dice.choice(words)
            else:
                data[at:at + 4] = struct.pack("<I", dice.choice((0, 1, 0x7fffffff, 0xffffffff, 0x80000000)))
        data = data + body if in_head else (head % len(data)).encode() + data
        try:
            with socket.create_connection(("127.0.0.1", s.port)) as c:
                c.settimeout(20)
                c.sendall(data)
                back = b""
                while part := c.recv(1 << 16):
                    back += part
                return back[9:12].decode() if back.startswith(b"HTTP/1.1 ") else "hung up"
        except ConnectionError:
            return "hung up"
    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        for code in pool.map(one, (dice.random() for _ in range(1000))):
            codes[code] = codes.get(code, 0) + 1
    say(set(codes) <= {"200", "400", "404", "405", "408", "411", "413", "431", "503", "hung up"} and codes.get("200", 0) > 20
        and codes.get("400", 0) > 200 and codes.get("hung up", 0) < 20, "a thousand broken requests", codes)
    say(send(s.port, wav(tone()))[0] == 200, "and it still works")


class Answer(ctypes.Structure):                                # the beginning of struct speech_answer
    _fields_ = [("text", ctypes.c_char_p), ("n", ctypes.c_size_t), ("status", ctypes.c_int), ("wrong", ctypes.c_char_p),
                ("state", ctypes.c_int), ("rest", ctypes.c_char * 1000)]


def pi():
    """the code with which the Pi sends a phrase and reads the answer, src/core/speech.c: at the server, then at every engine without it"""
    if not (LAB / "src/core/speech.c").exists():
        return say(False, "src/core/speech.c is not there")
    library = OUT / "speech.so"
    subprocess.run(["gcc", "-shared", "-fPIC", "-O1", "-o", library, *(LAB / f"src/core/{f}.c" for f in ("speech", "text"))], check=True)
    c = ctypes.CDLL(library)
    c.speech_ask.restype = ctypes.c_bool
    c.speech_bytes.restype = ctypes.c_size_t
    sound = tone(4)

    def phrase(port, path, model, patience=8.0):
        """As on the Pi: small pieces, and it listens while it sends"""
        request, answer, text, at = ctypes.create_string_buffer(2000), Answer(), ctypes.create_string_buffer(400), ctypes.c_void_p()
        samples = (ctypes.c_int16 * (len(sound) // 2)).from_buffer_copy(sound)
        assert c.speech_ask(request, b"flow-lab", port, path.encode(), model.encode(), samples, len(samples))
        c.speech_listen(ctypes.byref(answer), text, ctypes.c_size_t(400))
        end, sent = time.monotonic() + patience, 0
        with socket.create_connection(("127.0.0.1", port)) as s:
            s.setblocking(False)
            while not answer.state and time.monotonic() < end:
                try:
                    if n := c.speech_bytes(request, ctypes.c_size_t(sent), ctypes.byref(at)):
                        sent += s.send(ctypes.string_at(at, min(n, 1400)))
                except BlockingIOError:
                    pass
                except ConnectionError:
                    sent = 1 << 40                             # it cannot send any more, but there may be an answer
                try:
                    data = s.recv(1460)
                    c.speech_read(ctypes.byref(answer), data, ctypes.c_size_t(len(data))) if data else c.speech_end(ctypes.byref(answer))
                except BlockingIOError:
                    time.sleep(0.0005)
                except ConnectionError:
                    c.speech_end(ctypes.byref(answer))
        c.speech_end(ctypes.byref(answer))
        return answer.state == 1, text.value.decode(), (answer.wrong or b"").decode(), answer.status

    s = server(engine("right"), engine("status/503"), engine("never"), "--patience", "1")
    short = server(engine("right"), "--longest", "3.9")
    ask(engines.port, "DELETE", "/got")
    good, text, wrong, status = phrase(s.port, PATH, "right")
    say(good and text == ask(engines.port, "GET", "/list")[1]["right"]["text"], "the Pi's code gets its text", text or wrong)
    e = got()[-1]
    say(alike(ask(engines.port, "GET", "/got/-1.wav")[1], sound) and not e["wrong"], "and its sound arrives at the engine, sample for sample")
    good, text, wrong, status = phrase(short.port, PATH, "right")
    say(not good and status == 413 and "3.9 seconds" in text, "too long: the Pi can show why", f"{status} {text}")
    for name, code in ("status-503", 502), ("never", 504), ("typhoon", 404):
        good, text, wrong, status = phrase(s.port, PATH, name)
        say(not good and status == code and name in text, f"engine {name}: the Pi can show why", f"{status} {text}")
    listed = ask(engines.port, "GET", "/list")[1]
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        for way, (good, text, wrong, status) in zip(listed, pool.map(lambda w: phrase(engines.port, "/" + w, "x"), listed)):
            wanted = listed[way]["text"]
            clean = wanted and " ".join(wanted.split())
            say(good == (wanted is not None) and (not good or text == clean), f"the Pi's code against {way}",
                text if good else f"{status} {wrong} {text}")


# In place of docker and ssh: it writes down how it was called, and then it is one of the test's engines, at the socket that they would make
FAKE = """
import os, re, sys
name, words = os.path.basename(sys.argv[0]), sys.argv[1:]
with open(os.environ["CALLS"], "a") as calls:
    print([name, *words], file=calls)
if name == "docker" and words[0] == "run":
    folder = next(w for w in words if w.endswith(":/run/speech"))[:-len(":/run/speech")]
    place = folder + "/" + next(w for w in words if w.startswith("/run/speech/"))[len("/run/speech/"):]
elif name == "ssh":
    place = words[words.index("-L") + 1].split(":")[0]
elif words[0] == "build":
    sys.exit(open(os.environ["CALLS"] + ".built", "x").close())
else:                                                          # docker ps: there is none
    sys.exit(words[0] == "image" and not os.path.exists(os.environ["CALLS"] + ".built"))
os.execv(sys.executable, [sys.executable, "-B", os.environ["ENGINES"], "unix:" + place])
"""


def start():
    """start.sh starts the engines and the server with one line, starts again what has died, and leaves nothing behind"""
    folder = OUT / "start"
    for name in "bin", "run":
        (folder / name).mkdir(parents=True)
    for name in "docker", "ssh":
        (folder / "bin" / name).write_text(f"#!{sys.executable}{FAKE}")
        (folder / "bin" / name).chmod(0o755)
    (folder / "a model.bin").write_bytes(b"x")
    port = free()
    env = {**os.environ, "PATH": f"{folder}/bin:{os.environ['PATH']}", "XDG_RUNTIME_DIR": f"{folder}/run", "SPEECH_GPU": "/dev/null",
           "XDG_CACHE_HOME": f"{folder}/cache", "CALLS": f"{folder}/calls", "ENGINES": str(LAB / "test/speech-server.py")}

    def run(*words):
        log = open(folder / "log", "w+")
        p = subprocess.Popen([LAB / "tools/speech/start.sh", *words, "--listen", f"127.0.0.1:{port}"], env=env, stdout=log, stderr=log,
                             start_new_session=True)
        end = time.monotonic() + 30
        while p.poll() is None and "\nReady" not in said() and time.monotonic() < end:
            time.sleep(0.05)
        return p

    def said():
        return (folder / "log").read_text()

    def family(p):
        """all processes of its session, also those whose parents have gone. Z: it has ended, and only its number is left"""
        found = []
        for stat in pathlib.Path("/proc").glob("[0-9]*/stat"):
            try:
                state, _, _, session = stat.read_text().rpartition(")")[2].split()[:4]
                if int(session) == p.pid and state != "Z":
                    found.append((int(stat.parent.name), (stat.parent / "cmdline").read_bytes().replace(b"\0", b" ").decode()))
            except OSError:                                    # it has ended meanwhile
                pass
        return found

    def ended(p, code):
        """has it ended with this code, and is everything gone that it had started or made?"""
        try:
            code_, end = p.wait(15), time.monotonic() + 5
        except subprocess.TimeoutExpired:
            code_, end = "it does not end", 0
        while family(p) and time.monotonic() < end:
            time.sleep(0.05)
        left = family(p), [f.name for f in (folder / "run").iterdir()]
        for pid, _ in left[0]:
            os.kill(pid, signal.SIGKILL)
        return code_ == code and left == ([], []), f"{code_}, left: {left}"

    p = run(f"gpu={folder}/a model.bin", "mac=me@my-mac:50065")
    say("\nReady" in said(), "one line starts two engines and the server", said()[-600:])
    calls = [ast.literal_eval(line) for line in (folder / "calls").read_text().splitlines()]
    box, tunnel = next(c for c in calls if c[:2] == ["docker", "run"]), next(c for c in calls if c[0] == "ssh")
    wanted = ("--network none", "--read-only", "--memory 1000m --memory-swap 1000m", "--cap-drop ALL", "--security-opt no-new-privileges",
              f"{LAB}/tools/speech:/speech:ro", f"{folder}/a model.bin:/model.ears:ro", "--on GPU")
    say(all(w in " ".join(box) for w in wanted), "the box has no network, little memory, and changes nothing", " ".join(box))
    built = [c for c in calls if c[:2] == ["docker", "build"]]
    say(len(built) == 1 and built[0][-1] == f"{LAB}/tools/speech/gpu" and built[0][built[0].index("-t") + 1] in box,
        "it was built before the first use", built)
    say(tunnel[-1] == "me@my-mac" and any(w.endswith("/mac.sock:127.0.0.1:50065") for w in tunnel) and "-N" in tunnel
        and "BatchMode=yes" in tunnel, "the tunnel ends at that computer, and starts nothing there", " ".join(tunnel))
    say(all(send(port, wav(tone()), name)[1].get("engine") == name for name in ("gpu", "mac")), "both engines answer")
    for pid, line in family(p):
        if "gpu.sock" in line and "speech-server" in line:
            os.kill(pid, signal.SIGKILL)
    gone, begin = send(port, wav(tone()), "gpu"), time.monotonic()
    say(gone[0] == 502 and send(port, wav(tone()), "mac")[0] == 200, "one has died: the other one works on", f"{gone[0]}, {why(gone[1])}")
    while send(port, wav(tone()), "gpu")[0] != 200 and time.monotonic() - begin < 20:
        time.sleep(0.2)
    say(send(port, wav(tone()), "gpu")[0] == 200 and "Again in 5 seconds" in said(), "and it comes back",
        f"{time.monotonic() - begin:.1f} s")
    p.terminate()
    good, more = ended(p, 0)
    say(good, "systemd ends it: everything is gone", more)
    for i in range(4):                                         # a fault here would show only sometimes
        p = run(f"gpu={folder}/a model.bin", "mac=me@my-mac:50065")
        time.sleep(i / 10)
        os.killpg(p.pid, signal.SIGINT)                        # as a terminal does it: everybody gets it at once
        good, more = ended(p, 130)
        if not good:
            break
    say(good, "Ctrl-C ends it, four times: everything is gone", more)
    p = run(f"gpu={folder}/nothing")
    good, more = ended(p, 1)
    say(good and "there is no file" in said(), "a file that is not there", said().strip())
    say("Traceback" not in said(), "start.sh has not stumbled", "")


PARTS = {f.__name__: f for f in (ways, places, refuse, busy, crowd, outside, nonsense, pi, start)}


def one_engine(place, clip):
    """An engine that runs: its text, and that nonsense does not hurt it"""
    place, clip = pathlib.Path(place), pathlib.Path(clip).read_bytes()
    status, about = ask(place, "GET", "/health")
    say(status == 200 and about["ok"], "it is there", about)
    status, first = send(place, clip)
    say(status == 200 and first["text"], "it finds words", first)
    say(send(place, clip)[1]["text"] == first["text"], "and the same ones again")
    say(send(place, wav(bytes(32000)))[1].get("text") == "", "silence has no text")
    for what, file, code in (("nothing", b"", 400), ("44100 Hz", wav(tone(), rate=44100), 400),
                             ("a minute", wav(bytes(32000 * 60)), 400), ("31 seconds", wav(bytes(32000 * 31)), 400)):
        status, answer = send(place, file)
        say(status == code, what, f"{status}, {why(answer)}")
    for what, sound in (("0 samples", b""), ("one sample", b"\1\0"), ("a tenth of a second", tone(0.1)),
                        ("the loudest sound", b"\xff\x7f\x00\x80" * 16000), ("30.7 seconds", tone(30.7))):
        status, answer = send(place, wav(sound))
        say(status == 200, what, answer)
    say(send(place, clip)[1]["text"] == first["text"], "after all this the text is still the same")
    gpu, worked = "GPU" in about["on"], ask(place, "GET", "/health")[1]["gpu_busy_ms"] - about["gpu_busy_ms"]
    say(worked > 0 if gpu else worked == 0, "the GPU has worked for it" if gpu else "it is on the processor, and the GPU had nothing to do",
        f"{worked} ms")


if __name__ == "__main__":
    if sys.argv[1:] == ["list"]:
        sys.exit("\n".join(f"{name:10} {f.__doc__}" for name, f in PARTS.items()))
    if sys.argv[1:2] == ["--engine"]:
        one_engine(*sys.argv[2:])
    elif wrong := set(sys.argv[1:]) - set(PARTS):
        sys.exit(f"there is no part {', '.join(wrong)}\n\n{__doc__}")
    else:
        with tempfile.TemporaryDirectory(prefix="speech-") as folder:
            OUT, servers, port = pathlib.Path(folder), [], free()
            engines = Program("engines", LAB / "test/speech-server.py", f"127.0.0.1:{port}", f"unix:{folder}/engine.sock", port=port)
            try:
                for name in sys.argv[1:] or PARTS:
                    try:
                        PARTS[name]()
                    except Exception:
                        say(False, f"{name}: the test itself has stumbled", traceback.format_exc())
                    log = "".join(s.said() for s in servers)
                    say("Traceback" not in log and "exception" not in log.lower(), f"{name}: no server has stumbled",
                        log[log.find("Traceback"):][:1500] if "Traceback" in log else "")
                    say("WATCH: writes" not in log, f"{name}: nothing was written to a disk",
                        "".join(re.findall("WATCH: writes.*", log))[:300])
                    while servers:
                        servers.pop().end()
                say("Traceback" not in engines.said(), "the engines of the test have not stumbled either",
                    engines.said()[-1500:] if "Traceback" in engines.said() else "")
            finally:
                for program in (engines, *servers):
                    program.end()
    print(f"\n{len(failed)} failed: {', '.join(failed)}" if failed else "\nall passed")
    sys.exit(bool(failed))
