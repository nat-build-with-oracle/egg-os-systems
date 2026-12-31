#!/usr/bin/env python3
"""The smallest claw-openwrt in the emulated Pi of claw-linux: does our loader start it, is it OpenWrt with procd, are the drivers of this kernel, and does nobody listen?
   test/start.py [NAME]   (after ./build pack --emulator)"""
import importlib.machinery, importlib.util, os, pathlib, re, sys, time
HERE = pathlib.Path(__file__).resolve().parents[1]; LINUX = HERE.parent / "claw-linux"
os.environ.setdefault("BROWSER_LINUX_NAME", "browser-claw-openwrt"); os.environ["CLAW_LINUX_WORK"] = str(HERE / ".work"); sys.dont_write_bytecode = True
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


def main(name):
    r.rm(); r.new(system=name); r.power(True); r.plug(); sh = r.shell
    if not tell(until(lambda: "claw: OPENWRT:" in r.serial() or "Kernel panic" in r.serial(), 240) and "Kernel panic" not in r.serial(), "our loader starts it, and it comes to our service"): print(r.serial()[-3500:]); return
    said = re.search(r"\[ *([\d.]+)\] claw: OPENWRT: (.*)", r.serial()); tell("OpenWrt 25.12.7" in said[2] and "procd is number 1," in said[2], f"after {said[1]} s: {said[2].strip()}")
    want = (HERE / ".work/kernel/version").read_text().strip(); tell(sh("uname -r") == want, f"the kernel is ours: {want}")
    tell("NOT ALL" not in r.serial(), "all of it has been unpacked")
    sh("for m in vc4 snd-soc-simple-card snd-soc-bcm2835-i2s i2c-dev; do modprobe $m; done", seconds=60)
    have = sh("cut -d' ' -f1 /proc/modules").split(); tell({"vc4", "snd_soc_simple_card", "snd_soc_bcm2835_i2s", "i2c_dev"} <= set(have), f"the drivers of the chip and of the HAT load: {len(have)} of them")
    log = sh("dmesg | grep -E 'disagrees|version magic|[Uu]nknown symbol|Oops|(^|[^A-Za-z])BUG:' | head -5"); tell(not log, f"without a complaint of the kernel {log}")
    open_ = sh("cat /proc/net/tcp /proc/net/tcp6 /proc/net/udp /proc/net/udp6 2>/dev/null | awk '$4 == \"0A\" || $4 == \"07\"' | wc -l"); tell(open_ == "0", f"nobody listens: {open_} open")
    print("     who runs:", sh("ps w | awk '$3 > 0 {$1=\"\"; $2=\"\"; $3=\"\"; $4=\"\"; print}' | sort | uniq | tr '\\n' ';'")[:400])
    print("     memory:", sh("free -m | grep Mem")); print("     limits:", sh("cat /sys/fs/cgroup/cgroup.controllers; cat /sys/kernel/security/lsm 2>/dev/null").replace("\n", " | "))


if __name__ == "__main__":
    try: main(sys.argv[1] if sys.argv[1:] else "claw-openwrt")
    finally: r.rm()
    print(f"{bad} BAD"); sys.exit(bad > 0)
