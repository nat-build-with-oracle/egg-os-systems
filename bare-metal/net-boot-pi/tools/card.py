#!/usr/bin/env python3
"""Brings a newer loader onto the card while it lies in the Pi. The Pi has to run the system of "./build card-upgrade", which an older loader has fetched. remote.py signs and sends.

  card.py HOST status
  card.py HOST look [--claw CLAW.TXT]    reads only: every write that it would make, and the SHA-256 of the list for "try" and for "go". --claw: that file comes onto the card, too. This
                                         computer gives it to this address only, once, on port 6482 (--port). It goes in clear over the network
  card.py HOST try LIST                  the new loader as kernel8.new, for one start by the firmware (tryboot). kernel8.img stays the old one, so a reset or the plug brings it back
                                         Without LIST: "look" has said that nothing is left to write, only the start
  card.py HOST go LIST                   the new loader becomes kernel8.img, the old one kernel8.old, and the place to keep a system comes. It counts only in a start by the new loader from
                                         this card, after "try": "status" says so. Afterwards: remote.py HOST reboot

  --key FILE       ~/.config/net-boot-pi/key.pem

It ends with LOOK, DONE or STOP, and with 1 after a STOP. While it writes, and if it says DO NOT PULL THE PLUG: do not. It is not over then, even if this program gives up."""
import argparse, hashlib, http.server, pathlib, re, runpy, socket, sys, threading, time

remote = runpy.run_path(str(pathlib.Path(__file__).resolve().parent / "remote.py"), run_name="remote")
a = argparse.ArgumentParser(usage=__doc__)
a.add_argument("host"); a.add_argument("what", choices=["status", "look", "try", "go"]); a.add_argument("list", nargs="?", default=""); a.add_argument("--claw", type=pathlib.Path)
a.add_argument("--key", type=pathlib.Path, default=pathlib.Path.home() / ".config/net-boot-pi/key.pem"); a.add_argument("--port", type=int, default=6482); a.add_argument("--wait", type=float, default=180)
a = a.parse_args()
if a.what == "try" and not a.list: a.list = "0" * 64           # "look" says that all of it is there: only the start is left
if (a.what in ("try", "go")) != bool(re.fullmatch("[0-9a-f]{64}", a.list)): sys.exit("try and go want the list that \"look\" has named for them, 64 letters and digits; nothing else wants one")
if a.claw and a.what != "look": sys.exit("--claw belongs to \"look\"")
try: pi = socket.gethostbyname(a.host)
except OSError as e: sys.exit(f"{a.host}: {e}")


def lines(tries=5): return (remote["ask"]((pi, 6481), b"net-boot-pi order 1\ndo status\n", tries) or "").splitlines()
def card(all): return [l[5:] for l in all if l.startswith("card ")]


def give(file):                                                # once, to the Pi and nobody else
    data = file.read_bytes()
    if not data or len(data) > 8000: sys.exit(f"{file} is empty or too long")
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
if "state upgrade" not in asked: sys.exit("this Pi does not run the card upgrade:\n" + "\n".join(l for l in asked if not l.startswith("number ")))
number = dict(l.partition(" ")[::2] for l in asked).get("number") or sys.exit("\n".join(asked))
if not a.key.is_file(): sys.exit(f"there is no key: {a.key}")
what = give(a.claw) if a.claw else f"{a.what} {a.list}".strip()
answer = remote["ask"]((pi, 6481), remote["signed"](a.key, f"net-boot-pi upgrade 1\ndo {what}\nto {pi}\nnumber {number}\n".encode()))
if answer != "begun" and answer != "refused: it works on the card just now": sys.exit(answer or "no answer to the order. It may have begun: ask for the status, and leave the plug in")
end, shown = time.time() + a.wait, []
while time.time() < end:
    time.sleep(.5); said = card(lines(2))
    if said[:len(shown)] == shown: print("".join(l + "\n" for l in said[len(shown):]), end="", flush=True); shown = said or shown
    if said and re.match("STOP|DONE|LOOK", said[-1]): sys.exit(said[-1].startswith("STOP"))
sys.exit(f"it has not come to an end within {a.wait:.0f} s. DO NOT PULL THE PLUG; ask for the status")
