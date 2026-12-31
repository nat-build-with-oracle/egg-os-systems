#!/usr/bin/env python3
"""A Pi without a HAT: the terminal has all of the monitor, nobody listens, and nothing begins again and again. A Pi of its own, after ./build root:   test/no-hat.py"""
import importlib.util, os, pathlib, sys, time
os.environ.setdefault("BROWSER_LINUX_NAME", "browser-claw-no-hat")
s = importlib.util.spec_from_file_location("hat", pathlib.Path(__file__).with_name("hat.py")); h = importlib.util.module_from_spec(s); s.loader.exec_module(h)
r = h.r; bad = 0


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", f"no HAT: {what}", flush=True)


def main():
    r.rm(); r.new(); (r.RUN / "no-hat").touch(); r.power(True); r.plug(); sh = r.shell
    tell(h.until(lambda: "HAT are through" in h.awake(), 240) and "the HAT is not there" in sh("dmesg | grep HAT"), "the start says so")
    tell(h.until(lambda: "nobody listens" in sh("dmesg | grep TALK"), 60), "and that nobody listens"); time.sleep(10)
    log = sh("dmesg | grep -E 'TALK|TERM|hat:|orb'"); tell(log.count("TALK") == 1 and "hat:" not in log and "orb" not in log, "once, and not again and again")
    tell("1280x720, 128 columns" in log, f"the terminal has all of the monitor: {[l for l in log.splitlines() if 'TERM' in l]}")
    tell(not sh("ps -o args | grep -E '[/]usr/bin/(hat|listen|orb)'").strip(), "neither hat nor listen nor orb runs")
    r.power(False); print(f"{bad} BAD", flush=True); return bad > 0


if __name__ == "__main__": sys.exit(main())
