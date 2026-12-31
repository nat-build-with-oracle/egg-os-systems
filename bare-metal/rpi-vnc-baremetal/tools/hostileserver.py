"""hostileserver.py hostile | flood | flap | silent: a VNC server that means harm, or has a fault.
hostile: in turn, one connection each: a screen of 0x0; one of 65535x65535; a picture that lies outside of its screen; one in an encoding
         that the viewer never asked for (TRLE); one that is made of zeros only and unpacks to far more than it says; one that never ends;
         a screen that gets another size 65535 times in one update.
flood:   it sends small pictures as fast as it can, and never reads what the viewer says, so that all of it has to wait somewhere.
flap:    it hangs up after every first picture.
silent:  it wants a password, gets one, and never says whether it is right."""
import itertools, socket, struct, sys, threading, time, zlib

rectangle = lambda x, y, w, h, encoding: struct.pack(">HHHHi", x, y, w, h, encoding)
update = lambda *rectangles: struct.pack(">BxH", 0, len(rectangles)) + b"".join(rectangles)
zeros = zlib.compress(bytes(20_000_000), 9)                     # 20 MB in 20 KB: just short enough for a picture of 64x64
turns = itertools.count()
HARM = [
    ((0, 0), b""),
    ((65535, 65535), b""),
    ((64, 64), update(rectangle(60, 60, 64, 64, 0) + bytes(64 * 64 * 4))),
    ((64, 64), update(rectangle(0, 0, 64, 64, 15) + b"\x80" + b"\xff" * 5000)),
    ((64, 64), update(rectangle(0, 0, 64, 64, 16) + struct.pack(">I", len(zeros)) + zeros)),
    ((64, 64), update(rectangle(0, 0, 64, 64, 16) + struct.pack(">I", 0xffffffff) + zlib.compress(b"\x80" * 100000))),
    ((64, 64), update(*(rectangle(0, 0, 7680, 4320 - i % 2, -223) for i in range(65535)))),
]


def serve(s, turn):
    kind = sys.argv[1]
    (w, h), harm = HARM[turn % len(HARM)] if kind == "hostile" else ((640, 360), b"")
    f = s.makefile("rb")
    s.sendall(b"RFB 003.008\n")
    f.read(12)
    if kind == "silent":
        s.sendall(b"\1\2")
        f.read(1)
        s.sendall(bytes(16))
        f.read(16)
        return f.read(1)                                        # nothing more comes until the viewer hangs up
    s.sendall(b"\1\1")
    f.read(1)
    s.sendall(b"\0\0\0\0")
    f.read(1)
    s.sendall(struct.pack(">HHBBBBHHHBBBxxxI", w, h, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0, 14) + b"Hostile server")
    if kind != "hostile":
        s.sendall(update(rectangle(0, 0, w, h, 0) + b"\x00\x80\xff\x00" * (w * h)))
        if kind == "flap":
            return time.sleep(0.2)
        small = update(rectangle(0, 0, 1, 1, 0) + b"\x00\x80\xff\x00") * 2000
        while True:
            s.sendall(small)
    while message := f.read(1):
        if message[0] == 2:
            f.read(4 * struct.unpack(">xH", f.read(3))[0])
        elif message[0] == 3:
            f.read(9)
            s.sendall(harm)
        else:
            f.read({0: 19, 4: 7, 5: 5}[message[0]])


def quietly(s, turn):
    try:
        serve(s, turn)
    except OSError:
        pass
    s.close()


listen = socket.create_server(("10.0.2.2", 5900))
if sys.argv[1] == "flood":
    # The least there is, or Linux keeps what nobody reads: some MB, and with a fixed size it still packs the small messages together until it is
    # full. A viewer on a busy computer needs 40 s for that. Now all of it has to wait on the Pi
    listen.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1)
while True:
    threading.Thread(target=quietly, args=(listen.accept()[0], next(turns)), daemon=True).start()
