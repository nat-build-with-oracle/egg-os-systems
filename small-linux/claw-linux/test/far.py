#!/usr/bin/env python3
"""The far side of "direct", for ./prove: a false model behind TLS, as Z.ai would stand there, and the time by NTP. One of a kind, for one emulated Pi.

  far.py ADDRESS CERTIFICATES KEY-FILE MODE-FILE ASKED      port 443 and UDP 123. CERTIFICATES: NAME.pem with its key inside. ASKED: as with tools/model.py

MODE-FILE has one word, looked at anew for each connection:
  good            the certificate is right, an answer in pieces (chunked)
  another-name  another-authority  old       certificates that are not right
  long WORDS   think WORDS                    a long answer; or so many words of thinking before a short one
  401   many   used-up SECONDS   503         refusals. used-up: the words of Z.ai, with the hour in UTC+8, SECONDS from now"""
import datetime, http.server, importlib.util, json, pathlib, socket, socketserver, ssl, struct, sys, threading, time

address, certificates, key, mode, asked = sys.argv[1:]
sys.dont_write_bytecode = True
sys.argv = ["model.py", f"{address}:443", pathlib.Path(key).read_text().strip(), asked]
s = importlib.util.spec_from_file_location("model", pathlib.Path(__file__).parent.parent / "tools/model.py"); model = importlib.util.module_from_spec(s); s.loader.exec_module(model)


def now(): return (pathlib.Path(mode).read_text().split() or ["good"])


class Pieces:                                                  # each write becomes a chunk
    def __init__(self, to): self.to = to
    def write(self, b): self.to.write(b"%x\r\n%s\r\n" % (len(b), b)) if b else None
    def flush(self): self.to.flush()


class Far(model.Model):
    def send_header(self, name, value): self.sized = getattr(self, "sized", False) or name == "Content-Length"; super().send_header(name, value)
    def end_headers(self):
        if self.sized: return super().end_headers()
        super().send_header("Transfer-Encoding", "chunked"); super().end_headers(); self.wfile = Pieces(self.wfile)

    def do_POST(self):
        what, self.sized = now(), False
        no = {"401": (401, "1000", "Authentication Failed"), "many": (429, "1302", "High concurrency usage of this API"), "503": (503, "1234", "Network error")}.get(what[0])
        if what[0] == "used-up": no = (429, "1308", "Usage limit reached for 5 hour. Your limit will reset at " + (datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(hours=8, seconds=float(what[1]))).strftime("%Y-%m-%d %H:%M:%S"))
        if no: self.note(self.rfile.read(int(self.headers["Content-Length"]))); return self.answer(no[0], "application/json", json.dumps({"error": {"code": no[1], "message": no[2]}}).encode())
        if self.path != "/api/coding/paas/v4/chat/completions": return self.answer(404, "application/json", b"{}")
        if what[0] in ("long", "think"): self.much(what[0], int(what[1]))
        else: super().do_POST()
        if isinstance(self.wfile, Pieces): self.wfile.to.write(b"0\r\n\r\n"); self.wfile = self.wfile.to


    def much(self, what, words):                               # GLM sends its thinking as reasoning_content, a word or two at a time
        body = self.rfile.read(int(self.headers["Content-Length"])); self.note(body); self.close_connection = True
        self.send_response(200); self.send_header("Content-Type", "text/event-stream"); self.send_header("Connection", "close"); self.end_headers()
        def send(delta, why=None): self.wfile.write(b"data: " + json.dumps({"id": "x", "object": "chat.completion.chunk", "created": int(time.time()), "model": json.loads(body).get("model"), "choices": [{"index": 0, "delta": delta, "finish_reason": why}]}, ensure_ascii=False).encode() + b"\n\n"); self.wfile.flush()
        send({"role": "assistant", "content": ""})
        for i in range(words): send({"content" if what == "long" else "reasoning_content": f"คำที่ {i} " + ("\n" if i % 20 == 19 else "")}); time.sleep(.01)
        send({"content": "จบแล้วครับ"}); send({}, "stop"); self.wfile.write(b"data: [DONE]\n\n"); print("all of it sent:", what, words, flush=True)


class Server(http.server.ThreadingHTTPServer):
    def finish_request(self, request, client):                 # the handshake in the thread of the visitor
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(pathlib.Path(certificates, (now()[0] if now()[0] in ("another-name", "another-authority", "old") else "good") + ".pem"))
        try: request = c.wrap_socket(request, server_side=True)
        except (ssl.SSLError, OSError) as e: return print("handshake:", e, flush=True)
        print("handshake: good,", request.version(), flush=True); super().finish_request(request, client)


def clock():
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind((address, 123))
    while True:
        q, who = u.recvfrom(100); t = struct.pack(">II", int(time.time()) + 2208988800, 0)
        u.sendto(bytes([0x24, 2, 0, 0]) + bytes(12) + t + q[40:48] + t + t, who); print("time", flush=True)


threading.Thread(target=clock, daemon=True).start(); Server((address, 443), Far).serve_forever()
