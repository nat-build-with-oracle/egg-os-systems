#!/usr/bin/env python3
"""Orders that only claw-linux knows. The others (reboot, factory-reset) come from remote.py of net-boot-pi, and so does all that signs and sends.

  order.py ADDRESS status       every line of the answer
  order.py ADDRESS stay         a system on trial (claw.try) goes on

Only for the system that upgrades a card in the Pi (./build card-upgrade):
  order.py ADDRESS look [--claw CLAW.TXT]      every write that it would make, and the SHA-256 of that list. It writes nothing. --claw: that file belongs to it. This computer
                                               gives it to this address only, once, on port 6482 (--port); it goes in clear over the network, as its token does with each question
  order.py ADDRESS go LIST                     makes these writes and no others, and waits for DONE or STOP. LIST: the SHA-256 that "look" has said

  --key FILE       ~/.config/net-boot-pi/key.pem"""
import argparse, hashlib, http.server, pathlib, re, runpy, socket, sys, threading, time

HERE = pathlib.Path(__file__).resolve().parent
near = [p for p in (HERE / "../../../bare-metal/net-boot-pi/tools/remote.py", pathlib.Path("/net-boot/tools/remote.py")) if p.is_file()]
if not near: sys.exit("remote.py of net-boot-pi is not here")
remote = runpy.run_path(str(near[0]), run_name="remote")
a = argparse.ArgumentParser(usage=__doc__)
a.add_argument("address"); a.add_argument("what", choices=["status", "stay", "look", "go"]); a.add_argument("--key", type=pathlib.Path, default=pathlib.Path.home() / ".config/net-boot-pi/key.pem")
a.add_argument("list", nargs="?", default=""); a.add_argument("--claw", type=pathlib.Path); a.add_argument("--port", type=int, default=6482)
a = a.parse_args()
if (a.what == "go") != bool(re.fullmatch("[0-9a-f]{64}", a.list)): sys.exit("go wants the list that \"look\" has named, 64 letters and digits, and nothing else wants one")
if a.claw and a.what != "look": sys.exit("--claw belongs to \"look\"")
try: pi = socket.gethostbyname(a.address)
except OSError as e: sys.exit(f"{a.address}: {e}")


def lines(tries=5): return (remote["ask"]((pi, 6481), b"net-boot-pi order 1\ndo status\n", tries) or "").splitlines()
def card(all): return [l[5:] for l in all if l.startswith("card ")]


def give(file):                                                # once, to the Pi and nobody else
    data = file.read_bytes()
    for name in ("door", "token", "model"):
        if not re.search(rb"(?m)^" + name.encode() + rb" *= *[^\s]", data): sys.exit(f"{file} has no {name}")
    if len(data) > 8000: sys.exit(f"{file} is too long")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s: s.connect((pi, 9)); here = s.getsockname()[0]

    class Answer(http.server.BaseHTTPRequestHandler):
        timeout = 10

        def do_GET(self):
            if self.path != "/claw.txt" or server.gone: return self.send_error(404)
            server.gone = True; self.send_response(200); self.send_header("Content-Length", str(len(data))); self.end_headers(); self.wfile.write(data)

        def log_message(self, *_): pass

    class Server(http.server.HTTPServer):
        gone = False
        def verify_request(self, request, client): return client[0] == pi

    server = Server((here, a.port), Answer); threading.Thread(target=server.serve_forever, daemon=True).start()
    return f"look {a.port} {hashlib.sha256(data).hexdigest()}"


asked = lines()
if not asked: sys.exit("no answer: it is off, starts just now, or its system has no door for orders")
if a.what == "status": print("\n".join(l for l in asked if not l.startswith("number "))); sys.exit()
number = dict(l.partition(" ")[::2] for l in asked).get("number") or sys.exit("\n".join(asked))
what = give(a.claw) if a.claw else f"go {a.list}" if a.what == "go" else a.what
answer = remote["ask"]((pi, 6481), remote["signed"](a.key, remote["order"](what, pi, number) if a.what == "stay" else f"net-boot-pi upgrade 1\ndo {what}\nto {pi}\nnumber {number}\n".encode()))
if answer != "begun": print(answer or "no answer to the order. Ask for the status"); sys.exit(answer != "stays")
end = time.time() + 120
while time.time() < end:
    time.sleep(.5); said = card(lines(2))
    if said and re.match("STOP|DONE|LOOK", said[-1]): print("\n".join(said)); sys.exit(said[-1].startswith("STOP"))
sys.exit("\n".join(card(lines())) + "\nit has not come to an end within 120 s. Ask for the status")
