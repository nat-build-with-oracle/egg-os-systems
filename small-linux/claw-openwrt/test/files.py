#!/usr/bin/env python3
"""A package, file by file, before a board gets it:  test/files.py PACKAGE-FOLDER BASE.gz...
BASE.gz: the root of claw-linux that is in it. The programs have to be those, byte for byte, those of OpenWrt the ones of .work/openwrt, the drivers and the kernel the ones of .work/kernel, the rest
is what root/ and make-root.sh bring. Whatever is changed or new and has no reason here is BAD. Needs unsquashfs"""
import base64, gzip, hashlib, pathlib, re, stat, subprocess, sys, tempfile
HERE = pathlib.Path(__file__).resolve().parent.parent; W = HERE / ".work"; bad = 0
sha = lambda b: hashlib.sha256(b).hexdigest()


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", what)


def files(name):                                               # several archives may lie behind each other; the later one wins, as in the kernel
    d = subprocess.run(["zstd", "-dc", name], check=True, stdout=subprocess.PIPE).stdout; at, out = 0, {}
    while at < len(d):
        if d[at:at + 1] == b"\0": at += 1; continue
        if d[at:at + 6] != b"070701": sys.exit(f"{name}: no archive at {at}")
        mode, size, n = int(d[at + 14:at + 22], 16), int(d[at + 54:at + 62], 16), int(d[at + 94:at + 102], 16)
        path = d[at + 110:at + 109 + n].decode(); at = (at + 110 + n + 3) & ~3
        if path != "TRAILER!!!": out.pop(path, None); out[path] = (mode, d[at:at + size])
        at = (at + size + 3) & ~3
    return out


def main(folder, base):
    folder = pathlib.Path(folder); plan = (folder / "plan").read_text(); lines = dict(l.split(" ", 1) for l in plan.splitlines() if " " in l)
    for piece in ("kernel", "tree", "root"): d = (folder / piece).read_bytes(); tell(lines[piece] == f"{len(d)} {sha(d)}", f"{piece}: size and checksum as in the plan: {sha(d)[:16]}")
    tell((folder / "kernel").read_bytes() == (W / "kernel/Image").read_bytes(), "the kernel is the one of .work/kernel")
    new, old = files(folder / "root"), files(base); links = lambda m: stat.S_ISLNK(m); regular = lambda m: stat.S_ISREG(m)
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t); (t / "more.sq").write_bytes(new["more.sq"][1]); subprocess.run(["unsquashfs", "-q", "-n", "-d", t / "more", t / "more.sq"], check=True, stdout=subprocess.DEVNULL)
        packed = {str(p.relative_to(t / "more")): p.read_bytes() for p in (t / "more").rglob("*") if p.is_file()}
    names = new["etc/more"][1].decode().split(); tell(set(names) == set(packed) and all(new[n][1] == b"" for n in names), f"{len(names)} large files: each one in the pack, and an empty file in its place")
    real = {n: d for n, (m, d) in new.items() if regular(m)}; real.update(packed); known = set(names) | {"more.sq", "etc/more"}
    # claw-linux
    at = lambda n: "usr/lib/claw/busybox" if n == "bin/busybox" else re.sub(r"^lib/(lib[^/]*)$", r"lib/aarch64-linux-gnu/\1", n) if re.match(r"lib/lib[^/]*\.so", n) else "usr/bin/orb-cores" if n == "usr/bin/orb" else n
    ours = {n: d for n, (m, d) in old.items() if regular(m) and not n.startswith(("lib/modules/", "etc/", "sbin/")) and n not in ("init", "unpacked")}; gone = [n for n in ours if at(n) not in real]
    changed = [n for n in ours if at(n) in real and real[at(n)] != ours[n] and n != "lib/firmware/regulatory.db"]; known |= {at(n) for n in ours}
    tell(not gone and not changed, f"{len(ours)} files of claw-linux, byte for byte: gone {gone[:5]}, changed {changed[:5]}"); tell(new["unpacked"][1] == old["unpacked"][1] and list(new)[-1] == "unpacked", f"the last file says that all was unpacked: {new['unpacked'][1].decode().strip()}")
    # OpenWrt
    wrt = {str(p.relative_to(W / "openwrt")): p.read_bytes() for p in (W / "openwrt").rglob("*") if p.is_file() and not p.is_symlink() and "lib/modules/" not in str(p)}; mine = {str(p.relative_to(HERE / "root")): p.read_bytes() for p in (HERE / "root").rglob("*") if p.is_file()}
    away = [n for n in wrt if n not in real and not n.startswith(("lib/modules/", "etc/modules.d/", "etc/modules-boot.d/", "www/", "usr/share/wayland-protocols/"))]; merged = {"etc/passwd", "etc/group", "etc/shadow", "etc/nsswitch.conf"}
    other = [n for n in wrt if n in real and real[n] != wrt[n] and n not in mine and n not in merged]; known |= set(wrt)
    never = ["etc/init.d/dropbear", "etc/uci-defaults/50-dropbear", "lib/preinit/99_10_failsafe_dropbear"]; tell(set(never) <= set(away) and "etc/ssh" in real, "none of OpenWrt's own ways to start dropbear"); away = [n for n in away if n not in [*never, "etc/profile.d/apk-cheatsheet.sh"]]
    tell(not away, f"{len(wrt)} files of OpenWrt: gone {away[:5]}"); tell(set(other) <= {"lib/firmware/regulatory.db"}, f"changed, but for root/ and the accounts: {other[:6]}")
    tell(all(real.get(n) == d for n, d in mine.items() if n != "usr/bin/orb" or "usr/bin/orb-chip" in real), f"{len(mine)} files of root/, as in git"); known |= set(mine)
    drivers = {f"lib/modules/{(W / 'kernel/version').read_text().strip()}/{p.name}": p.read_bytes() for p in (W / "kernel/modules").glob("*.ko")}
    tell({n: d for n, d in real.items() if n.startswith("lib/modules/")} == drivers, f"{len(drivers)} drivers, those of this kernel"); known |= set(drivers)
    made = {"usr/bin/orb-chip", "usr/share/orb.frag", "etc/dhcp", "etc/claw.txt", "unpacked", "usr/bin/visitors", "etc/dropbear/authorized_keys"} | merged; rest = sorted(set(real) - known - made); tell(not rest, f"nothing else is in it: {rest[:8]}")
    if "video=HDMI" in lines["words"]: tell(re.search(r" video=HDMI-A-1:\d+x\d+-32@\d+D( |$)", lines["words"]), "the chip has the monitor, and the words ask for 32 bits: vc4 takes 16 by itself, and then term, recorder and orb find no screen")
    # what must never be in it. The words BEGIN PRIVATE KEY alone are in every program that can read such a file: a key is what stands behind them
    text = b"\n".join([*real.values(), plan.encode()]); found = [w for w in (rb"-----BEGIN [A-Z ]*PRIVATE KEY-----\s+(?:[A-Za-z0-9+/=]{16,}\s*){2,}", rb"\bsk-[A-Za-z0-9]{20}", rb"\b[0-9a-f]{32}\.[A-Za-z0-9]{16}\b", rb"(?i)wifi_password *= *\S", rb"ghp_[A-Za-z0-9]{30}") if (m := re.search(w, text))]
    tell(not found, f"no private key, no key of a model, no password of a Wi-Fi: {found}"); there = [n for n in real if re.search(r"(^|/)(model\.key|claw\.key|key\.pem|boot\.txt|id_[a-z0-9]+|dropbear_[a-z0-9_]*key)$", n)]; tell(not there, f"no file with such a name: {there}")
    print("     its settings: " + " | ".join(real.get("etc/claw.txt", b"none, they are on the card").decode().split("\n")))
    keys = [l.split() for l in real.get("etc/dropbear/authorized_keys", b"").decode().splitlines()]; tell(all(len(k) == 3 and k[0] == "no-port-forwarding,no-agent-forwarding,no-X11-forwarding" and k[1] == "ssh-ed25519" for k in keys), f"{len(keys)} public keys for SSH, and nothing may be passed on: " + (" ".join("SHA256:" + base64.b64encode(hashlib.sha256(base64.b64decode(k[2])).digest()).decode().rstrip("=") for k in keys) or "so nobody listens"))
    tell(re.search(rb"(?m)^root:\*:", real["etc/shadow"]), "no password opens root")
    start = sorted(n for n in new if n.startswith("etc/rc.d/")); print("     procd starts: " + " ".join(n[9:] for n in start)); tell(new["etc/rc.d/S10claw"] and not [n for n in start if re.search("dropbear|uhttpd|telnet|network|dnsmasq|firewall", n)], "no service of OpenWrt that listens")
    tell(not [n for n, (m, d) in new.items() if regular(m) and m & 0o6000], "no program with the rights of another one; rc gives them to cage at the start"); print("     " + ("signed" if "signature" in plan else "not signed yet") + "; " + lines["words"]); print(f"{bad} BAD"); return bad


if __name__ == "__main__": sys.exit(1 if len(sys.argv) != 3 or main(*sys.argv[1:]) else 0)
