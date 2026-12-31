#!/usr/bin/env python3
"""Both ways into a Pi that the boot loader (../net-boot-pi) has started, on one Pi and at the same time: ssh, and the loader's orders in signed packets. All in the emulator.
Twice a new system needs them: a system that the loader has kept on the card only goes by a packet or the button.

  test/doors.py [IMAGE]      .work/flow/out/flow-net-small.img

Before: just net-boot-pi build; ssh-keygen -t ed25519 -N '' -f .work/ssh-key; the line "ssh_key = ..." with .work/ssh-key.pub in .work/flow/net.txt; ./build net small.
The loader's key for this test is made here, in .work/doors-keys. Log: .work/doors.log"""
import importlib.machinery, importlib.util, os, pathlib, re, shutil, subprocess, sys, time
sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parents[1]; BOOT, KEYS = LAB.parent / "net-boot-pi", LAB / ".work/doors-keys"
image = pathlib.Path(sys.argv[1] if sys.argv[1:] else LAB / ".work/flow/out/flow-net-small.img").resolve(); bad = 0
NAME = f"claw-doors-{os.getpid()}"; os.environ.update(NET_BOOT_NAME=f"net-boot-{NAME}", NET_BOOT_KEYS=str(KEYS))
l = importlib.machinery.SourceFileLoader("boot", str(BOOT / "run")); boot = importlib.util.module_from_spec(importlib.util.spec_from_loader("boot", l)); l.exec_module(boot)
boot.RUN = pathlib.Path("/dev/shm") / boot.NAME


def tell(ok, what): global bad; bad += not ok; print("ok  " if ok else "BAD ", what, flush=True); return ok


def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.3)


def ssh(*command):
    r = boot.inside("timeout", "15", "ssh", "-F", "none", "-i", "/pi/ssh-key", "-o", "IdentitiesOnly=yes", "-o", "UserKnownHostsFile=/dev/null", "-o", "StrictHostKeyChecking=no", "-o", "LogLevel=ERROR",
                    "-o", "ConnectTimeout=8", boot.address(), *command, user="0", check=False)                   # the box knows no other user
    return r.stdout or r.stderr


def both(when):
    """Each door twice, in turns"""
    for n in "once", "and once more":
        out = ssh("state"); tell('"system":"rpi-flow-baremetal"' in out, f"{when}: ssh answers, {n}" + ("" if '"system"' in out else f": {out.strip()[:120]!r}"))
        r = boot.remote("status"); says = " ".join((r.stdout + r.stderr).split()); tell(r.returncode == 0 and "state running" in says, f"{when}: a packet gets its answer, {n}: {says[:150]}")


def order(what):
    starts = boot.serial().count("rpi-flow-baremetal on a"); r = boot.remote(what)
    return tell(r.returncode == 0 and until(lambda: boot.serial().count("rpi-flow-baremetal on a") > starts and "ethernet: this Pi is" in boot.serial().rpartition("rpi-flow-baremetal on a")[2], 90), f"{what}, by a signed packet: it starts again")


build = lambda *c: subprocess.run([BOOT / "build", *c], check=True, capture_output=True, text=True).stdout
key = re.search(r"key = \w{64}", build("key"))[0]; mine = BOOT / f".work/{NAME}.img"; shutil.copy(image, mine)
try:
    build("pack", "file", f"/work/{mine.name}", "--name", NAME[:24], "--watchdog", "on")
    boot.new("server = 10.0.5.2", f"system = {NAME[:24]}", "usb = fast", key, keep=True); shutil.copy(LAB / ".work/ssh-key", boot.RUN / "ssh-key"); (boot.RUN / "ssh-key").chmod(0o600)
    boot.server(); boot.power(True); boot.plug()
    if tell(until(lambda: "ethernet: this Pi is" in boot.serial(), 150), "the loader has got the system, signed, and started it"):
        both("after the start"); order("reboot") and both("after the reboot")
        order("factory-reset") and both("after the factory reset")
        (boot.RUN / "wrong.pem").write_text(subprocess.run(["openssl", "genpkey", "-algorithm", "ed25519"], capture_output=True, text=True, check=True).stdout)
        r = boot.remote("reboot", key="/pi/wrong.pem"); tell(r.returncode != 0 and "refused" in r.stdout + r.stderr, f"an order with another key: {' '.join((r.stdout + r.stderr).split())[-120:]}"); both("after that")
finally:
    if boot.running(): (LAB / ".work/doors.log").write_text(boot.serial())
    boot.rm(); mine.unlink(missing_ok=True); shutil.rmtree(BOOT / ".work/serve" / NAME[:24], ignore_errors=True)
print(f"{bad} BAD"); sys.exit(bad > 0)
