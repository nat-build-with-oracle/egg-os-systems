#!/usr/bin/env python3
"""In the tool box: which files the emulated Wi-Fi chip has to expect, as options for QEMU. Without them it also starts with a damaged file, and a real chip does not."""
import hashlib, pathlib

FILES = {k: f"brcmfmac43455-sdio.{e}" for k, e in (("firmware", "bin"), ("settings", "txt"), ("clm", "clm_blob"))}


def as_sent(kind, data):
    """How the chip tells what has arrived of a file: name, length, SHA-256. The driver fills each up with zeros; of the settings it sends
    the lines without comments, a zero behind each of them and one more at the end."""
    if kind == "settings":
        lines = [l.split(b"#")[0] for l in data.replace(b"\r", b"").split(b"\n")]
        data = b"".join(l + b"\0" for l in lines if l) + b"\0"
    data += bytes(-len(data) % (8 if kind == "clm" else 4))
    return f"{kind}:{len(data)}:{hashlib.sha256(data).hexdigest()}"


def digests(folder="/opt/wifi"):
    return {k: as_sent(k, pathlib.Path(folder, f).read_bytes()).split(":")[2] for k, f in FILES.items()}


if __name__ == "__main__":
    for kind, digest in digests().items():
        print(f"-global\nbcm43455.{kind}-sha256={digest}")
