#!/usr/bin/env python3
"""tools/server.py with a slow Pi: a large system arrives whole, also if that takes longer than the server's patience, which is for a time without a byte. One that reads nothing
any more is given up. Here the patience is 1 s and not 60."""
import pathlib, socket, subprocess, sys, tempfile, time

SIZE, RATE, PATIENCE = 40_000_000, 10_000_000, 1               # 4 s for all of it. Far more than fits into the buffers between the two
bad = 0
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True)


def ask():
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 65536); s.settimeout(20); s.connect(("127.0.0.1", port))
    s.sendall(b"GET /big/kernel HTTP/1.0\r\n\r\n"); return s


def read(s, rate=None):                                        # all that comes, without the head
    n, begin, got = 0, time.monotonic(), b""
    try:
        while piece := s.recv(65536):
            if n < 1000: got += piece
            n += len(piece)
            if rate and (early := n / rate - (time.monotonic() - begin)) > 0: time.sleep(early)
    except ConnectionError: pass
    return n - got.index(b"\r\n\r\n") - 4, time.monotonic() - begin


with tempfile.TemporaryDirectory() as folder:
    (at := pathlib.Path(folder, "big")).mkdir(); (at / "plan").write_text("x"); (at / "kernel").write_bytes(bytes(SIZE))
    with socket.socket() as s: s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]
    server = subprocess.Popen([sys.executable, "-IB", pathlib.Path(__file__).resolve().parent.parent / "tools/server.py", folder, "--listen", "127.0.0.1", "--port", str(port),
                               "--patience", str(PATIENCE)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        assert b"big" in server.stdout.readline()
        for _ in range(100):
            try: socket.create_connection(("127.0.0.1", port)).close(); break
            except OSError: time.sleep(.05)
        n, took = read(ask(), RATE)
        tell(n == SIZE and took > 2 * PATIENCE, f"a slow Pi gets {n:,} of {SIZE:,} bytes in {took:.1f} s, from a server with a patience of {PATIENCE} s")
        s = ask(); time.sleep(4 * PATIENCE); n, _ = read(s)
        tell(0 < n < SIZE, f"one that reads nothing for {4 * PATIENCE} s is given up, after {n:,} bytes")
    finally: server.kill()
sys.exit(bool(bad))
