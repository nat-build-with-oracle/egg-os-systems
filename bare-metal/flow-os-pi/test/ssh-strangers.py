#!/usr/bin/env python3
"""Somebody in the same network who has no key, and does not want to go away. Runs as root in the room of the emulated Pi, ./prove starts it.

  ssh-strangers.py INTERFACE ADDRESS wait             connects, says who it is, and then nothing. Prints after how many seconds the Pi has had enough
  ssh-strangers.py INTERFACE ADDRESS drip             the same, but it sends one packet, very slowly
  ssh-strangers.py INTERFACE ADDRESS cookies          connects twelve times, and prints the random number that the Pi begins each time with
  ssh-strangers.py INTERFACE ADDRESS SECONDS [MANY [LAST]]     opens a connection each 20 ms, from another address than the honest client has (it
                                                      ends with LAST, 99): some say nothing, some send anything, some begin a key exchange. Keeps
                                                      the last MANY (30) open
"""
import os, random, socket, struct, subprocess, sys, time

interface, address, what = sys.argv[1:4]
mine = address.rpartition(".")[0] + "." + (sys.argv[5] if len(sys.argv) > 5 else "99")
subprocess.run(["ip", "address", "add", f"{mine}/24", "dev", interface], capture_output=True)
VERSION = b"SSH-2.0-stranger\r\n"


def packet(message):
    padding = 8 - (5 + len(message)) % 8
    padding += 8 * (padding < 4)
    return struct.pack("!IB", 1 + len(message) + padding, padding) + message + bytes(padding)


def text(*names): return b"".join(struct.pack("!I", len(n)) + n for n in names)


def begins(kex, half):                                  # everything up to the point where the Pi has to work
    lists = text(kex, b"ssh-ed25519", *[b"chacha20-poly1305@openssh.com"] * 2, *[b"hmac-sha2-256"] * 2, b"none", b"none", b"", b"")
    return VERSION + packet(b"\x14" + os.urandom(16) + lists + bytes(5)) + packet(b"\x1e" + text(half))


says = [
    lambda: b"", lambda: VERSION, lambda: os.urandom(3000), lambda: b"GET / HTTP/1.1\r\n\r\n", lambda: VERSION + os.urandom(3000),
    lambda: VERSION + packet(b"\x02" * 34000), lambda: begins(b"curve25519-sha256", os.urandom(32)), lambda: begins(b"mlkem768x25519-sha256", os.urandom(1216)),
    lambda: begins(b"mlkem768x25519-sha256", bytes(1184) + os.urandom(32)),
]


def connect():
    s = socket.create_connection((address, 22), 10, (mine, 0))
    s.setblocking(what in ("wait", "drip", "cookies"))
    return s


if what in ("wait", "drip"):
    s, start = connect(), time.time()
    s.settimeout(180 if what == "wait" else 0.1)
    s.sendall(VERSION + struct.pack("!IB", 34996, 4))
    while time.time() < start + 180:
        try:
            if not s.recv(4096):
                break
            continue
        except TimeoutError:
            s.sendall(b"x")
        except OSError:
            break
    print(round(time.time() - start, 1))
elif what == "cookies":
    for _ in range(12):
        s, got = connect(), b""
        while b"\n" not in got or len(got) < got.index(b"\n") + 23:              # its first line, then a packet: length, padding, kind, and that number
            got += s.recv(4096) or sys.exit("it has hung up")
        print(got[got.index(b"\n") + 7:][:16].hex())
        s.close()
else:
    end, opened, refused, held = time.time() + float(what), 0, 0, []
    while time.time() < end:
        try:
            s = connect()
            s.send(random.choice(says)())
            held.append(s)
            opened += 1
        except OSError:
            refused += 1
        if len(held) > int(sys.argv[4] if len(sys.argv) > 4 else 30):
            held.pop(0).close()
        time.sleep(0.02)
    print(opened, refused)
