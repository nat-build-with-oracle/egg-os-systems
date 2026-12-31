#!/usr/bin/env python3
"""Somebody in the same network who means harm. Runs as root in the room of the emulated Pi, ./prove starts it.

  strangers.py INTERFACE ADDRESS known              each packet that stopped the Pi once, or cost it memory for good
  strangers.py INTERFACE ADDRESS SECONDS SEED       anything, by chance, also in the middle of connections that are really open
"""
import random, select, socket, struct, sys, time

FIN, SYN, RST, PSH, ACK = 1, 2, 4, 8, 16
wire = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
wire.bind((sys.argv[1], 0))
pi = socket.inet_aton(sys.argv[2])
net = pi[:3]
hardware = None                                         # of the Pi
flows, sent, answers = {}, 0, 0


def total(data):
    s = sum(struct.unpack(f"!{len(data) // 2}H", data[:len(data) // 2 * 2])) + (data[-1] << 8 if len(data) % 2 else 0)
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return ~s & 0xFFFF


def mac(address): return b"\x02\x00" + address          # everybody we invent has one


def send(frame):
    global sent
    try:
        wire.send(frame)
        sent += 1
    except OSError:                                     # the queue is full, or the frame too long for this interface
        time.sleep(0.001)


def ip(source, protocol, data, to=pi, length=None, first=0x45, fragment=0):
    h = struct.pack("!BBHHHBBH4s4s", first, 0, 20 + len(data) if length is None else length, random.getrandbits(16), fragment, 64, protocol, 0, source, to)
    return hardware + mac(source) + b"\x08\x00" + h[:10] + struct.pack("!H", total(h)) + h[12:] + data


def tcp(source, port, seq, ack, flags, data=b"", window=65535, options=b"", offset=None, to=80):
    h = struct.pack("!HHIIBBHHH", port, to, seq & 0xFFFFFFFF, ack & 0xFFFFFFFF, ((20 + len(options)) // 4 if offset is None else offset) << 4, flags, window, 0, 0)
    s = total(source + pi + struct.pack("!HH", 6, 20 + len(options) + len(data)) + h + options + data)
    return ip(source, 6, h[:16] + struct.pack("!H", s) + h[18:] + options + data)


def udp(source, port, to, data):
    s = total(source + pi + struct.pack("!HHHHHH", 17, 8 + len(data), port, to, 8 + len(data), 0) + data)
    return ip(source, 17, struct.pack("!HHHH", port, to, 8 + len(data), s) + data)


def icmp(source, kind, code, rest): return ip(source, 1, struct.pack("!BBH", kind, code, total(struct.pack("!BBH", kind, code, 0) + rest)) + rest)
def echo(source, code=0): return icmp(source, 8, code, b"\x01\x02\x00\x01" + bytes(24))
def who(last): return net + bytes([last])


def listen(seconds=0.0, count=100000):                  # answers for those we invent, and what the Pi says to them
    global answers, hardware
    end = time.time() + seconds
    while count and select.select([wire], [], [], max(0, end - time.time()))[0]:
        count -= 1
        f = wire.recv(2048)
        if f[6:8] == b"\x02\x00":                       # our own
            continue
        if f[12:14] == b"\x08\x06" and f[28:32] == pi:
            hardware = f[6:12]
            if f[20:22] == b"\x00\x01" and f[38:41] == net and 100 <= f[41] < 150:         # only these exist
                wire.send(hardware + mac(f[38:42]) + b"\x08\x06\0\x01\x08\0\x06\x04\0\x02" + mac(f[38:42]) + f[38:42] + hardware + pi)
        if f[12:14] == b"\x08\x00" and f[26:30] == pi:
            hardware = f[6:12]
            if f[23] == 1 and f[34] == 0:
                answers += 1
            if f[23] == 6 and len(f) >= 54:
                port, = struct.unpack("!H", f[36:38])
                seq, ack = struct.unpack("!II", f[38:46])
                n = struct.unpack("!H", f[16:18])[0] - 20 - (f[46] >> 4 << 2)
                if (f[30:34], port) in flows:
                    w = flows[f[30:34], port]
                    if not f[47] & RST:
                        w[1] = seq + n + bool(f[47] & SYN) + bool(f[47] & FIN)
                        w[2] = f[47]
                        if f[47] & ACK:
                            w[0] = ack
        if seconds and time.time() > end:               # without a time: until nothing is left
            break


def begin():
    global hardware
    hardware = b"\xff" * 6
    me = who(100)
    for _ in range(20):
        wire.send(hardware + mac(me) + b"\x08\x06\0\x01\x08\0\x06\x04\0\x01" + mac(me) + me + bytes(6) + pi)
        listen(0.2)
        if hardware != b"\xff" * 6:
            return
    sys.exit("the Pi does not answer")


def opens(source, port, window=65535):
    w = flows[source, port] = [random.getrandbits(32), 0, 0]
    send(tcp(source, port, w[0], 0, SYN, window=window))
    for _ in range(100):
        listen(0.02)
        if w[2] & SYN:
            break
    send(tcp(source, port, w[0], w[1], ACK, window=window))
    return w


def wrong_lengths():
    for n in (0, 1, 19, 20, 21, 27, 65535):
        send(ip(who(100), 1, echo(who(100))[34:], length=n))
    for first in (0x40, 0x41, 0x44, 0x46, 0x4F, 0x55, 0x00):
        send(ip(who(100), 1, echo(who(100))[34:], first=first))
    for offset in range(16):
        send(tcp(who(101), 1000 + offset, 1, 0, SYN, offset=offset))
    w = opens(who(101), 1100)
    for offset in range(16):
        send(tcp(who(101), 1100, w[0], w[1], ACK, offset=offset))


def options():
    for o in (b"\x05\0\0\0", b"\x02\0\0\0", b"\x02\x01\0\0", b"\x02\x04\0\0", b"\x02\x04\0\x01", b"\x02\x04\xff\xff", b"\x01\x01\x01\x02", b"\x08\xff\0\0"):
        send(tcp(who(102), random.randrange(1000, 60000), 1, 0, SYN, options=o))
    w = opens(who(102), 1200, window=300)
    send(tcp(who(102), 1200, w[0], w[1], ACK | PSH, b"GET / HTTP/1.1\r\n\r\n", window=300))
    listen(0.3)
    send(tcp(who(102), 1200, w[0], w[1], SYN, options=b"\x02\x04\0\x40"))
    listen(0.1)
    send(tcp(who(102), 1200, w[0], w[1], ACK))


def nobody():
    for last in range(150, 250):                        # nobody answers for them
        send(echo(who(last)))
    for _ in range(3000):
        send(echo(who(200)))


def pings_of_a_strange_kind():
    for _ in range(5000):
        send(echo(who(100), code=1))


def broken_off():
    for i in range(3000):
        send(tcp(who(103), 1300, i * 99, 0, SYN))
        send(tcp(who(103), 1300, i * 99 + 1, 0, RST))
        listen()


def half_open():
    for i in range(3000):
        send(tcp(who(100 + i % 50), 2000 + i, i, 0, SYN))
        listen()


def never_read():
    for i in range(60):
        w = opens(who(104), 5000 + i, window=0)
        send(tcp(who(104), 5000 + i, w[0], w[1], ACK | PSH, b"GET / HTTP/1.1\r\n\r\n", window=0))
        listen(0.05)


def datagrams():
    for _ in range(20000):
        send(udp(who(100), 67, 68, b"?" * 300))


def signposts():
    for i in range(10000):
        send(icmp(who(100), 5, 1, who(105) + struct.pack("!BBHHHBBH4sI", 0x45, 0, 28, 0, 0, 64, 17, 0, pi, 0x50000000 + i * 7) + bytes(8)))


def long_addresses():
    for n in (200, 257, 300, 1400, 2030, 2100):
        for c in (b"x", b"?", b"/"):
            port = random.randrange(10000, 60000)
            w = opens(who(106), port)
            text = b"GET /" + c * n + b" HTTP/1.1\r\n\r\n"
            for k in range(0, len(text), 1000):
                send(tcp(who(106), port, w[0] + k, w[1], ACK | PSH, text[k:k + 1000]))
            listen(0.05)


def without_a_number():                                   # a frame of type 0
    f = hardware + mac(who(100)) + bytes(2) + bytes(50)
    for _ in range(100000):
        send(f)


def single_bytes():                                     # each one costs a whole buffer
    for c in range(CONNECTIONS):
        port = 7000 + c
        w = opens(who(110), port)
        send(tcp(who(110), port, w[0], w[1], ACK | PSH, b"GET / HTTP/1.1\r\n\r\n"))
        listen(0.3)
        start = w[0]
        while (w[0] - start) & 0xFFFFFFFF < 60000 and w[2] & RST == 0:
            before = w[0]
            for i in range(200):
                send(tcp(who(110), port, before + i, w[1], ACK, b"x"))
            listen(0.02)
            if w[0] == before:
                listen(0.2)
                if w[0] == before:
                    break
        print(f"  connection {c}: {(w[0] - start) & 0xFFFFFFFF} single bytes were taken", flush=True)


def behind_a_hole():
    for c in range(CONNECTIONS):
        port = 7100 + c
        w = opens(who(111), port)
        for i in range(60000):
            send(tcp(who(111), port, w[0] + 1 + i, w[1], ACK, b"x"))
            if i % 100 == 99:
                listen(0.002, 1000)


def twice():                                            # the same knock comes twice, as it does when the first answer was late
    wrong = 0
    for i in range(30):
        port = 7200 + i
        w = flows[who(112), port] = [random.getrandbits(32), 0, 0]
        for _ in range(2):
            send(tcp(who(112), port, w[0], 0, SYN))
            listen(0.1)
            first = first if _ else w[1]
        wrong += w[1] != first
        send(tcp(who(112), port, w[0], w[1], RST))
        send(tcp(who(112), port, w[0] + 1, w[1], RST))
        listen(0.05)
    print(f"  {wrong} of 30 got two different answers", flush=True)


def long_frames():                                      # longer than a cable takes, but the air does
    for n in list(range(1480, 1640)) + [1700, 1800, 2000, 2200, 2296]:
        send(ip(who(100), 1, echo(who(100))[34:] + bytes(n - 34 - len(echo(who(100))) + 34)))
        listen(0.01)


def keys():                                             # EAPOL: only for the Wi-Fi's own door keeper, and he looks only now and then
    f = hardware + mac(who(100)) + b"\x88\x8e\x02\x03\x00\x5f" + bytes(95)
    for _ in range(100000):
        send(f)


def long_pings():                                       # can the answers go out as fast?
    data = b"\x01\x02\x00\x01" + bytes(1460)
    f = icmp(who(100), 8, 0, data)
    end = time.time() + 30
    while time.time() < end:
        for _ in range(100):
            send(f)
        listen()


CONNECTIONS = 4
MORE = [without_a_number, twice, long_frames, single_bytes, behind_a_hole, keys, long_pings]
KNOWN = [wrong_lengths, options, nobody, pings_of_a_strange_kind, broken_off, half_open, never_read, datagrams, signposts, long_addresses]
TEXT = [b"GET / HTTP/1.1\r\n", b"\r\n", b"GET /state HTTP/1.1\r\n\r\n", b"HEAD / HTTP/1.0\r\n\r\n", b"POST / HTTP/1.1\r\n", b"Content-Length: 99999999999\r\n", b"Content-Length: 5\r\n",
        b"Content-Type: multipart/form-data; boundary=x\r\n", b"--x\r\n", b":", b"\n", b"GET", b"\0\0"]
ODD = [0, 1, 2, 7, 8, 19, 20, 21, 255, 256, 1460, 0x7FFF, 0x8000, 0xFFFF]


def number(): return random.choice(ODD) if random.random() < 0.5 else random.getrandbits(16)
def junk(): return random.randbytes(random.choice([0, random.randrange(40), random.randrange(1400)]))
def anybody(): return random.choice([who(random.randrange(100, 250)), bytes(4), b"\xff" * 4, b"\xe0\0\0\x01", net + b"\xff", pi, random.randbytes(4)])


def something():
    what = random.randrange(16)
    if what == 0:
        f = echo(anybody(), code=random.choice([0, 0, 1, 255]))
    elif what == 1:
        a = random.choice([who(random.randrange(100, 250)), pi, anybody()])
        f = random.choice([hardware, b"\xff" * 6]) + mac(a) + b"\x08\x06\0\x01\x08\0\x06\x04" + struct.pack("!H", random.choice([1, 2, 1, 2, number()])) + mac(a) + a + bytes(6) + random.choice([pi, anybody()])
    elif what == 2:
        f = udp(anybody(), number(), random.choice([68, 67, 53, number()]), junk())
    elif what == 3:
        (a, port), w = random.choice(list(flows.items())) if flows else ((who(100), 1), [0, 0, 0])
        f = icmp(anybody(), random.choice([3, 4, 5, 11, 12]), random.randrange(6), bytes([random.randrange(20), 0, 0, 1]) +
                 struct.pack("!BBHHHBBH4s4sHHI", 0x45, 0, 40, 0, 0, 64, 6, 0, pi, a, 80, port, w[0] & 0xFFFFFFFF)[:random.choice([28, 28, random.randrange(28)])])
    elif what == 4:
        f = ip(anybody(), random.choice([2, 6, 17, random.randrange(256)]), junk(), fragment=random.choice([0, 0x2000, number()]))
    else:
        a, port = who(random.randrange(107, 112)), random.randrange(20000, 20100)
        w = flows.setdefault((a, port), [random.getrandbits(32), 0, 0])
        flags = random.choice([SYN, SYN, ACK, ACK | PSH, ACK | PSH, ACK | PSH, ACK | FIN, RST, random.randrange(64)])
        data = random.choice(TEXT) if flags & PSH else junk() if random.random() < 0.1 else b""
        near = random.randrange(-1500, 1500) if random.random() < 0.15 else 0
        o = random.choice([b"", b"", b"", random.randbytes(4 * random.randrange(1, 10))])
        f = tcp(a, port, w[0] + near, w[1], flags, data, random.choice([65535, 65535, number()]), o, random.choice([None] * 12 + [random.randrange(16)]))
        if random.random() < 0.9:
            w[0] += len(data) + bool(flags & FIN)
    if random.random() < 0.05:
        b = bytearray(f)
        for _ in range(random.randrange(1, 6)):
            b[random.randrange(12, len(b))] ^= 1 << random.randrange(8)
        f = bytes(b)
    if random.random() < 0.03:
        f = f[:random.randrange(14, len(f) + 1)]
    send(f)


begin()
if not sys.argv[3].isdigit():
    for attack in KNOWN if sys.argv[3] == "known" else [f for f in KNOWN + MORE if f.__name__ in sys.argv[3].split(",")]:
        attack()
        listen(0.5)
        answers, end = 0, time.time() + 30              # is it still there? On a busy computer it has to work off first what came
        while not answers and time.time() < end:
            send(echo(who(100)))
            listen(0.25)
        print(f"{'ok' if answers else 'DEAD'} {attack.__name__.replace('_', ' ')}", flush=True)
        if not answers:
            sys.exit(1)
else:
    random.seed(int(sys.argv[4]))
    end = time.time() + float(sys.argv[3])
    while time.time() < end:
        for _ in range(random.randrange(1, 60)):
            something()
        listen(random.choice([0, 0.001, 0.02]), 200)
        if len(flows) > 400:
            flows.clear()
print(f"{sent} frames sent")
