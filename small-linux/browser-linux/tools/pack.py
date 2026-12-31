#!/usr/bin/env python3
"""In the tool box: this system for the server of net-boot-pi, in /work/serve/browser-linux: its three pieces and the plan, signed with /keys/key.pem if asked to.
  pack.py [--emulator] [--name NAME] [--token-sha256 HEX] [--sign]        for the emulated Pi, in which half of the power controller and the usual serial port are missing"""
import gzip, hashlib, pathlib, re, shutil, subprocess, sys

import argparse
a = argparse.ArgumentParser(usage=__doc__); a.add_argument("--sign", action="store_true"); a.add_argument("--emulator", action="store_true"); a.add_argument("--name", default="browser-linux"); a.add_argument("--token-sha256", default=""); a = a.parse_args()
emulator = a.emulator
if not re.fullmatch(r"[A-Za-z0-9_-]{1,24}", a.name) or not re.fullmatch(r"([0-9a-f]{64})?", a.token_sha256): sys.exit(__doc__)
get, to, key = pathlib.Path("/work/get"), pathlib.Path("/work/serve", a.name), pathlib.Path("/keys/key.pem")
def run(*c): return subprocess.run([str(x) for x in c], check=True, stdout=subprocess.PIPE).stdout
tree = pathlib.Path("/tmp/tree.dtb"); shutil.copy(get / "bcm2710-rpi-3-b-plus.dtb", tree)
run("fdtput", "-t", "s", tree, "/chosen", "bootargs", " " * 1300)              # room: the loader writes the words into it, and where the root is
for end in ("start", "end"): run("fdtput", "-t", "x", tree, "/chosen", f"linux,initrd-{end}", "0")
# The page with the loader's note, so that a restart that somebody wants is not taken for a failure. As in net-boot-pi's tools/linux.py
cells = {w: int(run("fdtget", tree, "/reserved-memory", f"#{w}-cells")) for w in ("address", "size")}
page = "/reserved-memory/net-boot@61000"; run("fdtput", "-c", tree, page); run("fdtput", tree, page, "no-map")
run("fdtput", "-t", "x", tree, page, "reg", *["0"] * (cells["address"] - 1), "61000", *["0"] * (cells["size"] - 1), "1000")
words = pathlib.Path("/lab/card/cmdline.txt").read_text().strip()
if emulator:
    pm = run("fdtget", tree, "/__symbols__", "pm").decode().strip(); reg = run("fdtget", "-t", "x", tree, pm, "reg").decode().split()
    run("fdtput", "-t", "x", tree, pm, "reg", *reg[:2]); run("fdtput", "-t", "s", tree, pm, "reg-names", "pm")
    run("fdtput", "-t", "s", tree, "/soc/serial@7e201000/bluetooth", "status", "disabled")
    words = words.replace("console=ttyS0,115200 8250.nr_uarts=1", "console=ttyAMA1,115200 dwc_otg.fiq_enable=0 dwc_otg.fiq_fsm_enable=0 dwc_otg.lpm_enable=0")
if a.token_sha256: words += f" browser.token_sha256={a.token_sha256}"       # everybody in the network can read this. It does not lead back to the token
pieces = {"kernel": gzip.decompress((get / "kernel8.img").read_bytes()), "tree": tree.read_bytes(), "root": pathlib.Path("/work/out/root.gz").read_bytes()}
plan = f"net-boot-pi 1\nsystem {a.name}\nkind linux\nwatchdog on\n" + "".join(f"{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n" for p, b in pieces.items()) + f"words {words}\n"
to.mkdir(parents=True, exist_ok=True)
for p, b in pieces.items(): (to / p).write_bytes(b)
(to / "plan").write_text(plan)
if a.sign: plan += "signature " + run("openssl", "pkeyutl", "-sign", "-rawin", "-inkey", key, "-in", to / "plan").hex() + "\n"; (to / "plan").write_text(plan)
print(plan, end=""); print("signed" if a.sign else "NOT signed")
