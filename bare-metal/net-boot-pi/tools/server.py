#!/usr/bin/env python3
"""The computer's side: gives out what pack.py has made, and nothing else. Only for reading.

  server.py FOLDER [--listen ADDRESS] [--port 6480]

For tests: --fault cut | stall | damage | 500 | noise | slow     does this to the kernel (noise, slow: to everything; slow: 5 s for each answer)."""
import argparse, http.server, pathlib, re, socket, sys, time

a = argparse.ArgumentParser()
a.add_argument("folder", type=pathlib.Path); a.add_argument("--listen", default="0.0.0.0"); a.add_argument("--port", type=int, default=6480)
a.add_argument("--fault", choices=["cut", "stall", "damage", "500", "noise", "slow"])
a.add_argument("--patience", type=float, default=60, help="seconds without a byte, then it gives a connection up")
a = a.parse_args()


class Answer(http.server.BaseHTTPRequestHandler):
    timeout = a.patience

    def do_GET(self):
        m = re.fullmatch(r"/([A-Za-z0-9_-][A-Za-z0-9_.-]*)/(plan|kernel|tree|root)", self.path)
        file = a.folder / m[1] / m[2] if m else None
        if a.fault == "slow": time.sleep(5)
        if a.fault == "noise": return self.wfile.write(b"SSH-2.0-something else\r\n" * 200)
        if not file or not file.is_file(): return self.send_error(404)
        data, fault = file.read_bytes(), a.fault if m[2] == "kernel" and a.fault != "slow" else None
        if fault == "500": return self.send_error(500)
        if fault == "damage": data = data[:-100] + bytes([data[-100] ^ 1]) + data[-99:]
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        begin = time.monotonic()
        end = len(data) // 2 if fault in ("cut", "stall") else len(data)
        for at in range(0, end, 65536): self.wfile.write(data[at:min(at + 65536, end)])          # in pieces: "timeout" is for one write, and a large system may take longer
        self.wfile.flush()
        if fault == "stall": time.sleep(40)
        self.log_message("%s: %d bytes in %.1f s", self.path, len(data), time.monotonic() - begin)

    def log_message(self, form, *args): print(time.strftime("%H:%M:%S"), self.client_address[0], form % args, flush=True)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client):                   # the Pi gives up a connection that brings nothing, and takes a new one: one line for that, not twenty
        if not isinstance(sys.exc_info()[1], ConnectionError): return super().handle_error(request, client)
        print(time.strftime("%H:%M:%S"), client[0], f"hung up, port {client[1]}: {sys.exc_info()[1]}", flush=True)


print(f"systems: {', '.join(sorted(p.name for p in a.folder.iterdir() if (p / 'plan').is_file() and p.name[0] != '.'))}", flush=True)
Server((a.listen, a.port), Answer).serve_forever()
