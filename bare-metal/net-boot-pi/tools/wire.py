#!/usr/bin/env python3
"""In the room, as root: a line for each TCP packet that the Pi sends, also for one that tc throws away behind this: when, the Pi's port, SYN | FIN | RST | how many bytes of data."""
import socket, time

wire = socket.socket(socket.AF_PACKET, socket.SOCK_DGRAM, socket.htons(3)); wire.bind(("tap0", 3))         # 3: all kinds of packets. Those for one kind only come after tc
while True:
    p, (_, kind, way, *_) = wire.recvfrom(2048)
    if kind != 0x800 or p[9] != 6 or way == socket.PACKET_OUTGOING: continue
    at = (p[0] & 15) * 4; data = int.from_bytes(p[2:4], "big") - at - (p[at + 12] >> 4) * 4
    print(f"{time.time():.3f}", int.from_bytes(p[at:at + 2], "big"), next((name for bit, name in ((4, "RST"), (2, "SYN"), (1, "FIN")) if p[at + 13] & bit), data), flush=True)
