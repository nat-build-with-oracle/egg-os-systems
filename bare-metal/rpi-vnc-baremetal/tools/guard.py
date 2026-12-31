"""guard.py LOGIN FOLDER OWN...: lets one person's browser through to the web page of the Pi's screen, and nobody else.
"tailscale serve" says in a header who asks, and takes that header away when a visitor sends it. The socket is in a folder that only
its owner can open, so nobody on this computer can go around tailscale and claim to be that person.
OWN: the tailnet addresses of this computer. All its accounts look like its owner to tailscale, so nobody gets in from here; the owner has
the second socket, vnc.sock: QEMU's screen for "run view --window"."""
import os, re, socket, sys, threading


def pump(a, b):
    try:
        while data := a.recv(65536):
            b.sendall(data)
    except OSError:
        pass
    for s in (a, b):
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def values(lines, name):
    return [l.split(":", 1)[1].strip() for l in lines if l.split(":", 1)[0].strip().lower() == name and ":" in l]


def allowed(lines):
    if not re.fullmatch(r"(GET|HEAD) /\S* HTTP/1\.1", lines[0]):
        return False
    if [v.lower() for v in values(lines, "tailscale-user-login")] != [sys.argv[1].lower()]:
        return False
    visitor = values(lines, "x-forwarded-for")                  # from tailscale, too
    if len(visitor) != 1 or visitor[0] in sys.argv[3:]:
        return False
    if values(lines, "upgrade"):                                # another web page in the same browser must not get the screen
        host = values(lines, "x-forwarded-host") or values(lines, "host")
        return len(host) == 1 and values(lines, "origin") == ["https://" + host[0]]
    return True


def serve(near):
    near.settimeout(10)
    head = b""
    try:
        while b"\r\n\r\n" not in head and len(head) < 32768:
            if not (data := near.recv(4096)):
                return near.close()
            head += data
        head, _, rest = head.partition(b"\r\n\r\n")
        lines = head.decode("latin-1").split("\r\n")
        if not allowed(lines):
            near.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Type: text/plain\r\nContent-Length: 19\r\nConnection: close\r\n\r\nNot for this login\n")
            return near.close()
        if not values(lines, "upgrade"):                        # one request for each connection: the next one is checked again
            lines = [l for l in lines if not l.lower().startswith("connection:")] + ["Connection: close"]
            rest = b""
        far = socket.create_connection(("127.0.0.1", 6080), 5)
        far.settimeout(None)
        near.settimeout(None)
        far.sendall("\r\n".join(lines).encode("latin-1") + b"\r\n\r\n" + rest)
    except OSError:
        return near.close()
    if values(lines, "upgrade"):
        threading.Thread(target=pump, args=(near, far), daemon=True).start()
    pump(far, near)


def screen(near):
    try:
        far = socket.create_connection(("127.0.0.1", 5901), 5)
    except OSError:                                             # the Pi is off
        return near.close()
    far.settimeout(None)
    threading.Thread(target=pump, args=(near, far), daemon=True).start()
    pump(far, near)


def listen(name, answer):
    path = os.path.join(sys.argv[2], name)
    if os.path.exists(path):
        os.unlink(path)
    s = socket.socket(socket.AF_UNIX)
    s.bind(path)
    s.listen(50)
    while True:
        threading.Thread(target=answer, args=(s.accept()[0],), daemon=True).start()


threading.Thread(target=listen, args=("vnc.sock", screen), daemon=True).start()
listen("web.sock", serve)
