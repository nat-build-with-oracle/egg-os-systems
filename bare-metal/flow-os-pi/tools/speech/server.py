#!/usr/bin/env python3
"""Speech to text for the Raspberry Pi with the orb. It runs on a computer near the Pi, gets the phrases that were spoken there, lets a
speech model write them down, and sends the text back. Python's own library is enough.

  server.py gpu=unix:/run/user/1000/rpi-flow-speech/gpu.sock ane=unix:/run/user/1000/rpi-flow-speech/ane.sock --lan

Each NAME=ADDRESS is an engine: another program that does the work. (start.sh starts engines and server in one line.) An ADDRESS is
  unix:/a/file.sock        a program on this computer, or the end of an ssh tunnel
  http://HOST:PORT/PATH    a program in your own network. Without a path: /v1/audio/transcriptions
  https://HOST/PATH#MODEL  a service. MODEL is what the service calls its model. Its key comes from the environment: SPEECH_KEY_NAME

The Pi, or anybody else in your network, sends a phrase like this, with the name of an engine in the field "model" (none: the first engine):
  curl -F model=gpu -F file=@hello.wav http://127.0.0.1:6414/v1/audio/transcriptions
and gets {"text": "...", "engine": "gpu", "ms": 97}. The file is a WAV with 16000 samples a second, 16 bits, one channel.
  /health   says how the engines are; / is a page for people

What happens to the sound: it stays in this program's memory until the text is there. Nothing is stored. The log has times and lengths,
never a text. Sound does not leave your own network: an engine outside of it is not even contacted, unless you say --outside.
Between the Pi and this program it is not encrypted. That is for a network at home, where you trust everybody."""
import argparse, asyncio, ipaddress, json, os, re, socket, ssl, sys, time, urllib.parse
if sys.version_info < (3, 11):
    sys.exit("this needs Python 3.11 or a newer one")
import sound
from sound import Wrong

PATH = "/v1/audio/transcriptions"
HEAD, ANSWER = 1 << 16, 1 << 20                                # bytes: of a request before its body, of an engine's answer
CONNECTIONS, QUEUE = 20, 4                                     # so many at once; so many phrases at an engine: it works on one of them


class Refused(Exception):
    """An answer that is not a text: the status of HTTP, and why"""
    def __init__(self, status, why):
        super().__init__(why)
        self.status, self.why = status, why


def log(words):                                                # some of them come from strangers
    print(time.strftime("%H:%M:%S"), "".join(c if c.isprintable() else "?" for c in words), file=sys.stderr, flush=True)


# ---- HTTP, as much of it as is needed at both ends

async def head(reader):
    """The first line and the headers, names in small letters"""
    first, *lines = (await reader.readuntil(b"\r\n\r\n"))[:-4].decode("latin-1").split("\r\n")
    headers = {}
    for line in lines:
        name, colon, value = line.partition(":")
        name, value = name.lower(), value.strip()
        if not colon or not name or name.strip() != name or (name == "content-length" and headers.get(name, value) != value):
            raise Wrong("a header is broken")
        headers[name] = f"{headers[name]}, {value}" if name in headers and name != "content-length" else value
    return first, headers


async def answer_of(reader):
    """An engine's answer: its status and its body, however it comes"""
    status = 100
    while status < 200:                                        # "100 Continue": more is to come
        first, headers = await head(reader)
        if not (line := re.fullmatch(r"HTTP/1\.[01] (\d{3})(?: .*)?", first)):
            raise Wrong("that is no HTTP")
        status = int(line[1])
    parts, total = [], 0
    chunked = headers.get("transfer-encoding", "").lower() == "chunked"
    size = headers.get("content-length", "")
    if not re.fullmatch(r"[0-9]{0,18}", size):
        raise Wrong("its answer has a wrong length")
    while True:
        if chunked:
            line = (await reader.readuntil(b"\n")).split(b";")[0].strip()
            if not re.fullmatch(rb"[0-9a-fA-F]{1,8}", line):
                raise Wrong("a chunk has no length")
            n = int(line, 16)
        else:
            n = int(size or -1)                                # -1: until the connection ends
        if total + n > ANSWER:
            raise Wrong("its answer is too long")
        part = await (reader.readexactly(n) if n >= 0 else reader.read(HEAD))
        parts.append(part)
        total += len(part)
        if chunked and n:
            await reader.readexactly(2)
        elif n >= 0 or not part:
            return status, b"".join(parts)


# ---- the engines

def reason(e):
    """Why an engine gives no text, without its address: the Pi shows this on its screen"""
    if isinstance(e, asyncio.IncompleteReadError):
        return "it has hung up"
    if isinstance(e, asyncio.LimitOverrunError):
        return "a line in its answer is too long"
    if isinstance(e, OSError) and not isinstance(e, ssl.SSLError):
        return os.strerror(e.errno) if (e.errno or 0) > 0 else e.strerror or "no answer"
    return str(e)


class Engine:
    def __init__(self, given):
        self.name, _, address = given.partition("=")
        self.address, _, model = address.partition("#")        # without a key or anything else that belongs in no log
        self.model = model or self.name
        self.key = os.environ.get(f"SPEECH_KEY_{re.sub(r'[^A-Z0-9]', '_', self.name.upper())}", "")
        if not re.fullmatch(r"[\w.-]{1,32}", self.name, re.ASCII):
            raise SystemExit(f"{given}: an engine is NAME=ADDRESS, and the name has only letters, digits, dots and dashes")
        self.file = self.address[5:] if self.address.startswith("unix:") else None
        try:
            url = urllib.parse.urlsplit(self.address)
            self.host, self.tls, self.port = url.hostname, url.scheme == "https", url.port or (443 if url.scheme == "https" else 80)
            if self.file is None and (url.scheme not in ("http", "https") or not self.host or "@" in url.netloc or url.query):
                raise ValueError
        except ValueError:
            raise SystemExit(f"{given}: the address must be unix:/a/file, http://HOST:PORT/PATH or https://HOST/PATH") from None
        self.called = "localhost" if self.file else url.netloc                                     # for the header Host
        self.path = url.path if url.path not in ("", "/") and not self.file else PATH
        self.turn, self.waiting, self.phrases, self.last = asyncio.Lock(), 0, 0, None

    async def connect(self):
        if self.file:
            return await asyncio.open_unix_connection(self.file, limit=HEAD)
        found = await asyncio.get_running_loop().getaddrinfo(self.host, self.port, type=socket.SOCK_STREAM)
        address = found[0][4][:2]
        if not ours(address[0]):                               # looked at before the first packet, and each time: names can change
            if not options.outside:
                raise Wrong("it is outside of your network, and sound does not leave it. If it should: --outside")
            if not self.tls:
                raise Wrong("it is outside of your network: only with https")
        return await asyncio.open_connection(
            *address, limit=HEAD, **({"ssl": ssl.create_default_context(), "server_hostname": self.host} if self.tls else {}))

    async def ask(self, method, path, kind="", body=b""):
        """One request to the engine -> the status of its answer, and its JSON; None if it is something else"""
        reader, writer = await self.connect()
        try:
            lines = [f"{method} {path} HTTP/1.1", f"Host: {self.called}", "Accept: application/json", "User-Agent: rpi-flow-speech",
                     "Connection: close", f"Content-Length: {len(body)}", *([f"Content-Type: {kind}"] if kind else []),
                     *([f"Authorization: Bearer {self.key}"] if self.key else [])]
            writer.write("\r\n".join(lines).encode() + b"\r\n\r\n" + body)
            status, said = await answer_of(reader)             # not after everything is sent: who refuses may not read it all
        finally:
            writer.close()
        try:
            said = json.loads(said)
        except (ValueError, RecursionError):
            said = None
        return status, said if isinstance(said, dict) else None

    async def hear(self, samples):
        """A phrase -> its text, and how long that took. One after the other: a second one at the same time would only make both slow"""
        if self.waiting >= QUEUE:
            raise Refused("503 Service Unavailable", f"{self.name} has too much to do")
        edge = "speech-" + os.urandom(12).hex()
        body = "".join(f'--{edge}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n{value}\r\n'
                       for name, value in (("model", self.model), ("response_format", "json")))
        body += f'--{edge}\r\nContent-Disposition: form-data; name="file"; filename="phrase.wav"\r\nContent-Type: audio/wav\r\n\r\n'
        body = body.encode() + sound.wav(sound.lift(samples)) + f"\r\n--{edge}--\r\n".encode()
        self.waiting += 1
        try:
            async with self.turn:
                begin = time.monotonic()
                try:
                    async with asyncio.timeout(options.patience):
                        status, said = await self.ask("POST", self.path, f"multipart/form-data; boundary={edge}", body)
                    if status != 200:                          # also "it is over there now": sound does not go where a stranger points
                        why = said and said.get("error", said.get("message"))
                        why = why.get("message") if isinstance(why, dict) else why
                        raise Wrong(f"it refuses, with {status}" + (f": {why[:300]}" if isinstance(why, str) else ""))
                    text = said and said.get("text")
                    if not isinstance(text, str):
                        raise Wrong("there is no text in its answer")
                except TimeoutError:
                    raise Refused("504 Gateway Timeout", f"{self.name} has not answered in {options.patience:g} seconds") from None
                except (Wrong, asyncio.IncompleteReadError, asyncio.LimitOverrunError, OSError) as e:
                    raise Refused("502 Bad Gateway", f"{self.name}: {reason(e)}") from None
                self.phrases, self.last = self.phrases + 1, round((time.monotonic() - begin) * 1000)
                text = " ".join(text[:10000].split())          # some write each sentence on a line of its own
                return text.encode("utf-8", "replace").decode(), self.last                         # half of a surrogate pair is no text
        finally:
            self.waiting -= 1

    async def health(self):
        """What the engine says about itself, if it knows /health, and what we know"""
        about = {"phrases": self.phrases, "last_ms": self.last}
        if self.tls:
            return {**about, "note": "a service outside: not asked"}
        try:
            async with asyncio.timeout(2):
                status, said = await self.ask("GET", "/health")
            return {"ok": True, **{k: v for k, v in (said or {}).items() if status == 200 and isinstance(v, (str, int, float))}, **about}
        except (Wrong, asyncio.IncompleteReadError, asyncio.LimitOverrunError, OSError) as e:      # TimeoutError is an OSError
            return {"ok": False, "why": reason(e), **about}


# ---- what comes in

def ours(address):
    """Is this address in a network of our own? Private ones are, also those of a tailnet"""
    address = ipaddress.ip_address(address.split("%")[0])
    return not (getattr(address, "ipv4_mapped", None) or address).is_global


def people():
    """The page at /"""
    rows = "\n".join(f"  {e.name:10} {e.phrases} phrases" + (f", the last one in {e.last} ms" if e.phrases else "")
                     for e in engines.values())
    return ("This computer writes down what is said. The Raspberry Pi with the orb sends it phrases, a speech model finds the words, "
            f"and the text goes\nback. Neither sound nor text is stored.\n\nIts engines:\n{rows}\n\n"
            "Try it with a WAV of 16000 samples a second, 16 bits, one channel:\n"
            f"  curl -F model={next(iter(engines))} -F file=@hello.wav http://THIS-ADDRESS{PATH}\n\nHow the engines are: /health\n")


async def answer(reader, writer):
    """One request -> status, type, body"""
    try:
        async with asyncio.timeout(10):
            first, headers = await head(reader)
        if not (line := re.fullmatch(r"([A-Z]{1,10}) (/[!-~]*) HTTP/1\.[01]", first)):
            raise Wrong("that is no HTTP")
        method, path = line[1], line[2].split("?")[0]
        if method == "GET" and path == "/":
            return "200 OK", "text/plain; charset=utf-8", people().encode()
        if method == "GET" and path == "/health":
            about = dict(zip(engines, await asyncio.gather(*(e.health() for e in engines.values()))))
            return "200 OK", "application/json", json.dumps(
                {"ok": all(a.get("ok", True) for a in about.values()), "engines": about}, ensure_ascii=False).encode()
        if path not in ("/", "/health", PATH):
            raise Refused("404 Not Found", f"there is only {PATH}, /health and /")
        if method != ("POST" if path == PATH else "GET"):
            raise Refused("405 Method Not Allowed", f"{method} does not work with {path}")
        if "origin" in headers:                                # only browsers send that. Any page in the world could let them do it
            raise Refused("403 Forbidden", "not for web pages")
        size, most = headers.get("content-length", ""), int(options.longest * sound.RATE) * 2 + 8192     # a phrase, and the form around it
        if "transfer-encoding" in headers or not size:
            raise Refused("411 Length Required", "say in Content-Length how many bytes will come")
        if not re.fullmatch(r"[0-9]{1,18}", size):
            raise Wrong("Content-Length is no number")
        if int(size) > most:
            raise Refused("413 Content Too Large", f"at most {options.longest:g} seconds at a time, that is {most} bytes, not {int(size)}")
        if headers.get("expect", "").lower() == "100-continue":
            writer.write(b"HTTP/1.1 100 Continue\r\n\r\n")     # else curl waits a second before it sends more than 1 MB
        async with asyncio.timeout(options.patience):
            fields = sound.form(headers.get("content-type", ""), await reader.readexactly(int(size)))
        name = fields.get("model", b"").decode("utf-8", "replace") or next(iter(engines))
        if "file" not in fields:
            raise Wrong("there is no file in the form")
        if (wanted := fields.get("response_format", b"json").decode("utf-8", "replace")) != "json":
            raise Wrong(f"the answer is always json, not {wanted[:40]}")
        samples = sound.samples(fields["file"])
        if len(samples) > options.longest * sound.RATE * 2:
            raise Refused("413 Content Too Large",
                          f"at most {options.longest:g} seconds at a time, not {len(samples) / 2 / sound.RATE:.1f}")
        if name not in engines:
            raise Refused("404 Not Found", f"there is no engine {name[:40]!r} here, only {', '.join(engines)}")
        begin = time.monotonic()
        work, gone = asyncio.ensure_future(engines[name].hear(samples)), asyncio.ensure_future(reader.read(1))
        try:
            await asyncio.wait((work, gone), return_when=asyncio.FIRST_COMPLETED)
            if not work.done() and not gone.result():          # the Pi has given up and wants something else. Half a hang-up counts, too
                log(f"{name}: {len(samples) / 2 / sound.RATE:.1f} s of sound, but whoever sent it did not wait for the text")
                return None
            text, ms = await work
        finally:
            work.cancel(), gone.cancel()
            await asyncio.gather(work, gone, return_exceptions=True)                               # until both are really over
        waited = round((time.monotonic() - begin) * 1000) - ms
        log(f"{name}: {len(samples) / 2 / sound.RATE:.1f} s of sound, {len(text)} characters in {ms} ms"
            + (f", after {waited} ms in the queue" if waited > 20 else ""))
        return "200 OK", "application/json; charset=utf-8", json.dumps(
            {"text": text, "engine": name, "ms": ms}, ensure_ascii=False).encode()
    except TimeoutError:
        status, why = "408 Request Timeout", "the request came too slowly"
    except asyncio.LimitOverrunError:
        status, why = "431 Request Header Fields Too Large", "that is no request for this server"
    except Wrong as e:
        status, why = "400 Bad Request", str(e)
    except Refused as e:
        status, why = e.status, e.why
    log(f"refused with {status[:3]}: {why}")
    return status, "application/json; charset=utf-8", json.dumps({"error": {"message": why}}, ensure_ascii=False).encode()


async def serve(reader, writer):
    global connections
    peer = writer.get_extra_info("peername")
    if connections >= CONNECTIONS or (isinstance(peer, tuple) and not ours(peer[0])):              # a unix socket has no address
        log("hung up: " + ("too many connections" if connections >= CONNECTIONS else "somebody from outside of our network"))
        return writer.transport.abort()
    connections += 1
    try:
        if said := await answer(reader, writer):
            status, kind, body = said
            writer.write(f"HTTP/1.1 {status}\r\nContent-Type: {kind}\r\nContent-Length: {len(body)}\r\nConnection: close\r\n"
                         "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n\r\n".encode() + body)
            writer.write_eof()                                 # and then listen until the other end has hung up, too: what still comes from
            async with asyncio.timeout(3):                     # there would make the network throw our answer away, if nobody took it
                while await reader.read(HEAD):
                    pass
    except (OSError, asyncio.IncompleteReadError):             # also a TimeoutError
        pass                                                   # it has gone
    finally:
        connections -= 1
        writer.transport.abort()


# ---- the start

def lan():
    """This computer's address in the network at home: the one with which it would go out. Nothing is sent to find it"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(("192.0.2.1", 9))
        except OSError:
            raise SystemExit("this computer is in no network") from None
        return s.getsockname()[0]


async def main():
    servers = []
    for i, place in enumerate(options.listen or ["127.0.0.1:6414"]):
        if place.startswith("unix:"):
            servers.append(await asyncio.start_unix_server(serve, place[5:], limit=HEAD))
            os.chmod(place[5:], 0o600)
        else:
            host, _, port = place.rpartition(":")
            if not port.isdigit() or host in ("", "0.0.0.0", "[::]"):
                raise SystemExit(f"--listen {place}: it needs ADDRESS:PORT or unix:/a/file, and not all addresses at once. "
                                 "--lan finds the right one")
            servers.append(await asyncio.start_server(serve, host.strip("[]"), int(port), limit=HEAD))
            if not int(port):                                  # the system has chosen one: that is the one to print
                options.listen[i] = f"{host}:{servers[-1].sockets[0].getsockname()[1]}"
    for name, about in zip(engines, await asyncio.gather(*(e.health() for e in engines.values()))):
        how = about.get("why") if about.get("ok") is False else (
            " on ".join(str(about[k]) for k in ("model", "on") if k in about) or about.get("note", "ready"))
        print(f"{name}: {how}" + ("  (it is asked again with each phrase)" if about.get("ok") is False else ""), flush=True)
    reachable = [place for place in options.listen or () if not place.startswith(("unix:", "127.", "[::1]", "localhost"))]
    for place in reachable:
        print("\nFor flow.txt on the Pi's card:", *(f"  send_to = {name} http://{place}{PATH}" for name in engines), sep="\n", flush=True)
    if not reachable:
        print("Only this computer can reach the server. For a Pi in your network at home: --lan", flush=True)
    place = (options.listen or ["127.0.0.1:6414"])[0]
    place = f"--unix-socket {place[5:]} http://localhost" if place.startswith("unix:") else f"http://{place}"
    print(f"\nReady. Ctrl-C ends it. A test: curl -F model={next(iter(engines))} -F file=@hello.wav {place}{PATH}", flush=True)
    await asyncio.gather(*(server.serve_forever() for server in servers))


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    options.add_argument("engine", nargs="+", metavar="NAME=ADDRESS")
    options.add_argument("--listen", action="append", metavar="PLACE",
                         help="ADDRESS:PORT or unix:/a/file; may be there several times. If not: 127.0.0.1:6414")
    options.add_argument("--lan", action="store_true", help="listen in the network at home, too, port 6414, so that a Pi can reach it")
    options.add_argument("--longest", type=float, default=30, metavar="SECONDS", help="longer phrases are refused (30)")
    options.add_argument("--patience", type=float, default=30, metavar="SECONDS",
                         help="how long an engine may take, and a request to come in (30)")
    options.add_argument("--outside", action="store_true", help="allow engines outside of your network. YOUR SOUND LEAVES THE HOUSE THEN")
    options = options.parse_args()
    if options.lan:
        options.listen = [*(options.listen or ["127.0.0.1:6414"]), f"{lan()}:6414"]
    engines, connections = {e.name: e for e in map(Engine, options.engine)}, 0
    if len(engines) < len(options.engine):
        sys.exit("two engines have the same name")
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
    except OSError as e:
        sys.exit(f"it cannot listen there: {e.strerror or e}")
