#!/usr/bin/env python3
"""Does the Pi come back by itself? In the emulator, with a package of ./build pack --emulator --name NAME --try 120.
  test/watch.py NAME          three emulated Pis at once, one for each case
  test/watch.py NAME CASE     hangs: the keeper stands still, the watchdog has to bite | ends: the trial is over | killed: procd starts the keeper again"""
import importlib.machinery, importlib.util, os, pathlib, re, subprocess, sys, time
HERE = pathlib.Path(__file__).resolve().parent.parent; CASES = ("hangs", "ends", "killed"); LOADER = "net-boot-pi v26"; KEEPER = "$(ps | grep '[u]sr/bin/keeper' | awk '{print $1}')"


def main(system, case):
    os.environ.update(BROWSER_LINUX_NAME=f"browser-claw-ow-{case}", CLAW_LINUX_WORK=str(HERE / ".work")); sys.dont_write_bytecode = True
    l = importlib.machinery.SourceFileLoader("claw_run", str(HERE.parent / "claw-linux/run")); r = importlib.util.module_from_spec(importlib.util.spec_from_loader("claw_run", l)); l.exec_module(r); bad = 0

    def tell(good, what):
        nonlocal bad; bad += not good; print("ok  " if good else "BAD ", f"{case}: {what}", flush=True)

    def until(what, seconds):
        end = time.time() + seconds
        while time.time() < end:
            if what(): return True
            time.sleep(0.5)
        return False
    r.new(system=system, settings=None, old=True); r.power(True); r.plug()                    # the loader that is on the card of the board
    tell(until(lambda: "TRIAL: restarts 120 s" in r.serial() and "STATE:" in r.serial(), 150), "OpenWrt is on trial, for 120 s")
    held = r.shell(f"for p in {KEEPER}; do ls -l /proc/$p/fd; done | grep -c watchdog; ls -l /proc/1/fd | grep -c watchdog; true").split(); tell(len(held) == 2 and int(held[0]) > 0 and held[1] == "0", f"the keeper holds the watchdog, procd does not: {held}")
    mark = len(r.serial()); t = time.time(); new = lambda: r.serial()[mark:]; over = lambda: "RESTART: the trial" in new()
    if case == "hangs":
        r.shell(f"kill -STOP {KEEPER}"); back = until(lambda: LOADER in new(), 80); tell(back and not over(), f"the loader is back after {time.time() - t:.0f} s, and not because the trial was over")
    elif case == "ends":
        back = until(lambda: LOADER in new(), 240); s = re.findall(r"\[ *(\d+)\.\d+\] RESTART: the trial", new()); tell(back and bool(s) and 120 <= int(s[-1]) <= 125, f"the trial ends by itself at {s[-1:]} s of the clock of Linux, and the loader is back")
    else:
        n = r.serial().count("asks the card"); r.shell(f"kill -9 {KEEPER}"); tell(until(lambda: new().count("asks the card") >= 1, 40), f"killed, the keeper is started again after {time.time() - t:.0f} s")
        time.sleep(25); tell(LOADER not in new(), "25 s later the Pi still runs: the new one feeds the watchdog")
        tell(until(lambda: LOADER in new(), 200) and "RESTART: the trial" in new(), "and the trial still ends")
    tell("Kernel panic" not in r.serial(), "no panic"); subprocess.run(["docker", "stop", "-t", "2", os.environ["BROWSER_LINUX_NAME"]], capture_output=True); print(f"{case}: {bad} BAD"); return bad


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[2] in CASES: sys.exit(1 if main(*sys.argv[1:]) else 0)
    if len(sys.argv) != 2: sys.exit(__doc__)
    runs = [subprocess.Popen([sys.executable, "-B", __file__, sys.argv[1], c]) for c in CASES]; sys.exit(1 if any([p.wait() for p in runs]) else 0)
