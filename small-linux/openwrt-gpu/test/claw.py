#!/usr/bin/env python3
"""claw-linux with the orb of the chip, in the emulated Pi, which has no such chip: does the orb on the cores take over? After ../claw-linux/test/alone.py claw-chip..., which leaves the Pi on.
With CLAW_LINUX_WORK and BROWSER_LINUX_NAME as there. What the chip itself draws: test/virtual.sh"""
import importlib.machinery, importlib.util, pathlib, sys, time
LINUX = pathlib.Path(__file__).resolve().parents[2] / "claw-linux"; sys.dont_write_bytecode = True
l = importlib.machinery.SourceFileLoader("claw_run", str(LINUX / "run")); r = importlib.util.module_from_spec(importlib.util.spec_from_loader("claw_run", l)); l.exec_module(r)
sh, bad = r.shell, 0


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True); return good


def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if x := f(): return x
        time.sleep(1)


log = lambda: sh("dmesg | grep CHIP")
orb = lambda: [x for x in sh("ps").splitlines() if "/usr/bin/orb-cores" in x and "grep" not in x]
tell("no graphics chip, the monitor is: BCM2708" in log(), f"it says who has the monitor: {log().strip()[-70:]}")
tell("driver" not in log() and "does not open" not in log(), "all drivers are in, and the packed part is open")
places = [f"/{x}" for x in sh("cat /etc/more").split()]; tell(len(places) == 3 and all(int(sh(f"wc -c < {p}")) > 1000000 for p in places) and "not in its place" not in log(), f"the packed programs are in their places: {places}")
tell(len(orb()) == 1, "one orb, on the cores"); was = orb()[0].split()[0]
sh(f"touch /etc/chip.there; kill {was}")                       # as if there were a chip, and then it does not draw
tell(until(lambda: "has ended with 3" in log(), 60), "the orb of the chip is tried, says why not, and ends")
print("    ", [x[x.find("orb:"):] for x in sh("dmesg | grep 'orb: the chip'").splitlines()][-1:])
tell(until(lambda: len(orb()) == 1 and orb()[0].split()[0] != was, 30), "the one on the cores has its place back")
tell(not [m for m in sh("cat /proc/mounts").splitlines() if " /openwrt/" in m], "and nothing is left open behind it")
sh("rm /etc/chip.there"); print(f"{bad} BAD"); sys.exit(bad > 0)
