#!/usr/bin/env python3
"""The way of the Pi's thClaws to its model: from the home network to the door that has the key. Runs on black.

  pass-on.py --door COMMAND --token FILE --only ADDRESS --listen ADDRESS:PORT

  --door     gets the JSON of one question on its input, and writes a line "200 text/event-stream" and then the answer as it arrives:
             "ssh -T -o BatchMode=yes HOST .local/bin/claw-glm --once" (../../bare-metal/claw-pi/tools/claw-glm.py). The key is over there, never here
  --token    a file with the token of the Pi, for its owner only (0600). A question without it goes nowhere
  --only     the address of the Pi. Anybody else is hung up on, without an answer
  --listen   where the Pi asks. On the Pi: ZAI_BASE_URL=http://BLACK:PORT/api/coding/paas/v4, and the token as its key

Only POST .../chat/completions goes on, at most 1 MB, 4 at a time, --hour of them in an hour (120), each at most --limit seconds.
Is the hour used up, the answer to a GET says so ("X-Enough-Until: 14:05", Thai time): the Pi looks there and writes it on its monitor.
It writes down times, sizes and results, never a word of what was said, nor a token."""
import argparse, collections, hmac, http.server, pathlib, re, shlex, stat, subprocess, sys, threading, time

LARGEST, AT_ONCE, PATH = 1 << 20, 4, "/api/coding/paas/v4/chat/completions"


def log(text): print(time.strftime("%H:%M:%S"), text, flush=True)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def verify_request(self, request, address): return address[0] in self.only

    def handle_error(self, request, address): log("a connection broke")


class Asked(http.server.BaseHTTPRequestHandler):
    protocol_version, timeout = "HTTP/1.1", 30

    def log_message(self, *_): pass

    def enough(self):                                          # "14:05" in Thailand, if there are no more questions before that
        s = self.server
        with s.lock:
            now = time.monotonic()
            while s.hour and now - s.hour[0] > 3600: s.hour.popleft()
            return time.strftime("%H:%M", time.gmtime(time.time() + 3600 - (now - s.hour[0]) + 60 + 7 * 3600)) if s.hour and len(s.hour) >= s.most else ""      # the next whole minute

    def refuse(self, code, why):
        log(f"refused with {code}: {why}")
        body = b'{"error":{"message":"%s"}}' % why.encode()
        self.close_connection = True
        self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(body))); self.send_header("Connection", "close")
        if until := self.enough(): self.send_header("X-Enough-Until", until)
        self.end_headers(); self.wfile.write(body)

    def do_GET(self): self.refuse(405, "only POST")

    def do_POST(self):
        s, begin = self.server, time.monotonic()
        given = self.headers.get("Authorization", "").removeprefix("Bearer ").strip()
        if not hmac.compare_digest(given.encode(), s.token): return self.refuse(401, "not the token of this Pi")
        if self.path != PATH: return self.refuse(404, "only " + PATH)
        size = self.headers.get("Content-Length", "")
        if not size.isascii() or not size.isdigit() or self.headers.get("Transfer-Encoding"): return self.refuse(411, "how long is it")
        if int(size) > LARGEST: return self.refuse(413, "too long")
        with s.lock:
            now = time.monotonic()
            while s.hour and now - s.hour[0] > 3600: s.hour.popleft()
            if len(s.hour) >= s.most: late = "enough for this hour"
            elif s.running >= AT_ONCE: late = "too many at once"
            else: late = None; s.hour.append(now); s.running += 1
        if late: return self.refuse(429, late)
        try: self.on(int(size), begin)
        finally:
            with s.lock: s.running -= 1

    def on(self, size, begin):
        s, body = self.server, self.rfile.read(size)
        if len(body) != size: self.close_connection = True; return log("the question broke off")
        door = subprocess.Popen(s.door, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
        late = threading.Timer(s.limit, door.kill); late.start(); sent = 0
        try:
            threading.Thread(target=self.give, args=(door.stdin, body), daemon=True).start()
            head = b""
            while not head.endswith(b"\n") and len(head) < 200 and (c := door.stdout.read(1)): head += c
            said = re.fullmatch(rb"([2-5][0-9][0-9]) ([a-z]+/[a-z0-9.+-]+(?:; ?charset=[A-Za-z0-9-]+)?)\r?\n", head)
            if not said: return self.refuse(502, "the door does not answer")
            self.close_connection = True                             # the end of the answer is the end of the connection
            self.send_response(int(said[1])); self.send_header("Content-Type", said[2].decode()); self.send_header("Connection", "close"); self.end_headers()
            while piece := door.stdout.read(65536): self.wfile.write(piece); sent += len(piece)
            log(f"{int(said[1])}: {size} bytes there, {sent} back, {time.monotonic() - begin:.1f} s{'' if door.wait() == 0 else ', and the door ended with an error'}")
        except OSError: log(f"broke off after {sent} bytes")
        finally: late.cancel(); door.kill(); door.stdout.close(); door.wait()

    @staticmethod
    def give(pipe, body):
        try: view = memoryview(body);              [view := view[pipe.write(view):] for _ in iter(lambda: len(view), 0)]
        except OSError: pass
        finally: pipe.close()


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--door", required=True, type=shlex.split); a.add_argument("--token", required=True, type=pathlib.Path); a.add_argument("--only", required=True, action="append")
    a.add_argument("--listen", required=True); a.add_argument("--hour", type=int, default=120); a.add_argument("--limit", type=float, default=90)
    o = a.parse_args()
    if stat.S_IMODE(o.token.stat().st_mode) & 0o077: sys.exit("--token: others can read the file. chmod 600")
    token = o.token.read_text().strip().encode()
    if len(token) < 32: sys.exit("--token: shorter than 32 letters")
    host, _, port = o.listen.rpartition(":")
    s = Server((host, int(port)), Asked)
    s.door, s.token, s.only, s.most, s.limit, s.hour, s.running, s.lock = o.door, token, set(o.only), o.hour, o.limit, collections.deque(), 0, threading.Lock()
    log(f"ready, port {s.server_port}, at most {o.hour} questions in an hour")
    try: s.serve_forever()
    except KeyboardInterrupt: pass


if __name__ == "__main__": main()
