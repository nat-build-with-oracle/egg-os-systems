#!/usr/bin/env python3
"""loader-pi.py [--hat 1|2] [IMAGE]: our system as one file behind the real boot loader (../net-boot-pi), which gets it over a network adapter with a cable from tools/server.py.
An emulated 3 A+ with a ReSpeaker HAT, all of it in the emulator. test/net-pi.py plays the loader and tries more of our side.

IMAGE: .work/out/flow-net.img from "./build net". It is the very file, but for one thing: the key in its flow.txt is replaced by one of this test, as long as the other, because
nobody's real key belongs into a test. Without a line "update_key = ..." or "ssh_key = ..." (.work/net.txt) nobody can ask the Pi what it has heard.
It needs ../net-boot-pi/.work/out/net-boot-pi.img: just net-boot-pi build"""
import argparse, hashlib, importlib.machinery, importlib.util, json, os, pathlib, re, shutil, subprocess, sys, time
lab = pathlib.Path(__file__).resolve().parent.parent; sys.dont_write_bytecode = True
a = argparse.ArgumentParser(usage=__doc__); a.add_argument("--hat", choices=["1", "2"], default="2"); a.add_argument("image", nargs="?", type=pathlib.Path); a = a.parse_args()
work = pathlib.Path(os.environ.get("RPI_FLOW_WORK", lab / ".work")).resolve(); image = (a.image or work / "out/flow-net.img").resolve()
os.environ.setdefault("NET_BOOT_NAME", f"net-boot-flow-hat{a.hat}"); os.environ["RPI_FLOW_NAME"] = "rpi-flow-behind-loader"


def load(name, file):
    loader = importlib.machinery.SourceFileLoader(name, str(file)); m = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, loader)); loader.exec_module(m); return m


boot, flow = load("boot", lab.parent / "net-boot-pi/run"), load("flow", lab / "run")
flow.RUN, flow.NAME, flow.START = boot.RUN, boot.NAME, os.getcwd()             # the sound for the HAT goes the same way as in ./run say
out = work / f"proof-3a+/loader-hat{a.hat}"; out.mkdir(parents=True, exist_ok=True); bad = 0; PI = None
serve = boot.WORK / "serve/flow"
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True); return good
def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.3)
def address(): m = re.findall(r"ethernet: this Pi is http://([\d.]+)", boot.serial().split("net-boot-pi v")[-1]); return m and m[-1]     # what it says itself. Asking for a wrong one makes broadcasts
def web(path): return boot.inside("curl", "-s", "-m", "8", f"http://{PI}/{path}", check=False).stdout
def state(): return json.loads(web("state"))
def ssh(*c): return boot.inside(*flow.ssh_command(PI, *c, key="key", options=("-o", "LogLevel=ERROR", "-o", "ConnectTimeout=10")), check=False).stdout
def loads(): return boot.serial().count("net-boot-pi v")


try:
    boot.rm()
    if serve.parent.exists() and not os.access(serve.parent, os.W_OK): serve.parent.rmdir()        # docker makes a folder that is missing, as root. It is empty then
    serve.parent.mkdir(parents=True, exist_ok=True); boot.new("server = 10.0.5.2", "system = flow", "usb = fast")
    boot.inside("sh", "-c", f"echo test:x:{boot.ME}::/tmp:/bin/sh >> /etc/passwd", user="0")            # ssh wants a name for whoever starts it
    boot.inside("ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "test", "-f", "/pi/key")
    data, mine = image.read_bytes(), (boot.RUN / "key.pub").read_text().split()[1].encode()
    data, keys = re.subn(rb"(?m)^((?:update|ssh)_key = ssh-ed25519 )[A-Za-z0-9+/]{68}", lambda m: m[1] + mine, data)
    tell(keys > 0 and len(data) == image.stat().st_size, f"{image.name}, {len(data):,} bytes, SHA-256 {hashlib.sha256(image.read_bytes()).hexdigest()[:16]}: {keys} key replaced by that of the test")
    if serve.exists(): shutil.rmtree(serve)
    serve.mkdir(parents=True); (serve / "kernel").write_bytes(data)
    (serve / "plan").write_text(f"net-boot-pi 1\nsystem flow\nkind bare-metal\nwatchdog on\nkernel {len(data)} {hashlib.sha256(data).hexdigest()}\n")
    before = hashlib.sha256((boot.RUN / "card.img").read_bytes()).hexdigest()
    boot.server(); boot.power(True, "1280x720", "-chardev", "socket,id=hat,path=hat.sock,server=on,wait=off", "-device", f"respeaker-2mic,id=hat,version={a.hat},chardev=hat"); boot.plug()

    tell(until(lambda: "START: flow" in boot.serial(), 240), "the loader has got it: " + "; ".join(l.split("] ")[-1] for l in boot.serial().splitlines() if "download:" in l))
    PI = until(address, 60); s = PI and until(lambda: (s := state())["screen"]["frames"] and s, 60)
    tell(s, f"a picture and an address by cable: {s and s['version']}, {s and s['ethernet']['address']}, up {s and s['up']} s")
    s = until(lambda: (s := state())["mic"]["hat"] and s, 30); tell(s and f"V{a.hat}" in s["mic"]["name"] or s and s["mic"]["there"], f"the HAT: {s and s['mic']}")
    ready = until(lambda: "helps it" in web("log") or "of no use" in web("log"), 180)
    tell(ready and "of no use" not in web("log"), "the model for speech is ready: " + "; ".join(l for l in web("log").splitlines() if "speech:" in l))
    flow.say(str(lab / "test/moon.wav"))
    text = until(lambda: (x := ssh("said")) and any("\u0e00" <= c <= "\u0e7f" for c in x) and x, 120); tell(text and "พื้นผิวของดวงจันทร์" in text, f"said: {(text or 'NOTHING').strip()}")
    look = ssh("look"); flow.hat("press"); tell(until(lambda: ssh("look") != look, 15), f"the button changes the look: {look.strip()} -> {ssh('look').strip()}")
    shutil.copy(boot.picture("flow.png"), out / "flow.png")
    log = web("log"); tell("พื้นผิว" not in log and "a boot loader has got this system" in log, "the log says who has started it, and nothing of what was said")

    n, t = loads(), time.time(); ssh("reboot")
    tell(until(lambda: loads() == n + 1, 40), f"\"reboot\" comes back to the loader after {time.time() - t:.1f} s")
    tell(until(address, 240) and until(lambda: state()["screen"]["frames"] and boot.serial().count("START: flow") == 2, 60) and "BACK AGAIN" not in boot.serial(), "which gets it once more, and does not take that for a failure")
    (boot.RUN / "known_hosts").unlink(missing_ok=True)              # its card is new with each start, and so is its key for ssh
    n, t = loads(), time.time(); boot.inside("timeout", "5", *flow.ssh_command(PI, "crash", key="key"), check=False)
    tell(until(lambda: loads() == n + 1, 60), f"after \"crash\" the watchdog brings the loader back in {time.time() - t:.1f} s")
    boot.power(False); tell(hashlib.sha256((boot.RUN / "card.img").read_bytes()).hexdigest() == before, "the card in the socket is the same, byte by byte")
finally:
    try: (out / "serial.log").write_text(boot.serial()); (out / "server.log").write_text((boot.RUN / "server.log").read_text())
    except (Exception, SystemExit) as e: print("no log:", e)
    boot.rm()
    if serve.exists(): shutil.rmtree(serve)
print(f"{bad} bad"); sys.exit(bool(bad))
