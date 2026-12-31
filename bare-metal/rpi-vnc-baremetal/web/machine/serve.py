#!/usr/bin/env python3
"""serve.py FOLDER PORT [plain | broken]: this folder as web pages, for this computer only.

A page may use threads (SharedArrayBuffer) only when it comes with the two Cross-Origin headers; "python -m http.server" does not send them, and
with "plain" this one does not, either: headers.js has to do it then. "broken" is that server on a bad day, to try the page of the whole
machine with: see below.
"""
import collections, functools, http.server, pathlib, sys, time


class Pages(http.server.SimpleHTTPRequestHandler):
    extensions_map = {**http.server.SimpleHTTPRequestHandler.extensions_map, ".js": "text/javascript", ".wasm": "application/wasm",
                      ".img": "application/octet-stream", ".dtb": "application/octet-stream", ".gz": "application/octet-stream", ".linux": "text/plain"}

    def end_headers(self):
        if len(sys.argv) == 3:
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()

    def list_directory(self, path):
        self.send_error(404)


class Broken(Pages):
    """The kernel breaks off after a third, then there is no answer, then "busy", then it comes from its beginning, as from a server that does not
    know ranges. The emulator falls silent after a third, then its rest comes, with another date. vnc.txt comes whole, but without its size and
    an end, and then there is nothing left to send.
    For the second visitor vnc.txt takes its time, and the kernel breaks off, too, and then it is gone, while the emulator is still on its way.
    After that the server is well again."""
    kernel, emulator, settings = "kernel8-rpi4.img.gz", "qemu-system-aarch64.wasm.gz", "vnc.txt"
    bad = {kernel: 6, emulator: 3, settings: 3}                # so many answers
    asked = collections.Counter()

    def do_GET(self):
        name = self.path.strip("/")
        self.asked[name] += 1
        turn = self.asked[name]
        if turn > self.bad.get(name, 0):
            return super().do_GET()
        whole = pathlib.Path(self.translate_path(self.path)).read_bytes()
        begin = int(self.headers.get("Range", "bytes=0-")[6:-1]) if name != self.kernel else 0
        if name == self.kernel and turn == 2:
            return time.sleep(60)
        if name == self.kernel and turn in (3, 6):
            return self.send_error(503 if turn == 3 else 404)
        if name == self.settings and turn == 3:
            time.sleep(3)
        self.send_response(416 if begin == len(whole) else 206 if begin else 200)
        if name != self.settings:
            self.send_header("Content-Length", str(len(whole) - begin))
            self.send_header("Last-Modified", self.date_time_string(turn))
        self.end_headers()
        part = whole[begin:] if name == self.settings or turn in (2, 4) else whole[: len(whole) // 3]
        self.wfile.write(part)
        if name != self.kernel and turn != 2:
            time.sleep(60 if turn == 1 else 8)
            self.wfile.write(whole[begin + len(part):])


if __name__ == "__main__":
    how = " ".join(sys.argv[3:])
    if len(sys.argv) < 3 or how not in ("", "plain", "broken"):
        sys.exit(__doc__)
    kind = functools.partial(Broken if how == "broken" else Pages, directory=sys.argv[1])
    http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[2])), kind).serve_forever()
