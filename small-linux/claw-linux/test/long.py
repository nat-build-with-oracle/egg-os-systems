#!/usr/bin/env python3
"""Long answers over TLS, orders by voice, 446 MB, in the emulator: how much memory stays, does the button still bring quiet, and who goes when something in the cage eats all of it?
  long.py SYSTEM long|think|five|button400|button4000|during      SYSTEM: a package with the authority of the test (./build pack --emulator --root authority), whose door is door.test
CLAW_LINUX_WORK as for ./run. "long 4000" of far.py is an answer of 4000 words, "think 4000" so many words of thinking before a short one"""
import importlib.util, os, pathlib, sys, threading, time, array, subprocess, re
LAB = pathlib.Path(__file__).resolve().parent.parent; system, what = sys.argv[1:]; WORK = pathlib.Path(os.environ.setdefault("CLAW_LINUX_WORK", str(LAB / ".work"))); bad = 0
os.environ["BROWSER_LINUX_NAME"] = "browser-claw-tls-" + what
s = importlib.util.spec_from_file_location("hat", LAB / "test/hat.py"); h = importlib.util.module_from_spec(s); s.loader.exec_module(h); r, until = h.r, h.until; sh = lambda c, t=40: r.shell(c, t)
say = lambda *a: print(what + ":", *a, flush=True); peaks = {}
def tell(good, text): globals().__setitem__("bad", bad + (not good)); print("ok  " if good else "BAD ", what + ":", text, flush=True)
PROC = r"""for p in /proc/[0-9]*; do k=$(sed -n 's/^Pss: *//p' $p/smaps_rollup); [ -n "$k" ] && echo "P $(cat $p/comm) $k $(sed -n 's/^VmHWM:[ \t]*//p' $p/status)"; done 2>/dev/null; echo "C $(cat /sys/fs/cgroup/claw/memory.current /sys/fs/cgroup/claw/memory.peak | tr '\n' ' ')"; echo "S $(cat /run/talk/show.is)" """
def sample():
    try: t = sh(PROC)
    except Exception as e: return say("no answer:", repr(e)[:80]) or ""
    for m in re.finditer(r"(?m)^P (\S+) (\d+) kB (\d+) kB", t): n = m[1]; a = peaks.get(n, (0, 0)); peaks[n] = (max(a[0], int(m[2])), max(a[1], int(m[3])))
    return t
def low(title):
    rows = [l.split() for l in sh("cat /tmp/mem; : > /tmp/mem").splitlines() if len(l.split()) == 3]
    if rows: m = min(rows, key=lambda x: int(x[1])); say(f"{title}: least {int(m[1]) >> 10} MB available at {m[0]} s, at the end {int(rows[-1][1]) >> 10}; the cage at most {max(int(x[2]) for x in rows) >> 20} MB; {len(rows)} samples")
    else: say(title, "NO SAMPLES")
is_ = lambda: sh("cat /run/talk/show.is").strip(); answers = lambda: sh("dmesg | grep TALK").count(": an answer")
def order(n, longest, speaks):
    until(lambda: is_() == "L", 100); time.sleep(1.5); a = answers(); t = threading.Thread(target=h.feed, args=("said-to-it.raw",)); t.start(); begin = time.time(); end = begin + longest
    while time.time() < end and answers() <= a: sample(); time.sleep(2)
    got = answers() > a; t.join(); tell(got, f"order {n}: an answer after {time.time() - begin:.0f} s"); end = time.time() + speaks
    while time.time() < end and "S L" not in sample(): time.sleep(2)
    low(f"order {n}")
try:
    r.rm(); key = (WORK / "prove/far/model.key").read_text().strip()
    r.new(system=system, direct=key); r.power(True); r.plug()
    until(lambda: "START: " in r.serial(), 240); until(lambda: "STATE: NO ADAPTER" in r.serial(), 90); r.unplug(); time.sleep(1); r.plug()
    say("ready", bool(until(lambda: "door: there" in sh("cat /run/state/line"), 120)), bool(until(lambda: "TALK: listening" in sh("dmesg | grep TALK"), 60)), sh("grep MemTotal /proc/meminfo; ls /sys/fs/cgroup/claw; cat /sys/fs/cgroup/claw/memory.max").replace("\n", " ")[-20:])
    sh("true; (while :; do echo \"$(cut -d' ' -f1 /proc/uptime) $(sed -n 's/^MemAvailable: *\\([0-9]*\\).*/\\1/p' /proc/meminfo) $(cat /sys/fs/cgroup/claw/memory.current)\" >> /tmp/mem; usleep 400000; done) > /dev/null 2>&1 < /dev/null &"); time.sleep(6); sample(); low("quiet")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", h.SENTENCE, "-af", "volume=-22dB,adelay=700,apad=pad_dur=2", "-ar", "48000", "-f", "s16le", "-ac", "1", r.RUN / "one.raw"], check=True, stdin=subprocess.DEVNULL)
    one = array.array("h", (r.RUN / "one.raw").read_bytes()); (r.RUN / "said-to-it.raw").write_bytes(array.array("h", (v for x in one for v in (x, x))).tobytes())
    if what in ("button400", "button4000"):
        words = what[6:]; (r.RUN / "far.mode").write_text("long " + words); until(lambda: is_() == "L", 60); t = threading.Thread(target=h.feed, args=("said-to-it.raw",)); t.start(); t.join()
        say("all sent", bool(until(lambda: "all of it sent: long " + words in (r.RUN / "far.log").read_text(), 150))); time.sleep(25); sample(); tell(is_() == "S", "it speaks"); q = lambda: sh("dmesg | grep TALK").count("TALK: quiet"); a = q(); say("before the button: answers logged", answers(), "| the page says", is_())
        r.button(True); time.sleep(.4); r.button(False); b = time.time(); ok = until(lambda: q() > a, 60); tell(ok, f"the button, while it speaks: quiet after {time.time() - b:.1f} s"); sample(); low(what)
    elif what == "during":                                     # the button while the answer still comes in
        (r.RUN / "far.mode").write_text("long 4000"); until(lambda: is_() == "L", 60); t = threading.Thread(target=h.feed, args=("said-to-it.raw",)); t.start(); t.join()
        until(lambda: is_() == "S", 60); time.sleep(5); q = lambda: re.findall(r"\[ *([0-9.]+)\] claw: TALK: quiet", sh("dmesg | grep 'TALK: quiet'")); a = len(q()); at = float(sh("cut -d' ' -f1 /proc/uptime")); r.button(True); time.sleep(.3); r.button(False)
        still = "all of it sent" not in (r.RUN / "far.log").read_text(); tell(still, "the answer was still coming in when the button was pressed"); until(lambda: len(q()) > a, 30); x = q()[a:]
        tell(x and float(x[0]) - at <= 1, f"quiet {float(x[0]) - at:.2f} s after it, by the clock of the Pi" if x else "NOT quiet within 30 s"); until(lambda: "all of it sent" in (r.RUN / "far.log").read_text(), 150); time.sleep(3); tell(is_() != "S" and len(q()) == a + len(x), "and it stays quiet for the rest of this answer: " + is_()); order(2, 200, 5)
    elif what != "five": (r.RUN / "far.mode").write_text(what + " 4000"); order(1, 290, 60)
    else:
        for n in range(1, 2): order(n, 80, 40)
        who = lambda: {n: sh(f"pidof {n}").strip() for n in ("direct", "talk", "keeper", "herdr", "hat", "orb", "term")}; before = who(); at = len(sh("dmesg").splitlines())
        as_pi = lambda c, s: sh("term --run /bin/sh -c '" + c.replace("'", "'\\''") + "'", s)
        o = as_pi("cage -p --permission-mode auto 'RUN dd if=/dev/zero of=/dev/null bs=300M count=1; echo END $?' > /tmp/limit 2>&1", 100); say("the limit, thClaws says:", " ".join(sh("cat /tmp/limit").split())[-400:]); low("the limit"); after = who(); tell(before == after, f"all others still run: {[k for k in before if before[k] != after[k]] or 'the same processes'}")
        say("events", sh("cat /sys/fs/cgroup/claw/memory.events").replace("\n", " ")); k = sh("dmesg | grep oom-kill:"); tell("CONSTRAINT_MEMCG" in k and "global_oom" not in k, "the limit of the cage held, the Pi was not out of memory"); say("kernel:", "\n".join(l[:230] for l in sh("dmesg").splitlines()[at:] if re.search(r"oom|Out of memory|Killed", l, re.I))[:1500]); order("after the limit", 80, 40)
    say("the most of each, MB (share, peak of its own): " + ", ".join(f"{n} {a >> 10}/{b >> 10}" for n, (a, b) in sorted(peaks.items(), key=lambda x: -x[1][1])[:10]))
    say("over TLS:", (r.RUN / "far.log").read_text().count("handshake: good"), "|", " ".join((r.RUN / "far.log").read_text().splitlines()[-2:])); say("bad words in the log:", sh("dmesg | grep -ciE 'oom|out of memory|killed|restart'").strip())
except Exception as e: tell(False, "stopped: " + repr(e)[-600:])
finally: r.rm()
sys.exit(bad > 0)
