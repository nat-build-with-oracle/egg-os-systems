#!/usr/bin/env python3
"""In the emulated Pi of claw-linux, which has no graphics chip: does this system start from the network, does OpenWrt's root work in it, does the driver load, does a trial end by itself,
and does nobody stand still because there is nothing to draw with? What the chip can do, only the board knows.   test/start.py [trial]   (after ./build, which packs for the emulator)"""
import importlib.machinery, importlib.util, os, pathlib, sys, time
HERE = pathlib.Path(__file__).resolve().parents[1]; LINUX = HERE.parent / "claw-linux"
os.environ.setdefault("BROWSER_LINUX_NAME", "browser-openwrt-gpu"); os.environ["CLAW_LINUX_WORK"] = str(HERE / ".work"); sys.dont_write_bytecode = True
l = importlib.machinery.SourceFileLoader("claw_run", str(LINUX / "run")); r = importlib.util.module_from_spec(importlib.util.spec_from_loader("claw_run", l)); l.exec_module(r)
bad = 0


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True); return good


def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if x := f(): return x
        except (TimeoutError, OSError): pass
        time.sleep(1)


def main():
    r.rm(); r.new(system="openwrt-gpu"); r.power(True); r.plug(); sh = r.shell
    if not tell(until(lambda: "GLOW:" in r.serial(), 300), "it starts from the network, and comes to the graphics chip"): print(r.serial()[-3000:]); return
    log = sh("dmesg | grep claw:"); tell("NOT ALL" not in log and "driver vc4" in log, "all of it is there, and the driver has been loaded")
    tell(not [x for x in log.splitlines() if "driver" in x and "insmod" in x], f"without a complaint: {[x for x in log.splitlines() if 'insmod' in x]}")
    tell("vc4" in sh("cut -d' ' -f1 /proc/modules"), "it is in the kernel")
    said = sh("cd /openwrt && sha256sum -c /etc/chip.sums 2>&1"); many = len(said.split("\n"))
    tell(many > 15 and all(x.endswith(": OK") for x in said.strip().split("\n")), f"the packed part opens, and each of its {many} files is right to the last byte")
    print("     memory with all of it read:", sh("free -m | grep Mem"))
    said = sh("chroot /openwrt /usr/bin/glow cube 3"); tell("no monitor" in said, f"glow finds all its libraries, and says what is missing here: {said.strip()[-90:]}")
    tell(until(lambda: "no graphics chip" in sh("dmesg | grep GLOW"), 90), "without a chip it says so and stops")
    print("     who waits:", [l.split("GLOW: ")[1] for l in sh("dmesg | grep 'GLOW: waits'").splitlines()])
    tell(all(m in sh("cut -d' ' -f1 /proc/modules").split() for m in ("i2c_bcm2835", "snd_soc_hdmi_codec")), "the two drivers are there that vc4 waits for without a word")
    r.unplug(); r.plug()                                       # a gap of QEMU: after the loader Linux sees the adapter only so. See the README of claw-linux
    tell(until(lambda: "10.0.5.15" in sh("cat /run/address"), 60), "it has an address")
    print("     memory:", sh("free -m | grep Mem"), sh("grep -i cma /proc/meminfo").replace("\n", " "))


def trial():                                                   # after ./build pack --emulator --name openwrt-gpu-trial --try 60
    r.rm(); r.new(system="openwrt-gpu-trial"); r.power(True); r.plug(); starts = lambda: r.serial().count("Circle 51")
    tell(until(lambda: "GLOW:" in r.serial(), 300), "on trial: it starts")
    tell(until(lambda: starts() == 2, 150), "and in time the Pi is back at the loader by itself, which asks the server again")
    print("    ", [l for l in r.serial().splitlines() if "TRIAL" in l or "RESTART" in l][-3:])


if __name__ == "__main__":
    try: trial() if "trial" in sys.argv else main()
    finally: r.rm()
    print(f"{bad} BAD"); sys.exit(bad > 0)
