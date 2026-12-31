#!/usr/bin/env python3
"""What the graphics chip needs out of OpenWrt's root, and nothing else, as one packed file system: chip.py ROOT GLOW NEW-FOLDER
glow, the part of Mesa that libgbm opens by its name, every library that one of them asks for, and Mesa's list of exceptions."""
import pathlib, re, shutil, subprocess, sys

root, glow, to = (pathlib.Path(a).resolve() for a in sys.argv[1:4])
BY_NAME = ["usr/lib/gbm/dri_gbm.so"]                           # nobody asks for it in his list of libraries


def real(p):                                                   # links are meant inside of that root, not of ours
    while p.is_symlink():
        l = p.readlink(); p = root / str(l).lstrip("/") if l.is_absolute() else p.parent / l
    p = p.resolve()
    if not p.is_relative_to(root) or not p.is_file(): sys.exit(f"chip.py: {p} is not a file in the root")
    return p


def wants(p): return re.findall(r"\(NEEDED\).*\[(.+?)\]", subprocess.run(["readelf", "-dW", p], check=True, stdout=subprocess.PIPE, text=True).stdout)


take, look = {"usr/bin/glow": glow}, [glow]
for n in BY_NAME: take[n] = real(root / n); look.append(take[n])
while look:
    for name in wants(look.pop()):
        at = next((d + name for d in ("lib/", "usr/lib/") if (root / d / name).exists() or (root / d / name).is_symlink()), None)
        if not at: sys.exit(f"chip.py: nobody has {name}")
        if at not in take: take[at] = real(root / at); look.append(take[at])
loader = "lib/ld-musl-aarch64.so.1"; take[loader] = real(root / loader)          # the same file as libc.so: packed only once
for p in sorted((root / "usr/share/drirc.d").glob("*")): take[str(p.relative_to(root))] = real(p)
for name, p in take.items(): (to / name).parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(p, to / name); (to / name).chmod(0o755 if "drirc" not in name else 0o644)
print(f"chip: {len(take)} files, {sum(p.stat().st_size for p in set(take.values())) / 1e6:.1f} MB unpacked")
