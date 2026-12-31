#!/usr/bin/env python3
"""The receiver on black: takes the phrases that the Pi sends while its button is held, counts what is missing, hands them to a speech model, and answers with the text.

  receive.py --engine unix:/run/user/1000/rpi-flow-speech/gpu.sock --lan      the speech model of ../../flow-os-pi/tools/speech, or its server
  receive.py --lan                                       no model: the Pi only gets to know that all of it arrived
  receive.py ... --keep ~/voice-pi                       writes each phrase as a WAV, too. Not into a git repository

  --listen ADDRESS:PORT      may be there several times. If not: 127.0.0.1:6415. --lan: also this computer's address in the network at home, port 6415
  --only ADDRESS             of the Pi: nobody else may send
  --name NAME                of the engine, if the server behind --engine has several

What happens to the sound: it stays in this program's memory until the text is there, and with --keep in that folder. The log has lengths, times, loudness and what is missing, never a text.
The text of the last phrase stays in the memory until the next one, because the Pi asks again if an answer got lost. An engine has to be on this computer. Python's own library is enough."""
import argparse, array, http.client, http.server, ipaddress, json, math, os, pathlib, re, socket, sys, threading, time, urllib.parse
HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
for place in (HERE, HERE.parents[1] / "flow-os-pi/tools/speech"): sys.path.append(str(place))
import sound                                            # the form and the WAV, from strangers: that of Flow OS, not a copy

PATH, PORT, LONGEST = "/v1/audio/transcriptions", 6415, 30
MOST = LONGEST * sound.RATE * 2 + 8192                  # bytes: a phrase, and the form around it


def log(words): print(time.strftime("%H:%M:%S"), "".join(c if c.isprintable() else "?" for c in words), flush=True)


class Refused(Exception):
    def __init__(self, status, why): super().__init__(why); self.status, self.why = status, why


class Engine:
    """A program on this computer that writes a phrase down, in the form that OpenAI made common"""
    def __init__(self, address, name):
        self.name, self.file, self.path = name, None, PATH
        if address.startswith("unix:"): self.file = address[5:]; return
        url = urllib.parse.urlsplit(address)
        try: here = url.hostname == "localhost" or ipaddress.ip_address(url.hostname or "").is_loopback
        except ValueError: here = False
        if url.scheme != "http" or not here: sys.exit("--engine: unix:/a/file or http://127.0.0.1:PORT/PATH. The sound does not leave this computer")
        self.host, self.port, self.path = url.hostname, url.port or 80, url.path if url.path not in ("", "/") else PATH

    def hear(self, samples):
        edge = "voice-" + os.urandom(12).hex()
        body = (f'--{edge}\r\nContent-Disposition: form-data; name="model"\r\n\r\n{self.name}\r\n' if self.name else "") + \
            f'--{edge}\r\nContent-Disposition: form-data; name="file"; filename="phrase.wav"\r\nContent-Type: audio/wav\r\n\r\n'
        body = body.encode() + sound.wav(samples) + f"\r\n--{edge}--\r\n".encode()
        to = http.client.HTTPConnection("localhost" if self.file else self.host, None if self.file else self.port, timeout=25)
        try:
            if self.file: to.sock = socket.socket(socket.AF_UNIX); to.sock.settimeout(25); to.sock.connect(self.file)
            to.request("POST", self.path, body, {"Content-Type": f"multipart/form-data; boundary={edge}"})
            answer = to.getresponse(); said = json.loads(answer.read(1 << 20))
            if answer.status != 200 or not isinstance(said.get("text"), str): raise Refused(502, f"the speech model refuses, with {answer.status}")
            return said["text"]
        except (OSError, http.client.HTTPException, ValueError, AttributeError): raise Refused(502, "the speech model does not answer") from None
        finally: to.close()


class Phrases:
    """What came, from each start of a Pi. One number = one phrase, however often it comes"""
    def __init__(self): self.lock, self.start, self.last, self.got, self.missing, self.now = threading.Lock(), None, 0, 0, 0, {}

    def take(self, start, number):
        """-> its place, and is it new?"""
        with self.lock:
            if start != self.start:
                if self.start: log("the Pi has started anew: it counts from 1 again")
                self.start, self.last, self.now = start, 0, {}
                if number > 1: log(f"the first that I hear of this start is phrase {number}")
                self.last = number - 1
            if number in self.now: return self.now[number], False
            if number <= self.last: raise Refused(409, "an old phrase")
            if number > self.last + 1: self.missing += number - self.last - 1; log(f"MISSING: {number - self.last - 1} phrases before number {number}")
            self.last, self.got = number, self.got + 1
            place = {"done": threading.Event(), "answer": None}; self.now = {number: place}
            return place, True


phrases = Phrases()


def loud(samples):
    """How loud it is on average and at its peak, in dB below the loudest that there is"""
    x = array.array("h", samples); db = lambda v: f"{20 * math.log10(v / 32768):.0f}" if v else "-inf"
    return f"{db(math.sqrt(sum(v * v for v in x) / len(x)))} dB, peak {db(max(max(x), -min(x)))} dB" if x else "empty"


def ours(address):
    a = ipaddress.ip_address(address.split("%")[0]); a = getattr(a, "ipv4_mapped", None) or a
    return str(a) == options.only if options.only else not a.is_global


def keep(samples, start, number):
    file = options.keep / f"{time.strftime('%Y%m%d-%H%M%S')}-{start}-{number}.wav"
    with open(os.open(file, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f: f.write(sound.wav(samples))


class Answer(http.server.BaseHTTPRequestHandler):
    timeout, server_version, sys_version = 20, "voice-pi", ""

    def send(self, status, said):
        body = json.dumps(said, ensure_ascii=False).encode()
        self.send_response(status)
        for name, value in (("Content-Type", "application/json; charset=utf-8"), ("Content-Length", len(body)), ("Connection", "close"), ("Cache-Control", "no-store")): self.send_header(name, str(value))
        self.end_headers(); self.wfile.write(body); self.close_connection = True

    def do_POST(self):
        try: status, said = self.phrase()
        except sound.Wrong as e: status, said = 400, {"error": {"message": str(e)}}
        except Refused as e: status, said = e.status, {"error": {"message": e.why}}
        except OSError: return log("the line broke before the phrase was here: the Pi sends it again")
        if status != 200: log(f"refused with {status}: {said['error']['message']}")
        try: self.send(status, said)
        except OSError: log("the line broke before the text was at the Pi: it asks again")

    def phrase(self):
        path, _, query = self.path.partition("?"); size = self.headers.get("Content-Length", "")
        if path != PATH: raise Refused(404, f"there is only {PATH}")
        if "Origin" in self.headers: raise Refused(403, "not for web pages")
        about = re.fullmatch(r"start=([0-9a-f]{8})&phrase=([1-9]\d{0,8})&samples=(\d{1,7})&lost=(\d{1,9})", query)
        if not about: raise Refused(400, "the numbers of the phrase are missing")
        if not re.fullmatch(r"\d{1,9}", size) or int(size) > MOST: raise Refused(413, f"at most {LONGEST} seconds at a time")
        body = self.rfile.read(int(size))
        if len(body) < int(size): raise OSError
        samples = sound.samples(sound.form(self.headers.get("Content-Type", ""), body).get("file", b""))
        start, number, taken, lost = about[1], *map(int, about.groups()[1:]); got = len(samples) // 2
        place, new = phrases.take(start, number)
        if not new:                                     # its answer got lost, or is still being made
            log(f"phrase {number} once more: not counted, not kept again")
            place["done"].wait(27)
            return place["answer"] or (504, {"error": {"message": "the speech model takes too long"}})
        try:
            missing = max(taken - got, 0) + lost
            log(f"phrase {number}: {got} samples, {got / sound.RATE:.2f} s, {loud(samples)}, " + (f"MISSING: {missing}" if missing else "all of it"))
            if options.keep: keep(samples, start, number)
            begin = time.monotonic()
            text = options.engine.hear(samples) if options.engine else f"{got / sound.RATE:.1f} s arrived. No speech model listens here."
            if options.engine: log(f"phrase {number}: {len(text)} characters after {(time.monotonic() - begin) * 1000:.0f} ms")
            place["answer"] = 200, {"text": text}
        except Refused as e: place["answer"] = e.status, {"error": {"message": e.why}}
        except OSError as e: log(f"phrase {number} could not be kept: {e.strerror}"); place["answer"] = 500, {"error": {"message": "it could not be written down"}}
        finally: place["done"].set()
        return place["answer"]

    def log_message(self, *_): pass


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def verify_request(self, _, who):
        if ours(who[0]): return True
        log("hung up: somebody who may not send"); return False

    def handle_error(self, *_): log(f"a connection broke: {type(sys.exc_info()[1]).__name__}")


def lan():
    """This computer's address in the network at home: the one with which it would go out. Nothing is sent to find it"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s: s.connect(("192.0.2.1", 9)); return s.getsockname()[0]


if __name__ == "__main__":
    a = argparse.ArgumentParser(usage=__doc__)
    a.add_argument("--listen", action="append"); a.add_argument("--lan", action="store_true"); a.add_argument("--engine"); a.add_argument("--name", default="")
    a.add_argument("--keep", type=lambda p: pathlib.Path(p).expanduser().resolve()); a.add_argument("--only")
    options = a.parse_args()
    if options.engine: options.engine = Engine(options.engine, options.name)
    if options.keep:
        if any((p / ".git").exists() for p in (options.keep, *options.keep.parents)): sys.exit("--keep: that folder is in a git repository. A voice does not belong there")
        options.keep.mkdir(mode=0o700, parents=True, exist_ok=True); log("KEEPS every phrase as a file")
    places = options.listen or [f"127.0.0.1:{PORT}"]
    if options.lan: places = [*places, f"{lan()}:{PORT}"]
    servers = []
    for place in places:
        host, _, port = place.rpartition(":")
        if host in ("", "0.0.0.0"): sys.exit("--listen ADDRESS:PORT, and not all addresses at once")
        servers.append(Server((host, int(port)), Answer))
    log(f"ready, at {len(servers)} addresses, {'with' if options.engine else 'without'} a speech model")
    for s in servers[1:]: threading.Thread(target=s.serve_forever, daemon=True).start()
    try: servers[0].serve_forever()
    except KeyboardInterrupt: pass
