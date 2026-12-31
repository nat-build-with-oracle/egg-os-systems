#!/usr/bin/env python3
"""Is every file of claw-linux the same in the package with the chip? test/files.py BASE.gz PACKAGE.gz: only what with-claw.sh changes on purpose may differ. Reads the archives, unpacks nothing.
Once a letter inside of busybox was changed by a script that meant the name of another file, and every start in the emulator was green"""
import hashlib, subprocess, sys


def files(name):                                               # several archives may lie behind each other; the later one wins, as in the kernel
    d = subprocess.run(["zstd", "-dc", name], check=True, stdout=subprocess.PIPE).stdout; at, out = 0, {}
    while at < len(d):
        if d[at:at + 1] == b"\0": at += 1; continue
        if d[at:at + 6] != b"070701": sys.exit(f"{name}: no archive at {at}")
        mode, size, n = int(d[at + 14:at + 22], 16), int(d[at + 54:at + 62], 16), int(d[at + 94:at + 102], 16)
        path = d[at + 110:at + 109 + n].decode(); at = (at + 110 + n + 3) & ~3
        if path != "TRAILER!!!": out[path] = (oct(mode), hashlib.sha256(d[at:at + size]).hexdigest(), size)
        at = (at + size + 3) & ~3
    return out


old, new = files(sys.argv[1]), files(sys.argv[2]); packed = {"usr/bin/thclaws-cli", "usr/bin/herdr", "lib/libonnxruntime.so.1"}
wanted = packed | {"etc/inittab", "etc/hat", "usr/bin/orb"}
bad = [f"gone: {p}" for p in old if p not in new] + [f"changed: {p}" for p in old if p in new and old[p] != new[p] and p not in wanted and not old[p][0].startswith("0o4")]
bad += [f"not empty: {p}" for p in packed if p in new and new[p][2]] + ([] if new["usr/bin/orb-cores"] == old["usr/bin/orb"] else ["changed: usr/bin/orb-cores"]) + ([] if list(new)[-1] == "unpacked" else ["unpacked is not the last one"])
print("\n".join("BAD  " + b for b in bad) or f"ok   {len(old)} files of claw-linux, all there and the same, but for {len(wanted & set(old))} on purpose; {len(set(new) - set(old))} are new"); sys.exit(bool(bad))
