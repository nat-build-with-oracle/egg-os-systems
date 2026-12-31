#!/usr/bin/env python3
"""Hears what a claw-linux says of its start: the kernel's log and its own steps, of this run and of the last one before it. Each run becomes a file, and each line of ours a line here.

  hear.py FOLDER [--listen ADDRESS] [--port 6483] [--only ADDRESS-OF-THE-PI]

The Pi sends to the address of "server" in its boot.txt, UDP. It is a log and no more: whoever is in the network can read it, or send something else here. Nothing of it is ever run."""
import argparse, ipaddress, pathlib, re, socket, sys, time
a = argparse.ArgumentParser(usage=__doc__)
a.add_argument("folder", type=pathlib.Path); a.add_argument("--listen", default=""); a.add_argument("--port", type=int, default=6483); a.add_argument("--only", action="append", default=[]); a = a.parse_args()
a.folder.mkdir(parents=True, exist_ok=True)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind((a.listen, a.port)); runs = {}
print(f"listens on UDP {a.port}", flush=True)
while True:
    p, (who, _) = s.recvfrom(2048)
    m = re.match(rb"claw-linux log 1 ([0-9a-f]{8}) (\d{1,9}) (\d{1,6})\n", p)
    if not m or (a.only and who not in a.only) or int(m[3]) > 512 << 10 or (len(runs) > 200 and (who, m[1]) not in runs): continue
    name = a.folder / f"{ipaddress.ip_address(who)}-run-{int(m[2])}-{m[1].decode()}.log".replace(":", "_")
    r = runs.setdefault((who, m[1]), {"parts": {}, "said": 0}); new = int(m[3]) not in r["parts"]; r["parts"][int(m[3])] = re.sub(rb"[^\n -~\x80-\xff]", b"?", p[m.end():])
    if not new: continue
    whole, at = b"", 0
    for begin, part in sorted(r["parts"].items()):
        if begin > at: whole += f"\n==== {begin - at} bytes did not arrive ====\n".encode()
        whole += part[max(0, at - begin):]; at = max(at, begin + len(part))
    name.write_bytes(whole)
    ours = [l for l in whole.split(b"\n")[:-1] if b"] claw: " in l]
    for l in ours[r["said"]:]: print(f"{time.strftime('%H:%M:%S')} run {int(m[2])} {l.decode(errors='replace')}", flush=True)
    r["said"] = max(r["said"], len(ours))
