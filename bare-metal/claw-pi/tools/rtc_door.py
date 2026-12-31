#!/usr/bin/env python3
"""The door for whoever wants to look at the Pi from a browser: the page, and the one question and answer that go before everything else. After that the browser
and the Pi talk directly (../../rtc-pi), and nothing of the picture or the sound comes by here.

  rtc_door.py [--port 8906]        then: tailscale serve --bg --https=8906 http://127.0.0.1:8906

It runs beside bridge.py (--rtc SOCKET). The Pi opens nothing: it asks its bridge again and again whether somebody waits, and the bridge asks here, on a socket in
a folder that only this user can enter.
  GET /rtc?state=waits      {"text": ""} after 8 s, or as soon as somebody wants to look {"text": "offer ID NAME PASSWORD FINGERPRINT PICTURE SOUND"}
  GET /rtc?answer=ID,NAME,PASSWORD,FINGERPRINT,ADDRESS,PORT,PICTURE,SOUND    or ID,no

WHOEVER OPENS THE PAGE SEES THE MONITOR OF THE PI AND HEARS THE ROOM. So the page listens on 127.0.0.1 only, and "tailscale serve" lets in who is in the tailnet;
never "funnel". The monitor of the Pi says so as long as somebody looks, and muted there, nobody hears anything. One at a time: who comes later takes the place.
The log has times, never a name or a password."""
import argparse, asyncio, json, os, pathlib, re, secrets, signal, sys, time
sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve()
sys.path[:0] = [str(HERE.parents[2] / "flow-os-pi/tools/speech"), str(HERE.parent)]
import server
from server import Wrong, log

SOCKET = pathlib.Path(os.environ.get("XDG_RUNTIME_DIR") or pathlib.Path.home() / ".cache") / "claw-pi/rtc.sock"
PAGE = HERE.parents[2] / "rtc-pi/page"
KINDS = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8"}
HOLDS, WAITS, ALIVE = 8, 12, 25                                # s: a question of the Pi is held; a browser waits for the answer; the Pi has asked lately
# In an address "-" stands for "+" and "_" for "/", which names and passwords may have
to_address, from_address = str.maketrans("+/", "-_"), str.maketrans("-_", "+/")


class Ask:
    """The side of the bridge"""
    def __init__(self, socket): self.door = server.Engine(f"rtc=unix:{socket}")

    async def asked(self, first):
        """A question of the Pi that is for the door -> its text. None: it is not"""
        if not (line := re.fullmatch(r"GET (/rtc\?(?:state=[a-z]{1,10}|answer=[\w.,-]{4,400})) HTTP/1\.[01]", first, re.ASCII)):
            return None
        try:
            async with asyncio.timeout(HOLDS + 1.5):
                status, said = await self.door.ask("GET", line[1])
        except (TimeoutError, OSError, Wrong, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            await asyncio.sleep(2)                             # else the Pi would ask again at once
            return ""
        return (said or {}).get("text", "") if status == 200 else ""


class Door:
    def __init__(self): self.offer, self.came, self.answers, self.seen = None, asyncio.Event(), {}, -ALIVE

    async def pi(self, path):
        self.seen = time.monotonic()
        if path == "/rtc?state=waits":
            if not self.offer:
                self.came.clear()
                try: await asyncio.wait_for(self.came.wait(), HOLDS)
                except TimeoutError: pass
            offer, self.offer, self.seen = self.offer, None, time.monotonic()
            return f"offer {offer}" if offer else ""
        name, *rest = path.partition("answer=")[2].split(",")
        if (waits := self.answers.get(name)) and not waits.done(): waits.set_result(rest)
        return "ok"

    async def browser(self, offer):
        """What pi.js has taken out of the browser's offer -> what it needs for the answer"""
        words = [str(offer[k]) for k in ("name", "password", "fingerprint", "picture", "sound")]
        if not re.fullmatch(r"[\w+/-]{4,256} [\w+/-]{22,256} [0-9a-f]{64} -?\d{1,3} -?\d{1,3}", " ".join(words), re.ASCII): raise Wrong("that is no offer")
        end = time.monotonic() + 6                             # it may have started just now
        while time.monotonic() - self.seen > ALIVE:
            if time.monotonic() > end: return {"error": "Pi ยังไม่ได้ต่อกับ bridge หรือยังไม่ได้เปิด webrtc"}
            await asyncio.sleep(.1)
        name = secrets.token_hex(4); self.answers[name] = asyncio.get_running_loop().create_future()
        self.offer = " ".join([name, *(w.translate(to_address) for w in words[:2]), *words[2:]]); self.came.set()
        try: said = await asyncio.wait_for(self.answers[name], WAITS)
        except TimeoutError: return {"error": "Pi ไม่ตอบ"}
        finally: del self.answers[name]
        if len(said) != 7: return {"error": "Pi บอกว่าตอนนี้ดูไม่ได้"}
        name, password, finger, address, port, picture, sound = said
        log("somebody looks")
        return dict(name=name.translate(from_address), password=password.translate(from_address), fingerprint=":".join(re.findall("..", finger.upper())), address=address, port=int(port), picture=int(picture), sound=int(sound))

    async def serve(self, reader, writer):
        """For the page and for the bridge: which one it is says the socket that it came through"""
        inside, status, kind, body = writer.get_extra_info("sockname") in (None, "") or isinstance(writer.get_extra_info("sockname"), (str, bytes)), "200 OK", "application/json", b""
        try:
            async with asyncio.timeout(HOLDS + WAITS + 5):
                first, headers = await server.head(reader)
                if not (line := re.fullmatch(r"(GET|POST) (/[!-~]*) HTTP/1\.[01]", first)): raise Wrong("that is no HTTP")
                if inside: body = json.dumps({"text": await self.pi(line[2])}).encode()
                elif line[1] == "GET":
                    name = re.fullmatch(r"/([\w-]+\.\w+|)(\?.*)?", line[2], re.ASCII); f = PAGE / (name[1] or "index.html") if name else PAGE
                    if f.suffix not in KINDS or not f.is_file(): status, kind, body = "404 Not Found", "text/plain", b"there is no such page\n"
                    else: kind, body = KINDS[f.suffix], f.read_bytes()
                elif line[2] != "/rtc" or headers.get("origin", "").split("://")[-1] != headers.get("x-forwarded-host", headers.get("host")): status, kind, body = "403 Forbidden", "text/plain", b"only from the page itself\n"
                else: body = json.dumps(await self.browser(json.loads(await reader.readexactly(min(int(headers.get("content-length") or 0), 4096)))), ensure_ascii=False).encode()
        except (TimeoutError, OSError, Wrong, ValueError, KeyError, TypeError, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            status, kind, body = "400 Bad Request", "text/plain", b"that is no request for this door\n"
        try:
            writer.write(f"HTTP/1.1 {status}\r\nContent-Type: {kind}\r\nContent-Length: {len(body)}\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n".encode() + body)
            await writer.drain()
        except OSError: pass
        writer.close()

    async def main(self, socket, port):
        socket.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        if socket.is_socket():
            try: (await asyncio.open_unix_connection(socket))[1].close(); sys.exit(f"{socket}: another one listens there already")
            except OSError: socket.unlink()
        a = await asyncio.start_unix_server(self.serve, socket); os.chmod(socket, 0o600)
        b = await asyncio.start_server(self.serve, "127.0.0.1", port); port = b.sockets[0].getsockname()[1]
        log(f"Ready. {socket}, and the page on port {port} of this computer: tailscale serve --bg --https={port} http://127.0.0.1:{port}")
        try: await asyncio.Event().wait()
        finally: a.close(), b.close(), socket.unlink(missing_ok=True)


def main():
    o = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    o.add_argument("--port", type=int, default=8906); o.add_argument("--socket", type=pathlib.Path, default=SOCKET); o = o.parse_args()
    signal.signal(signal.SIGTERM, lambda *_: os.kill(os.getpid(), signal.SIGINT)); signal.signal(signal.SIGINT, signal.default_int_handler)

    async def run(): await Door().main(o.socket, o.port)       # its events belong to the loop that runs
    try: asyncio.run(run())
    except KeyboardInterrupt: pass


if __name__ == "__main__":
    main()
