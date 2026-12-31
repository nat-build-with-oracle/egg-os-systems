"""sizeserver.py: a VNC server whose screen becomes smaller, announced as QEMU does it: "ExtendedDesktopSize" with screen number 0 if the
viewer asks for that, or else the plain "DesktopSize". /pi/sent.png is what the Pi should show in the end: the small blue screen only."""
import socket, struct, threading
from PIL import Image

Image.new("RGB", (1280, 720), (0, 0, 255)).save("/pi/sent.png")
rectangle = lambda x, y, w, h, encoding: struct.pack(">BxHHHHHi", 0, 1, x, y, w, h, encoding)


def serve(s):
    f, w, h, color, asked, encodings = s.makefile("rb"), 1280, 720, b"\0\0\xff\0", 0, ()
    s.sendall(b"RFB 003.008\n")
    f.read(12)
    s.sendall(b"\1\1")
    f.read(1)
    s.sendall(b"\0\0\0\0")
    f.read(1)
    s.sendall(struct.pack(">HHBBBBHHHBBBxxxI", w, h, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0, 11) + b"Size server")
    while kind := f.read(1):
        if kind[0] == 2:
            count = struct.unpack(">xH", f.read(3))[0]
            encodings = struct.unpack(f">{count}i", f.read(4 * count))
        elif kind[0] == 3:
            only_changes, x, y, rw, rh = struct.unpack(">BHHHH", f.read(9))
            asked += 1
            if asked == 2:                                      # it has the first picture; now the new size
                w, h, color = 640, 360, b"\xff\0\0\0"
                if -308 in encodings:
                    s.sendall(rectangle(0, 0, w, h, -308) + struct.pack(">BxxxIHHHHI", 1, 0, 0, 0, w, h, 0))
                elif -223 in encodings:
                    s.sendall(rectangle(0, 0, w, h, -223))
                s.sendall(rectangle(0, 0, w, h, 0) + color * (w * h))
            elif not only_changes or asked == 1:
                rw, rh = min(rw, w - x), min(rh, h - y)
                s.sendall(rectangle(x, y, rw, rh, 0) + color * (rw * rh))
        else:
            f.read({0: 19, 4: 7, 5: 5}[kind[0]])


listen = socket.create_server(("10.0.2.2", 5900))
while True:
    threading.Thread(target=serve, args=(listen.accept()[0],), daemon=True).start()
