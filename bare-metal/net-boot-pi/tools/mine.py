#!/usr/bin/env python3
"""In the tool box: a copy of the card with other lines in its boot.txt.   mine.py [--old] [--to FILE] "server = 192.0.2.10" "key = ..."
--old: with the loader of 28 December (.work/in/old-loader.img), as the card in the Pi has it: one partition, and no line "keep", which that loader takes for a mistake"""
import hashlib, pathlib, re, shutil, subprocess, sys

lines, old, to = sys.argv[1:], False, None
if lines[:1] == ["--old"]: old = True; lines = lines[1:]
if lines[:1] == ["--to"]: to = lines[1]; lines = lines[2:]
if not lines: sys.exit(__doc__)
out = pathlib.Path("/work/out"); card, mine, file = out / "net-boot-pi.img", pathlib.Path(to) if to else out / ("net-boot-pi-old.img" if old else "net-boot-pi-mine.img"), pathlib.Path("/tmp/boot.txt")
shutil.copyfile(card, mine)
if old:
    loader = pathlib.Path("/work/in/old-loader.img"); want = pathlib.Path("/lab/tools/LOADER").read_text().splitlines()[1].split()[0]
    if not loader.is_file() or hashlib.sha256(loader.read_bytes()).hexdigest() != want: sys.exit(f"{loader} is not the one of tools/LOADER: {want}")
    subprocess.run(["mcopy", "-o", "-i", f"{mine}@@4M", loader, "::kernel8.img"], check=True)
    with mine.open("r+b") as f: f.seek(462); f.write(bytes(16)); f.truncate(64 << 20)
subprocess.run(["mcopy", "-n", "-o", "-i", f"{mine}@@4M", "::boot.txt", file], check=True)
text = file.read_bytes().decode()
if old: text = re.sub(r"(?m)^(# yes: the system stays|# from the server, each time|keep *=)[^\n]*\n", "", text)
for c in lines:
    what = c.split("=")[0].strip()
    if "=" not in c or what not in ("server", "system", "key", *([] if old else ["keep"]), "usb", "wifi_name", "wifi_password", "wifi_country"): sys.exit(f"boot.txt has no line {what!r}")
    text = re.sub(rf"(?m)^{what} *=[^\r\n]*", lambda _: c, text)
file.write_bytes(text.encode())
subprocess.run(["mcopy", "-o", "-i", f"{mine}@@4M", file, "::boot.txt"], check=True)
shown = re.sub(r"(?m)^(#.*)?\r?\n", "", text)
print(re.sub(r"(?m)^(wifi_password *= *)[^\r\n]+", r"\1(not shown)", shown), end="")
subprocess.run(["sha256sum", mine], check=True)
