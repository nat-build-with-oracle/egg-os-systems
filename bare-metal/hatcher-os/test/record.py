#!/usr/bin/env python3
"""../record with a serial adapter that is none: a pair of pseudo terminals behind a link, as /dev/serial/by-id has them. And with a broker that is none"""
import os, pathlib, pty, re, subprocess, sys, tempfile, time

record = pathlib.Path(__file__).resolve().parent.parent / "record"
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t); link = t / "adapter"; fake = t / "fake"; fake.write_text("#!/bin/sh\nprintf '0 pi/1/log 616263\\nrubbish\\n0 pi/1/log xy\\n\\n1 pi/1/log 610a62\\n'; exec sleep 20\n"); fake.chmod(0o755)

    def plug():
        us, them = pty.openpty(); new = t / "new"; new.symlink_to(os.ttyname(them)); new.rename(link); return us, them

    def out(*fds):
        link.unlink()
        for fd in fds: os.close(fd)

    def lines(name): book = t / f"book/{name}.log"; return [re.sub(r"^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} ", "", l) for l in book.read_text().splitlines()] if book.exists() else []

    def wait(what, words, name="serial"):
        end = time.time() + 10
        while time.time() < end and words not in lines(name): time.sleep(.05)
        good = words in lines(name); print("ok  " if good else "BAD ", what)
        if not good: print("\n".join(lines(name))); sys.exit(1)

    p = subprocess.Popen([record, "--serial", link, "--into", t / "book"], stdout=subprocess.DEVNULL, env={**os.environ, "MOSQUITTO": str(fake)})
    try:
        wait("the recorder says that there is no adapter", f"-- {link}: not there")
        us, them = plug(); wait("and that there is one", f"-- {link}: here")
        os.write(us, b"[   0.0] hatcher-os\r\n[   0.1] sec"); time.sleep(.2); os.write(us, b"ond\r\n"); wait("a line that comes in two pieces", "[   0.1] second")
        os.write(us, b"[   1.0] it stops he"); wait("a line without an end", "[   1.0] it stops he -- and no end of the line")
        os.write(us, b"\xff\x00\xfe\n"); wait("bytes that are no letters", "\ufffd\\x00\ufffd")
        out(us, them); time.sleep(1.5); us, them = plug(); time.sleep(1.5); os.write(us, b"again\n"); wait("the adapter came out and in again", "again")
        wait("a message with two lines stays one, and lines that are no messages do not make it deaf", "pi/1/log a\\x0ab   (from before)", "mqtt"); got = lines("mqtt")
        good = "pi/1/log abc" in got and sum(l.startswith("-- the broker: a line that is no message: ") for l in got) == 3 and len(got) == 5; print("ok  " if good else "BAD ", "it writes down that there were such lines"); good or sys.exit(str(got))
    finally: p.terminate(); p.wait()
