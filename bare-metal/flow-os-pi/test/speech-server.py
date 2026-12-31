#!/usr/bin/env python3
"""A server for tests. It takes phrases as tools/speech/server.py does, keeps them, and answers as the test wants: right, late, broken,
never.

  test/speech-server.py [PLACE ...]       ADDRESS:PORT or unix:/a/file. If there is none: 127.0.0.1:6417
  test/speech-server.py list              all the ways to answer

The path says how a phrase gets answered: POST /slow/3 after three seconds, POST /broken/json with half of the JSON. On the usual path,
/v1/audio/transcriptions, it goes by the plan. So a Pi that runs can get one after the other, and flow.txt stays as it is:
  curl -X PUT -d "right slow/3 never right" http://127.0.0.1:6417/plan        the last one stays

  GET /got          JSON: what came. For each phrase its model, its lengths and times, what was wrong with the request, when they hung up
  GET /got/0.wav    the sound of the first one
  DELETE /got       forget all of them, and the plan
  GET /list         JSON: {"slow/1": {"about": ..., "text": what a good client makes of the answer; null: an error}, ...}

It keeps the sound in memory, for a test: do not speak to it. Python's own library is enough."""
import array, asyncio, email, email.policy, io, json, os, random, re, socket, struct, sys, time, urllib.parse, wave

TEXT = "สวัสดีค่ะ น้ำแข็งก้อนนี้เย็นมาก -24 °C จริงๆ นะ"                      # signs above and below, two on one letter, and Latin letters
PATH = "/v1/audio/transcriptions"
START = time.monotonic()
got, plan, ways = [], [], {}                                   # what came; what comes next on PATH; name: (about, text, function, early?)


def way(name, about, text=None, early=False):
    """The function below answers in this way. text: what a good client makes of it. early: it gets the request before its body"""
    def keep(f):
        ways[name] = about, text, f, early
        return f
    return keep


def answer(body, status="200 OK", kind="application/json", length=None, more=""):
    body = body.encode() if isinstance(body, str) else body
    return (f"HTTP/1.1 {status}\r\nContent-Type: {kind}\r\n"
            f"Content-Length: {len(body) if length is None else length}\r\n{more}\r\n").encode() + body


def said(text):
    return json.dumps({"text": text}, ensure_ascii=False)


# ---- the ways to answer. c: the connection, x: what stands behind the name in the path

@way("right", "the text, at once", TEXT)
async def right(c, x):
    await c.send(answer(said(TEXT)))


@way("say/hello%20Pi", "these words", "hello Pi")
async def say(c, x):
    await c.send(answer(said(urllib.parse.unquote(x))))


@way("slow/1", "the text, after so many seconds", TEXT)
async def slow(c, x):
    await asyncio.sleep(float(x or 1))
    await right(c, x)


@way("lazy/200", "takes only so many KB a second, then the text", TEXT, early=True)
async def lazy(c, x):
    c.narrow()
    while c.left:
        await c.take(4096)
        await asyncio.sleep(4 / float(x or 200))
    await right(c, x)


@way("drip/2", "one byte at a time, with so many milliseconds between them", TEXT)
async def drip(c, x):
    for b in answer(said(TEXT)):
        await c.send(bytes([b]))
        await asyncio.sleep(float(x or 2) / 1000)


@way("pieces", "chunked, in pieces of 1 to 7 bytes: letters are cut in half", TEXT)
async def pieces(c, x):
    body, dice = said(TEXT).encode(), random.Random(7)
    await c.send(b"HTTP/1.1 200 OK\r\nTRANSFER-ENCODING: Chunked\r\nContent-Type: application/json\r\n\r\n")
    while body:
        n = dice.randint(1, 7)
        await c.send(b"%x;why=not\r\n%b\r\n" % (len(body[:n]), body[:n]))
        body = body[n:]
    await c.send(b"0\r\nX-After: all\r\n\r\n")


@way("open", "no length: the answer ends when the server hangs up", TEXT)
async def no_length(c, x):
    await c.send(b"HTTP/1.0 200 OK\r\n\r\n" + said(TEXT).encode())
    await c.hang_up()


@way("stay", "the right text, but the server never hangs up", TEXT)
async def stay(c, x):
    await right(c, x)
    await c.gone()


@way("wait", '"100 Continue" twice before the text', TEXT)
async def wait(c, x):
    await c.send(b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 102 Processing\r\nX: 1\r\n\r\n")
    await right(c, x)


@way("more", "other things around the text: what servers add if they are asked for more", TEXT)
async def more(c, x):
    await c.send(answer(json.dumps({
        "task": "transcribe", "language": "thai", "duration": 1.5, "words": [{"text": "wrong", "start": 0.0}], "x": {"text": "wrong"},
        "text": TEXT, "segments": [{"id": 0, "text": "wrong", "tokens": [50364, -1, 2e9], "ok": True, "none": None}]}, indent=2)))


@way("escapes", "the text as \\u escapes, also a pair of two halves", "ก้อน 😀 \"/\\")
async def escapes(c, x):
    await c.send(answer(r'{"text": "\u0e01\u0e49\u0e2d\u0e19 \ud83d\ude00 \"\/\\"}'))


@way("lines", "a text of several lines, as whisper.cpp writes it", TEXT)
async def lines(c, x):
    await c.send(answer(said(" " + TEXT.replace(" ", "\n ") + "\n")))


@way("empty", "a text with nothing in it: nobody has said anything", "")
async def empty(c, x):
    await c.send(answer(said("")))


@way("never", "takes the phrase, and then nothing comes")
async def never(c, x):
    await c.gone()


@way("deaf", "takes nothing: whoever sends gets stuck", early=True)
async def deaf(c, x):
    c.narrow()
    await asyncio.sleep(3600)


@way("full", "refuses before it has taken the sound, and listens on", early=True)
async def full(c, x):
    await c.send(answer('{"error": {"message": "too much at once"}}', "413 Content Too Large"))
    await c.hang_up()


@way("status/500", "this status, and the reason in the form that OpenAI made common")
async def status(c, x):
    await c.send(answer(json.dumps(
        {"error": {"message": f"the model is ill ({x or 500})", "type": "server_error", "param": None}}), f"{x or 500} Ill"))


@way("liar/500", "this status, but with a text")
async def liar(c, x):
    await c.send(answer(said("nobody has said this"), f"{x or 500} Ill"))


@way("page/502", "this status, with a page for people")
async def page(c, x):
    await c.send(answer(f"<html><head><title>{x or 502} Bad Gateway</title></head><body>nginx</body></html>\n",
                        f"{x or 502} Bad Gateway", "text/html"))


@way("move", "the text is somewhere else. Nobody should send sound to where a stranger points")
async def move(c, x):
    await c.send(answer("", "307 Temporary Redirect", more=f"Location: {PATH}\r\n"))


@way("huge", "a text that never ends")
async def huge(c, x):
    await c.send(b'HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{"text": "')
    while True:
        await c.send("มาก ".encode() * 5000)


@way("hangup/start", "hangs up: at the start, half (of the sound), sent (after it), head or text (in the middle of its answer)", early=True)
async def hangup(c, x, end="hang_up"):
    if x == "half":
        await c.take(c.left // 2)
    elif x in ("sent", "head", "text"):
        await c.take(c.left)
        whole = answer(said(TEXT))
        await c.send({"sent": b"", "head": whole[:30], "text": whole[:-20]}[x])
    await getattr(c, end)()


@way("reset/half", "the same, but as if somebody had pulled the plug: start, half, sent, head, text", early=True)
async def reset(c, x):
    await hangup(c, x, "drop")


BROKEN = {
    "json": answer(said(TEXT)[:-9]),                           # ends in the middle, and says so
    "short": answer(said(TEXT)[:-9], length=len(said(TEXT).encode())),                             # the same, but it says something else
    "length": answer(said(TEXT), length="12abc"),
    "lengths": answer(said(TEXT), more="Content-Length: 7\r\n"),
    "chunk": b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nxyz\r\n" + said(TEXT).encode() + b"\r\n0\r\n\r\n",
    "chunks": b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\n" + said(TEXT).encode() + b"\r\n0\r\n\r\n",
    "http": b"220 mail.lab ESMTP\r\n\r\n",
    "noise": random.Random(1).randbytes(5000),
    "zeros": bytes(5000),
    "header": b"HTTP/1.1 200 OK\r\nX: " + b"x" * 2000000 + b"\r\n\r\n",
    "nothing": answer(""),
    "null": answer('{"text": null}'),
    "number": answer('{"text": 42}'),
    "list": answer('["text", "hello"]'),
    "other": answer('{"segments": [{"text": "hello"}], "result": {"text": "hello"}}'),
    "deep": answer("[" * 100000),
}


@way("broken/json", "an answer that is wrong: " + ", ".join(BROKEN))
async def broken(c, x):
    await c.send(BROKEN[x or "json"])
    await c.hang_up()


def everything():
    """Each way with each word that belongs to it: {path: (about, text)}"""
    for name, (about, text, *_) in ways.items():
        first, _, _ = name.partition("/")
        for x in {"hangup": ("start", "half", "sent", "head", "text"), "reset": ("start", "half", "sent", "head", "text"),
                  "broken": BROKEN}.get(first, ()):
            yield f"{first}/{x}", about, text
        if first not in ("hangup", "reset", "broken"):
            yield name, about, text


# ---- what came

class Connection:
    def __init__(self, reader, writer):
        self.reader, self.writer, self.left, self.body = reader, writer, 0, b""

    async def take(self, n):
        """The next bytes of the body"""
        data = await self.reader.readexactly(min(n, self.left))
        self.left -= len(data)
        self.body += data

    async def send(self, data):
        self.writer.write(data)
        await self.writer.drain()

    async def gone(self):
        """Until the other end has hung up"""
        while await self.reader.read(1 << 16):
            pass

    async def hang_up(self):
        """Say that no more comes, and still listen: a clean end"""
        self.writer.write_eof()
        await self.gone()

    async def drop(self):
        """The other end gets an error"""
        if self.writer.get_extra_info("sockname") and not isinstance(self.writer.get_extra_info("sockname"), str):
            self.writer.get_extra_info("socket").setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        self.writer.transport.abort()

    def narrow(self):
        """Little room for what comes, so that slowness here is felt at the other end"""
        self.writer.get_extra_info("socket").setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)


def look(entry, headers, body):
    """What is in a request, and everything that is wrong with it. Not with the code of tools/speech: two that are wrong could agree"""
    wrong = []
    fields = {}
    form = email.message_from_bytes(
        b"Content-Type: " + headers.get("content-type", "").encode("latin-1") + b"\r\n\r\n" + body, policy=email.policy.HTTP)
    if form.get_content_type() != "multipart/form-data" or not form.is_multipart():
        wrong.append("no multipart/form-data")
    else:
        for part in form.iter_parts():
            fields[part.get_param("name", header="content-disposition")] = part.get_payload(decode=True) or b""
        if not body.endswith(f"--{form.get_boundary()}--\r\n".encode()):
            wrong.append("the form has no end")
    wrong += [f"no {name}" for name in ("host", "content-length") if name not in headers]
    entry["fields"] = {name: value.decode("utf-8", "replace")[:200] for name, value in fields.items() if name != "file"}
    entry["model"] = entry["fields"].get("model")
    sound = fields.get("file")
    if sound is None:
        return wrong + ["no file"]
    try:
        with wave.open(io.BytesIO(sound)) as w:
            samples = array.array("h", w.readframes(w.getnframes()) if w.getsampwidth() == 2 else b"")
            entry["sound"] = {"rate": w.getframerate(), "channels": w.getnchannels(), "bits": w.getsampwidth() * 8, "samples": len(samples),
                              "seconds": round(w.getnframes() / w.getframerate(), 3), "loudest": max(map(abs, samples), default=0)}
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (16000, 1, 2):
                wrong.append("the sound is not 16000 Hz, 16 bits, one channel")
        if struct.unpack_from("<I", sound, 4)[0] != len(sound) - 8 or len(samples) * 2 + 44 > len(sound):
            wrong.append("the WAV file is not as long as it says")
    except (wave.Error, EOFError, struct.error, ValueError) as e:
        wrong.append(f"no WAV file: {e}")
    entry["wav"] = sound
    return wrong


async def phrase(c, path, headers):
    begin = time.monotonic()
    ms = lambda: round((time.monotonic() - begin) * 1000, 1)
    does = urllib.parse.urlsplit(path).path.strip("/")         # behind a "?" may be a key
    if does == PATH.strip("/"):
        does = (plan.pop(0) if len(plan) > 1 else plan[0]) if plan else "right"
    name, _, x = does.partition("/")
    _, _, act, early = next((w for n, w in ways.items() if n.partition("/")[0] == name), (0, 0, None, 0))
    if not act or (name in ("hangup", "reset", "broken") and x and not any(does == n for n, *_ in everything())):
        return await c.send(answer(f'{{"error": {{"message": "there is no way {name}, see /list"}}}}', "404 Not Found"))
    entry = {"n": len(got), "at_ms": round((begin - START) * 1000, 1), "path": path, "does": does, "headers": headers,
             "bytes": 0, "whole": False}
    got.append(entry)
    size = headers.get("content-length", "")
    c.left = int(size) if re.fullmatch(r"\d{1,8}", size) else 0
    try:
        if headers.get("expect", "").lower() == "100-continue" and not early:
            await c.send(b"HTTP/1.1 100 Continue\r\n\r\n")
        if not early:
            await c.take(c.left)
            entry["came_in_ms"] = ms()
            entry["wrong"] = look(entry, headers, c.body)
        await act(c, x)
        entry["answered_ms"] = ms()
        async with asyncio.timeout(5):                         # it should hang up now
            await c.gone()
        entry["hung_up_ms"] = ms()
    except TimeoutError:
        entry["hung_up_ms"] = None                             # it did not
    except (OSError, asyncio.IncompleteReadError):
        entry["hung_up_ms"] = ms()
    finally:
        entry["bytes"], entry["whole"] = len(c.body), not c.left
        if "wrong" not in entry and entry["whole"]:
            entry["wrong"] = look(entry, headers, c.body)


# ---- the server

async def serve(reader, writer):
    c = Connection(reader, writer)
    try:
        first, *lines = (await reader.readuntil(b"\r\n\r\n")).decode("latin-1").split("\r\n")[:-2]
        method, path, _ = first.split(" ")
        headers = {name.lower(): value.strip() for name, _, value in (line.partition(":") for line in lines)}
        if method == "POST":
            await phrase(c, path, headers)
        elif method == "PUT" and path == "/plan":
            c.left = int(headers["content-length"])
            await c.take(c.left)
            plan[:] = c.body.decode().split()
            await c.send(answer(json.dumps(plan)))
        elif method == "DELETE" and path == "/got":
            got.clear(), plan.clear()
            await c.send(answer("{}"))
        elif path == "/got":
            await c.send(answer(json.dumps([{k: v for k, v in e.items() if k != "wav"} for e in got], ensure_ascii=False)))
        elif (m := re.fullmatch(r"/got/(-?\d+)\.wav", path)) and -len(got) <= int(m[1]) < len(got) and "wav" in got[int(m[1])]:
            await c.send(answer(got[int(m[1])]["wav"], kind="audio/wav"))
        elif path == "/list":
            await c.send(answer(json.dumps(
                {name: {"about": about, "text": text} for name, about, text in everything()}, ensure_ascii=False)))
        elif path == "/health":
            await c.send(answer('{"ok": true, "model": "none, only for tests"}'))
        elif path == "/":
            await c.send(answer(__doc__, kind="text/plain; charset=utf-8"))
        else:
            await c.send(answer("there is only /, /list, /plan, /got and /got/N.wav\n", "404 Not Found", "text/plain"))
    except (OSError, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
        pass
    except (ValueError, KeyError) as e:
        print(f"a request that makes no sense: {e!r}", file=sys.stderr, flush=True)
    finally:
        writer.close()


async def main(places):
    for place in places:
        if place.startswith("unix:"):
            await asyncio.start_unix_server(serve, place[5:])
            os.chmod(place[5:], 0o600)
        else:
            host, _, port = place.rpartition(":")
            await asyncio.start_server(serve, host, int(port))
        print(f"listens at {place}", flush=True)
    await asyncio.Event().wait()


if __name__ == "__main__":
    if sys.argv[1:] == ["list"]:
        for name, (about, text, *_) in ways.items():
            print(f"{name:17} {'text ' if text is not None else 'error'}  {about}")
    elif any(a.startswith("-") for a in sys.argv[1:]):
        print(__doc__)
    else:
        try:
            asyncio.run(main(sys.argv[1:] or ["127.0.0.1:6417"]))
        except KeyboardInterrupt:
            pass
