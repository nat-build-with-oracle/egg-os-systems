"""packets.py [echo | type0 | dhcp]: a computer at 10.0.2.77 on the Pi's cable that sends what no real one would send, or loses what it gets.
The Pi has the address 10.0.2.15 and looks for a VNC server at 10.0.2.77. After most cases it has to answer a ping; one line for each case.
echo, type0: only 10000 echo requests of an unknown kind, or frames of type 0; what they do to the memory is for the caller to see.
dhcp: before the Pi starts. It gives the Pi an address as few DHCP servers do, and two routers; the Pi looks for screen.example.
Needs to be root in the test container, for a raw socket on tap0."""
import socket, struct, sys, time

ip = lambda s: bytes(map(int, s.split(".")))
ME, ALL, PI_IP, MY_IP = bytes.fromhex("020000000001"), b"\xff" * 6, ip("10.0.2.15"), ip("10.0.2.77")
FIN, SYN, RST, PUSH, ACK = 1, 2, 4, 8, 16
cable = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
cable.bind(("tap0", 0))
mac, pings = ME, 0                                              # where 10.0.2.77 is now
here = {MY_IP: None}                                            # who is at this end of the cable, and where, if not at "mac". Empty: nobody answers


def checksum(b):
    s = sum(struct.unpack(f">{(len(b) + 1) // 2}H", b + bytes(len(b) % 2)))
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff


def frame(kind, data, to=None, source=None):
    cable.send(((to or PI) + (source or mac) + struct.pack(">H", kind) + data).ljust(60, b"\0"))


def packet(protocol, data, to=None, source=MY_IP, target=PI_IP, total=None, options=b"", piece=0):
    total = 20 + len(options) + len(data) if total is None else total
    head = struct.pack(">BBHHHBBH", 0x45 + len(options) // 4, 0, total, 1, piece, 64, protocol, 0)
    head += source + target + options
    frame(0x800, head[:10] + struct.pack(">H", checksum(head)) + head[12:] + data, to)


def tcp(port, seq, ack, flags, data=b"", options=b"", words=None, window=60000):
    words = 5 + len(options) // 4 if words is None else words
    s = struct.pack(">HHIIBBHHH", 5900, port, seq & 0xffffffff, ack & 0xffffffff, words << 4, flags, window, 0, 0) + options + data
    packet(6, s[:16] + struct.pack(">H", checksum(MY_IP + PI_IP + struct.pack(">HH", 6, len(s)) + s)) + s[18:])


def echo(number, code=0, source=MY_IP, piece=0):
    m = struct.pack(">BBHHH", 8, code, 0, 77, number) + b"x" * 20
    packet(1, m[:2] + struct.pack(">H", checksum(m)) + m[4:], source=source, piece=piece)


def unreachable(port, seq):                                     # the network says so about a segment of the viewer
    lost = struct.pack(">BBHHHBBH", 0x45, 0, 40, 1, 0, 64, 6, 0) + PI_IP + MY_IP + struct.pack(">HHI", port, 5900, seq & 0xffffffff)
    m = struct.pack(">BBHI", 3, 1, 0, 0) + lost
    packet(1, m[:2] + struct.pack(">H", checksum(m)) + m[4:])


def arp(kind, target, to=None, source=None, sender=MY_IP):      # 1: who has target? 2: an answer
    asked = PI if kind == 2 else bytes(6)
    frame(0x806, struct.pack(">HHBBH", 1, 0x800, 6, 4, kind) + (source or mac) + sender + asked + target, to, source)


def frames(seconds):                                            # from the Pi; meanwhile 10.0.2.77 says where it is, when asked
    end = time.time() + seconds
    while (left := end - time.time()) > 0:
        cable.settimeout(left)
        try:
            f, about = cable.recvfrom(4096)
        except TimeoutError:
            return
        if about[2] == 4 or PI and f[6:12] != PI:               # what we have sent ourselves
            continue
        if f[12:14] == b"\x08\x06" and f[21] == 1 and f[38:42] in here:
            arp(2, PI_IP, source=here[f[38:42]], sender=f[38:42])
        yield f


def segments(seconds):                                          # of the viewer: (port, sequence number, flags, data, to which MAC address)
    for f in frames(seconds):
        if f[12:14] == b"\x08\0" and f[23] == 6 and f[30:34] == MY_IP and f[36:38] == b"\x17\x0c":
            port, seq = struct.unpack(">H2xI", f[34:42])
            yield port, seq, f[47], f[34 + (f[46] >> 4) * 4:14 + struct.unpack(">H", f[16:18])[0]], f[:6]


def attempt(seconds=20, port=None):                             # the viewer's next one to connect: (port, sequence number, MAC address)
    for p, seq, flags, data, to in segments(seconds):
        if flags == SYN and p != port:
            return p, seq, to
    raise SystemExit("no   the viewer does not try to connect any more")


def answers(number, seconds):
    return any(f[12:14] == b"\x08\0" and f[23] == 1 and f[34] == 0 and f[40:42] == struct.pack(">H", number) for f in frames(seconds))


def alive(seconds):
    global pings
    end = time.time() + seconds
    while time.time() < end:
        pings += 1
        echo(pings)
        if answers(pings, 0.5):
            return True


def say(good, what):
    print("ok  " if good else "no  ", what, flush=True)


def survives(what):
    time.sleep(0.3)
    good = alive(3)
    say(good, what)
    if not good and not alive(40):
        raise SystemExit("no   the Pi does not come back")


def connected():                                                # until the viewer thinks that it is
    port, seq, _ = attempt()
    tcp(port, 1000, seq + 1, SYN | ACK)
    return port, seq + 1


def over(port, seq):
    tcp(port, seq, 0, RST)


def talk(port, mine, theirs, data, n, window=60000):            # says data, and hears n bytes: the next sequence numbers
    tcp(port, mine, theirs, PUSH | ACK, data, window=window)
    mine += len(data)
    for p, seq, flags, heard, _ in segments(3 if n else 0.01):
        if p == port and heard and seq == theirs & 0xffffffff:
            theirs += len(heard)
            n -= len(heard)
            tcp(port, mine, theirs, ACK, window=window)
            if n <= 0:
                break
    return mine, theirs


def login(window=0):                                            # a real one, up to where the viewer has more to say than it may
    port, theirs = connected()
    mine, theirs = talk(port, 1001, theirs, b"RFB 003.008\n", 12)
    mine, theirs = talk(port, mine, theirs, b"\1\1", 1)
    mine, theirs = talk(port, mine, theirs, b"\0\0\0\0", 1)
    screen = struct.pack(">HHBBBBHHHBBBxxxI", 64, 64, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0, 4) + b"none"
    mine, theirs = talk(port, mine, theirs, screen, 54 if window else 0, window=window)
    time.sleep(0.3)
    return port, mine, theirs


def taken(port, until, seconds=2):                              # the viewer has all bytes before this number
    return any(f[12:14] == b"\x08\0" and f[23] == 6 and f[34:38] == struct.pack(">HH", port, 5900) and f[47] & ACK and
               struct.unpack(">I", f[42:46])[0] == until for f in frames(seconds))


def said(port, seq, seconds=3):                                 # the viewer says something with this number: how long that took, and what it is
    start = time.time()
    return next(((time.time() - start, data) for p, s, _, data, _ in segments(seconds) if p == port and s == seq & 0xffffffff and data), (99, b""))


def dhcp():
    global PI
    names = [ip("10.0.2.78"), ip("10.0.2.79")]                  # two routers, and behind them two name servers
    routers = [ME[:5] + b"\x78", ME[:5] + b"\x79"]
    here.update(zip(names, routers))
    everybody = False

    def asked(seconds):                                         # the next one: a DHCP message or a question for a name
        for f in frames(seconds):
            if f[12:14] == b"\x08\0" and f[23] == 17 and f[36:38] in (b"\0\x43", b"\0\x35"):
                return f
        raise SystemExit("no   the Pi does not ask any more")

    def answer(f, kind, lease, router=0, **times):              # to the address in it, whatever the Pi wants; or to all, until it has one
        to_all = everybody and f[54:58] == bytes(4)
        options = {53: bytes([kind]), 54: MY_IP, 1: ip("255.255.255.0"), 3: names[router], 6: ip("192.0.2.53")[:3] + bytes([53 + router]),
                   51: struct.pack(">I", lease), **{{"renew": 58, "rebind": 59}[k]: struct.pack(">I", v) for k, v in times.items()}}
        m = b"\2\1\6\0" + f[46:50] + bytes(8) + PI_IP + bytes(8) + PI + bytes(202) + b"\x63\x82\x53\x63"
        m += b"".join(bytes([k, len(v)]) + v for k, v in options.items()) + b"\xff"
        packet(17, struct.pack(">HHHH", 67, 68, 8 + len(m), 0) + m, ALL if to_all else PI, target=ALL[:4] if to_all else PI_IP)

    def offer(f, lease, **times):                               # does the Pi want this one? If it does, it does not get it. And what it asks next
        answer(f, 2, lease, **times)
        f = asked(20)
        wants = f[284] == 3
        if wants:
            answer(f, 6, lease)
            f = asked(20)
        return wants, f

    f = asked(40)
    PI = f[6:12]
    good, f = offer(f, 3600)
    say(good, "a DHCP server that answers to the address it offers, not to everybody")
    everybody = not good
    for what, lease, times in (("only the time to rebind, less than half of the lease", 3600, {"rebind": 1000}),
                               ("a time to renew that is longer than the lease", 3600, {"renew": 5000})):
        good, f = offer(f, lease, **times)
        say(good, "a DHCP server that names " + what)
    answer(f, 2, 1)
    answer(asked(20), 5, 1)
    start, renewed, questions, end = time.time(), [], [], time.time() + 20
    while time.time() < end:
        f = asked(20)
        if f[37] == 0x43:                                       # it renews, and from now on there is another router and name server
            answer(f, 5, 1, router=1)
            renewed.append(time.time() - start)
            if len(renewed) == 1:
                end = time.time() + 7
        else:
            questions.append((f[42:44], f[30:34], f[:6]))
            if questions[-1][1:] == (ip("192.0.2.54"), routers[1]):
                break
    same = max([sum(q[0] == one[0] for q in questions) for one in questions] or [0])
    say(same > 1, f"a name server that says nothing gets the same question {same} time{'s' * (same != 1)}")
    say(0 < len(renewed) < 3, f"a lease of 1 s: renewed {len(renewed)} times in {time.time() - start:.0f} s")
    say(questions[-1:] and questions[-1][1:] == (ip("192.0.2.54"), routers[1]),
        "a renewal that names another router and name server: the next question goes there")


PI = b""                                                        # its MAC address
if sys.argv[1:] == ["dhcp"]:
    dhcp()
    sys.exit()
cable.settimeout(20)
arp(1, PI_IP, ALL)
while not PI:
    f, about = cable.recvfrom(4096)
    PI = f[6:12] if about[2] != 4 and PI_IP in (f[26:30], f[28:32]) else b""
if not alive(20):
    raise SystemExit("no   there is no Pi at 10.0.2.15")
if sys.argv[1:]:
    for i in range(10000):
        if sys.argv[1] == "echo":
            echo(i, code=1)
        else:
            frame(0, bytes(46))
        if i % 100 == 0:
            time.sleep(0.01)
    survives("10000 of them")
    sys.exit()

packet(17, b"x" * 20, ALL, target=ALL[:4], total=0)
survives("a broadcast that says it has 0 bytes")
packet(17, b"x" * 20, ALL, target=ALL[:4], total=12)
survives("a broadcast shorter than its own header")
packet(17, b"x" * 20, total=22, options=b"\x01\x01\x01\0")
survives("a packet that ends within its options")
for i in range(100, 150):
    echo(1, source=ip(f"10.0.2.{i}"))
survives("50 pings at once from computers that nobody finds")
frame(0x806, bytes(20))
frame(0x800, b"\x4f" + bytes(30))
packet(1, b"\x08")
packet(6, b"x" * 19)
packet(17, b"x" * 8)
survives("pieces of ARP, IP, ICMP, TCP and UDP")

echo(60000, piece=1)                                            # 8 bytes into a packet, and the last piece of it
say(not answers(60000, 1), "a later piece of a packet is not taken for a whole one")

for what, options in (("a TCP segment without a header", {"words": 0}), ("a TCP segment that is shorter than its header", {"words": 15}),
                      ("a TCP option of 0 bytes", {"options": b"\x08\0\0\0"}),
                      ("a TCP option that ends after the header", {"options": b"\x01\x01\x02\xff"})):
    port, seq = connected()
    tcp(port, 0x7000000, 0, ACK, **options)
    survives(what)
    over(port, 1001)

port, mine, theirs = login()
tcp(port, mine + 0x7000000, 0, SYN, options=b"\x02\x04\0\x0a")  # and now it should send pieces of 10 bytes
time.sleep(0.1)
tcp(port, mine, theirs, ACK)
heard = sum(len(data) for p, _, _, data, _ in segments(1) if p == port)
survives(f"another segment size in the middle of a connection (then the viewer said {heard} bytes more)")
over(port, mine)

bell, nothing = b"\2", bytes(4)                                 # nothing: a new picture without a change. The viewer asks for the next one, 10 bytes
port, mine, theirs = login(60000)
unreachable(port, theirs)
time.sleep(0.2)
tcp(port, mine, theirs, PUSH | ACK, bell)
say(taken(port, mine + 1), "\"unreachable\" from the network does not end a connection that works")
over(port, mine + 1)
port, seq, _ = attempt()
unreachable(port, seq)
say(next((p for p, _, flags, _, _ in segments(4) if flags == SYN), port) != port, "but it ends an attempt to connect: the next thing is a new one")

port, mine, theirs = login(60000)
for i in range(100, 130):                                       # it has to forget somebody, us
    echo(1, source=ip(f"10.0.2.{i}"))
for _ in frames(3):
    pass
address = here.popitem()
tcp(port, mine, theirs, PUSH | ACK, bell)
asked = sum(f[12:14] == b"\x08\x06" and f[38:42] == MY_IP for f in frames(3))      # who has 10.0.2.77? Nobody says anything
here.update([address])
tcp(port, mine + 1, theirs, PUSH | ACK, bell)
say(asked > 2 and taken(port, mine + 2, 4), f"{asked} ARP questions without an answer do not end a connection")
over(port, mine + 2)

port, mine, theirs = login(60000)                               # what the viewer says gets lost, five times 10 bytes
for i in range(5):
    tcp(port, mine, theirs, PUSH | ACK, nothing)
    mine += 4
said(port, theirs + 40)
first, _ = said(port, theirs, 5)
tcp(port, mine, theirs + 10, ACK)
second, _ = said(port, theirs + 10, 5)                          # and this one once more
later, _ = said(port, theirs + 10, 5)
say(first < 3 and second < 0.6, f"5 segments of the viewer are lost: the first comes again after {first:.1f} s, and the second {second:.1f} s after its receipt")
say(later < 2.6, f"lost again: it comes {later:.1f} s later, the time after one loss and not after two")
over(port, mine)

port, mine, theirs = login(60000)                               # nothing gets lost, but each receipt comes 1.3 s after its segment
begin, seen, again, late, end = theirs, set(), [0] * 9, [], time.time() + 20
for i in range(3):
    tcp(port, mine, theirs, PUSH | ACK, nothing * 6)            # it asks six times
    mine += 24
    while (theirs < begin + 60 * (i + 1) or i == 2 and late) and time.time() < end:
        for p, seq, _, data, _ in segments(0.02):
            if p == port and data:
                again[(seq - begin & 0xffffffff) // 60] += seq in seen
                seen.add(seq)
                late.append((time.time() + 1.3, seq, len(data)))
        while late and late[0][0] < time.time():
            _, seq, n = late.pop(0)
            theirs += n * (seq == theirs & 0xffffffff)
            tcp(port, mine, theirs, ACK)
say(theirs >= begin + 180 and not any(again[1:]),
    f"a slow network that loses nothing: of 6 segments at a time the viewer says {again[0]}, then {again[1]}, then {again[2]} once more")
over(port, mine)

port, mine, theirs = login(60000)
tcp(port, mine, theirs, PUSH | ACK, nothing)
_, whole = said(port, theirs)
tcp(port, mine + 4, theirs + 3, ACK)
_, rest = said(port, theirs + 3)
say(len(whole) == 10 and rest == whole[3:], f"3 of {len(whole)} bytes have arrived: the viewer says {rest.hex() or 'nothing'} again, after {whole.hex()}")
over(port, mine + 4)

port, mine, theirs = login(60000)                               # clipboards of different sizes, with text that no message begins with
words, good = b"".join(b"\3\0\0\0" + struct.pack(">I", i % 7) + b"\xff" * (i % 7) for i in range(80)), []
for *pieces, end in (((0, 100), (200, 300), (50, 250), 300), ((400, 500), (300, 450), 500), ((600, 700), (550, 650), (500, 600), 700),
                     ((700, len(words)), len(words))):
    for a, b in pieces:
        tcp(port, mine + a, theirs, PUSH | ACK, words[a:b])
    good.append(taken(port, mine + end))
mine += len(words)
tcp(port, mine, theirs, PUSH | ACK, nothing)
say(all(good) and len(said(port, theirs)[1]) == 10, "segments that come again with other borders, and overlap: "
    f"{sum(good)} of {len(good)} times the viewer has all of it at once, and understands it")
over(port, mine + 4)

port, seq, _ = attempt()
tcp(port, 1000, seq + 1, SYN | PUSH | ACK, b"RFB 003.008\n")
_, heard = said(port, seq + 1)
say(heard == b"RFB 003.008\n", f"a server that says its version together with its SYN: the viewer says {heard.decode(errors='replace').strip() or 'nothing'}")
over(port, 1013)

port, mine, theirs = login()                                    # the viewer hangs up, but this server does not take what it still has to say
mine, theirs = talk(port, mine, theirs, b"\xff", 0, window=0)
for _ in frames(7):
    pass
tcp(port, mine, theirs, ACK, window=0)
flags = [flags for p, _, flags, _, _ in segments(1) if p == port]
say(flags and flags[0] & RST, "7 s after the viewer has hung up nothing is left of that connection, even if the server never reads")

for what, more in (("a server that wants to connect itself, and says nothing more", True),
                   ("the same, and it does not even finish that", False)):
    port, seq, _ = attempt()
    tcp(port, 1000, 0, SYN)
    if more:
        time.sleep(0.2)
        tcp(port, 1001, seq + 1, ACK)
    start = time.time()
    again = next((True for p, _, flags, _, _ in segments(40) if flags == SYN and p != port), False)
    say(again, f"{what}: " + (f"the viewer tries again after {time.time() - start:.0f} s" if again else "the viewer waits for ever"))
    if not again:
        raise SystemExit                                        # nothing more to try with this one

for what, told in (("the server gets another network card, and says so", True), ("the same, and it does not say so", False)):
    port, seq, _ = attempt()
    tcp(port, 0, seq + 1, RST | ACK)
    mac = ME[:5] + bytes([mac[5] + 1])
    if told:
        arp(1, MY_IP, ALL)
    start, to = time.time(), None
    while to != mac and time.time() < start + 40:
        port, seq, to = attempt()
    say(to == mac, f"{what}: " + (f"found after {time.time() - start:.0f} s" if to == mac else "not found any more"))
survives("after all of that")
