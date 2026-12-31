#!/usr/bin/env python3
"""loader-starts.py --loader LOADER.img [--hat 1|2] [--starts 10] [--name x] [IMAGE]: the same start again and again, in the emulator, to compare two loaders. One line of JSON for each start:

  stopped   so many times the loader began and did not get to the start of our system: it stood still, and its watchdog brought it back (#48)
  models    ready, or what the log says instead
  frames    places in the memory of our system that are not what the server has sent, and begin like a network packet for this Pi or for all
  hung      after so many seconds nobody answered. The registers of all cores are in .work/proof-3a+/starts-NAME/, from before the watchdog bites
  text      the test sentence came out right

  late      the longest time in ms for which this computer did not let a program of ours run or write to the disk of the Pi: a Pi that stands still for 15 s is started again

In the second after the start of our system some broadcasts go through the network, as in a real one. The files of the Pi are in memory (/dev/shm): a disk that does not answer
for seconds stops an emulated Pi. Several may run at once, each with its own --name."""
import argparse, hashlib, importlib.machinery, importlib.util, json, os, pathlib, re, shutil, sys, threading, time
lab = pathlib.Path(__file__).resolve().parent.parent; sys.dont_write_bytecode = True
a = argparse.ArgumentParser(usage=__doc__); a.add_argument("--loader", type=pathlib.Path, required=True); a.add_argument("--hat", choices=["1", "2"], default="2"); a.add_argument("--starts", type=int, default=10)
a.add_argument("--name", default="x"); a.add_argument("image", nargs="?", type=pathlib.Path); a = a.parse_args()
work = pathlib.Path(os.environ.get("RPI_FLOW_WORK", lab / ".work")).resolve(); image = (a.image or work / "out/flow-net.img").resolve(); loader = a.loader.resolve()
os.environ["NET_BOOT_NAME"] = f"net-boot-starts-{a.name}"; os.environ["RPI_FLOW_NAME"] = "rpi-flow-behind-loader"
def load(name, file):
    l = importlib.machinery.SourceFileLoader(name, str(file)); m = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, l)); l.exec_module(m); return m
boot, flow = load("boot", lab.parent / "net-boot-pi/run"), load("flow", lab / "run")
boot.RUN = pathlib.Path("/dev/shm") / boot.NAME; boot.IMAGE = loader; flow.RUN, flow.NAME, flow.START = boot.RUN, boot.NAME, os.getcwd()
out = work / f"proof-3a+/starts-{a.name}"; shutil.rmtree(out, ignore_errors=True); out.mkdir(parents=True); system = f"flow-{a.name}"; serve = boot.WORK / "serve" / system
HAT = ("-chardev", "socket,id=hat,path=hat.sock,server=on,wait=off", "-device", f"respeaker-2mic,id=hat,version={a.hat},chardev=hat")
MAC = bytes.fromhex("00005e00530a")


def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.3)
def address(): m = re.findall(r"ethernet: this Pi is http://([\d.]+)", boot.serial()); return m and m[-1]
def web(ip, path): return boot.inside("curl", "-s", "-m", "2", f"http://{ip}/{path}", check=False).stdout
def ssh(ip, *c): return boot.inside("timeout", "15", *flow.ssh_command(ip, *c, key="key", options=("-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5")), check=False).stdout
def monitor(line): return boot.qmp("human-monitor-command", **{"command-line": line})


late = 0
def watch():                                                   # 50 ms of sleep that take longer
    global late
    while True: t = time.monotonic(); time.sleep(.05); (boot.RUN / "tick").write_text("x") if boot.RUN.exists() else None; late = max(late, round((time.monotonic() - t - .05) * 1000))
NOISE = """import socket, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1); seen = 0; end = time.time() + 400
while time.time() < end:
    try: n = open("/pi/serial.log", "rb").read().count(b"rpi-flow-baremetal on a")
    except OSError: n = 0
    if n > seen:
        for _ in range(10): s.sendto(b"NOISE" * 20, ("10.0.5.255", 9)); time.sleep(.03)
    seen = n; time.sleep(.01)
"""


def strays(sent):                                               # what is in the place of our file now and looks like a packet
    boot.qmp("stop"); boot.qmp("pmemsave", val=0x80000, size=len(sent), filename="memory"); boot.qmp("cont"); is_ = (boot.RUN / "memory").read_bytes(); found = []
    for page in range(0, len(sent), 4096):
        if is_[page:page + 4096] == sent[page:page + 4096]: continue
        for b in range(page, min(page + 4096, len(sent)), 4):
            to = is_[b:b + 6]
            if (to in (b"\xff" * 6, MAC) or to[:2] == b"33") and is_[b + 12:b + 14] in (b"\x08\x00", b"\x08\x06", b"\x86\xdd") and is_[b:b + 14] != sent[b:b + 14]: found.append(f"{b + 0x80000:#x} {is_[b:b + 42].hex()}")
    return found


def one(n, sent):
    global late; late = 0
    r = {"start": n, "stopped": 0, "models": None, "frames": [], "hung": None, "text": False}
    boot.inside("pkill", "-f", "NOISE", check=False); (boot.RUN / "serial.log").unlink(missing_ok=True)
    boot.power(True, "1280x720", *HAT); boot.inside("python3", "-Ic", NOISE, detach=True); boot.plug()
    came = until(lambda: f"START: {system}" in boot.serial(), 240); r["stopped"] = boot.serial().split(f"START: {system}")[0].count("net-boot-pi v") - bool(came)
    if not came: return {**r, "models": "never got there"}
    ip = until(address, 60)
    r["models"] = (until(lambda: "helps it" in boot.serial() and "ready", 1) or until(lambda: ("of no use" in boot.serial() and "OF NO USE") or ("helps it" in boot.serial() and "ready"), 30)) or "nothing said"
    since = time.time(); r["frames"] = strays(sent) if boot.serial().rfind("START: ") > boot.serial().rfind("net-boot-pi v") else []       # not while the loader is back
    if not ip: return {**r, "hung": "no address"}
    threading.Thread(target=lambda: flow.say(str(lab / "test/moon.wav")), daemon=True).start()
    silent = 0
    while time.time() - since < 40:
        if web(ip, "state"): silent = 0
        else: silent += 1
        if silent == 3:
            r["hung"] = round(time.time() - since, 1); (out / f"{n}-registers.txt").write_text(monitor("info registers -a")); break
        time.sleep(1)
    if not r["hung"]: heard = ssh(ip, "said"); r["text"] = "พื้นผิวของดวงจันทร์" in heard; r.update({} if r["text"] else {"heard": heard[-200:]})       # of the test's own sentence
    return r


try:
    threading.Thread(target=watch, daemon=True).start(); boot.rm(); (boot.WORK / "serve").mkdir(parents=True, exist_ok=True); boot.new("server = 10.0.5.2", f"system = {system}", "usb = fast")
    boot.inside("sh", "-c", f"echo test:x:{boot.ME}::/tmp:/bin/sh >> /etc/passwd", user="0"); boot.inside("ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-C", "test", "-f", "/pi/key")
    mine = (boot.RUN / "key.pub").read_text().split()[1].encode()
    sent, keys = re.subn(rb"(?m)^((?:update|ssh)_key = ssh-ed25519 )[A-Za-z0-9+/]{68}", lambda m: m[1] + mine, image.read_bytes()); assert keys == 1
    shutil.rmtree(serve, ignore_errors=True); serve.mkdir(); (serve / "kernel").write_bytes(sent)
    (serve / "plan").write_text(f"net-boot-pi 1\nsystem {system}\nkind bare-metal\nwatchdog on\nkernel {len(sent)} {hashlib.sha256(sent).hexdigest()}\n"); boot.server(); all = []
    for n in range(1, a.starts + 1):
        (boot.RUN / "known_hosts").unlink(missing_ok=True)         # each start has a new key: its card is new, too
        try: r = one(n, sent)
        except (Exception, SystemExit) as e: r = {"start": n, "test failed": repr(e)[:300]}
        r["late"] = late; all.append(r); (out / f"{n}-serial.log").write_text(boot.serial()); print(f"{a.name} {json.dumps(r, ensure_ascii=False)}", flush=True)
        try:
            if boot.powered(): boot.power(False)
        except (Exception, SystemExit): boot.inside("pkill", "-9", "qemu-system-aar", check=False)
    print(f"{a.name} SUM of {len(all)}: loader stopped {sum(r.get('stopped', 0) for r in all)} times, models of no use {sum(r.get('models') == 'OF NO USE' for r in all)}, starts with a packet in the memory "
          f"{sum(bool(r.get('frames')) for r in all)}, hung {sum(bool(r.get('hung')) for r in all)}, right text {sum(bool(r.get('text')) for r in all)}, test failed {sum('test failed' in r for r in all)}", flush=True)
finally:
    boot.rm(); shutil.rmtree(serve, ignore_errors=True)
