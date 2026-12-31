#!/usr/bin/env python3
"""In the room of the emulated Pi, as root: a line for each packet that the Pi sends: when, what kind, to which port, and how many bytes of data."""
import socket, time
wire = socket.socket(socket.AF_PACKET, socket.SOCK_DGRAM, socket.htons(3)); wire.bind(("tap0", 3))
while True:
    p, (_, kind, way, *_) = wire.recvfrom(4096)
    if way == socket.PACKET_OUTGOING: continue
    if kind != 0x800: print(f"{time.time():.3f}", {0x806: "arp", 0x86dd: "ipv6"}.get(kind, hex(kind)), 0, len(p), flush=True); continue
    at = (p[0] & 15) * 4; all_ = int.from_bytes(p[2:4], "big"); name = {6: "tcp", 17: "udp", 1: "icmp", 2: "igmp"}.get(p[9], str(p[9]))
    head = (p[at + 12] >> 4) * 4 if name == "tcp" else 8
    print(f"{time.time():.3f}", name, int.from_bytes(p[at + 2:at + 4], "big") if name in ("tcp", "udp") else 0, all_ - at - head, flush=True)
