#!/usr/bin/env python3
"""Orders for a Pi that was started by net-boot-pi, or for the loader itself while it waits. Over UDP, port 6481, signed with the key of "just key".

  remote.py HOST status
  remote.py HOST reboot              the same system once more, from the card, also without a server
  remote.py HOST factory-reset       the card forgets it: the loader gets the system anew from the server, and keeps that one

  --key FILE       ~/.config/net-boot-pi/key.pem
  --wait SECONDS   after reboot and factory-reset: until the Pi answers again, and says what it runs then

The key stays here: only a signature goes out. It holds for one number, which this Pi has given out a moment before. The answers of the Pi are not signed.
It needs openssl 3 (on a Mac that of Homebrew: OPENSSL=/opt/homebrew/bin/openssl)."""
import argparse, os, pathlib, socket, subprocess, sys, tempfile, time

a = argparse.ArgumentParser(usage=__doc__)
a.add_argument("host"); a.add_argument("what", choices=["status", "reboot", "factory-reset"]); a.add_argument("--port", type=int, default=6481)
a.add_argument("--key", type=pathlib.Path, default=pathlib.Path.home() / ".config/net-boot-pi/key.pem"); a.add_argument("--wait", type=float, default=0)


def ask(address, message, tries=5):
    """The answer without its first line, or None. The same message again if nothing comes: the Pi takes an order once"""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(address); s.settimeout(1)
        for _ in range(tries):
            try: s.send(message); answer = s.recv(2000).decode("ascii", "replace")
            except OSError: time.sleep(.2); continue
            if answer.startswith("net-boot-pi answer 1\n"): return answer.partition("\n")[2].strip()


def status(address, tries=5):
    answer = ask(address, b"net-boot-pi order 1\ndo status\n", tries)
    return dict(line.partition(" ")[::2] for line in answer.splitlines()) if answer else None


def signed(key, message):
    with tempfile.NamedTemporaryFile() as f:                   # openssl wants the length first, so no pipe
        f.write(message); f.flush()
        r = subprocess.run([os.environ.get("OPENSSL", "openssl"), "pkeyutl", "-sign", "-rawin", "-inkey", str(key), "-in", f.name], capture_output=True)
    if r.returncode or len(r.stdout) != 64: sys.exit(f"openssl does not sign with {key}: {r.stderr.decode().strip()}")
    return message + b"signature " + r.stdout.hex().encode() + b"\n"


def order(what, ip, number): return f"net-boot-pi order 1\ndo {what}\nto {ip}\nnumber {number}\n".encode()
def show(s): print("".join(f"{k:8} {v}\n" for k, v in s.items() if k != "number"), end="")


def main():
    o = a.parse_args()
    try: address = (socket.gethostbyname(o.host), o.port)
    except OSError as e: sys.exit(f"{o.host}: {e}")
    s = status(address)
    if not s: sys.exit("no answer: it is off, starts just now, or its system has no door for orders")
    if "number" not in s: sys.exit(" ".join(f"{k} {v}" for k, v in s.items()))
    if o.what == "status": return show(s)
    if s.get("orders") != "signed": sys.exit("this Pi has no key in its boot.txt, so it takes no orders")
    if not o.key.is_file(): sys.exit(f"there is no key: {o.key}")
    answer = ask(address, signed(o.key, order(o.what, address[0], s["number"])))
    if not answer: sys.exit("no answer to the order. It may have been done: ask for the status")
    print(answer)
    if answer not in ("restarting", "resetting"): sys.exit(1)
    if not o.wait: return
    time.sleep(3); end = time.time() + o.wait
    while time.time() < end:
        if (s := status(address, 1)) and s.get("state") == "running": return show(s)
        time.sleep(1)
    sys.exit(f"it does not answer again within {o.wait:.0f} s")


if __name__ == "__main__": main()
