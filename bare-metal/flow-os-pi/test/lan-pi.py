#!/usr/bin/env python3
"""lan-pi.py [TURNS]: the card from "./build card" in an emulated 3 A+ with HAT 2 and Wi-Fi. A USB network adapter (QEMU's usb-net) comes while it runs: address, page, log, ssh,
frames of all lengths, both networks at once, the network cable out of the adapter and in again, the adapter out and in again TURNS times, a second adapter with another address. Then a sentence, and what the
log complains about."""
import importlib.machinery, importlib.util, json, os, pathlib, re, shutil, subprocess, sys, time
turns = int(sys.argv[1]) if len(sys.argv) > 1 else 12
flow = sys.argv[2:]                                               # lines for flow.txt
lab = pathlib.Path(__file__).resolve().parent.parent
os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-lan"); os.environ.setdefault("RPI_FLOW_VIEW", "6417"); sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("run", str(lab / "run")); pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", loader)); loader.exec_module(pi)
out = pi.WORK / "proof-3a+/lan"; out.mkdir(parents=True, exist_ok=True); pi.rm(); bad = 0
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", " ".join(what.split()), flush=True); return good          # one line for each fact: ./prove reads them
def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.2)
def cable():
    e = pi.state()["ethernet"]; return e["address"] if e["up"] and e["address"] else None
ONE, TWO = "00:00:5e:00:53:0a", "52:54:00:12:34:56"
def plug(mac=ONE): pi.qmp("device_add", driver="usb-net", id="lan0", netdev="lan", bus="usb-bus.0", port="1.3", mac=mac)
def unplug(): pi.qmp("device_del", id="lan0"); return until(lambda: not pi.plugged("lan0"), 10)
def alive(): return pi.state()["screen"]["frames"]
ECHO = (lab / "test/lan-echo.py").read_text()
def echo(address, n, ms, *sizes): r = pi.inside("python3", "-I", "-c", ECHO, address, n, ms, *sizes, user="0", check=False); return r.returncode == 0, r.stdout.strip() or r.stderr[-300:]
def ping(address): return echo(address, 4, 20, 100)[0]
def fetch(address, path, seconds=20): return pi.inside("curl", "-s", "-m", str(seconds), "-o", "/dev/null", "-w", "%{http_code} %{size_download} bytes %{time_total} s", f"http://{address}/{path}", check=False).stdout
try:
    pi.new("--board", "3a+", "--hat", "2")
    if flow: pi.settings(*flow)
    pi.power_on(); t = time.time()
    tell(until(alive, 60), f"it starts, without an adapter ({time.time() - t:.0f} s)")
    until(lambda: "uhub1" in pi.ask("usb"), 20)
    pi.qmp("device_del", id="mic")
    air = until(lambda: pi.state()["wifi"]["address"], 60); s = pi.state()["ethernet"]
    tell(air and not s["there"], f"Wi-Fi {air}; ethernet {s}"); n = pi.ask("net"); tell("ethernet" not in n, "net: " + n.strip()); pi.picture("before.png")
    pi.qmp("netdev_add", type="tap", id="lan", ifname="tap0", script="no", downscript="no"); plug(); t = time.time()
    a = until(cable, 40); tell(a, f"adapter plugged in while it runs: address {a} after {time.time() - t:.1f} s")
    if a:
        print("    " + pi.ask("net").strip().replace("\n", "\n    ") + "\n    " + [l for l in pi.ask("usb").splitlines() if "ueth" in l][0])
        good, r = echo(a, 1, 5, "18-1472"); tell(good, "each length of a frame: " + r)
        good, r = echo(a, 20, 20, *(22 + 64 * k for k in range(23))); tell(good, "those that fit exactly, 20 times each: " + r)       # 14 + 20 + 8 bytes come before
        for path in ("state", "log", ""): r = fetch(a, path); tell(r.startswith("200"), f"http://{a}/{path}: {r}")
        r = subprocess.run([str(lab / "run"), "ssh", "mem"], capture_output=True, text=True, timeout=40); tell(r.returncode == 0 and "MB free" in r.stdout, "ssh mem: " + " ".join(r.stdout.split())[:110])
        one = subprocess.Popen(["docker", "exec", pi.NAME, "ping", "-q", "-i", "0.02", "-c", "300", a], stdout=subprocess.DEVNULL); good, r = echo(air, 100, 20, 1000); one.wait(); tell(good, "Wi-Fi while the cable is busy: " + r)
        for i in range(5): r = fetch(a, "log"), fetch(air, "log")
        tell(all(x.startswith("200") for x in r), f"log by cable {r[0]}, by Wi-Fi {r[1]}"); pi.picture("with.png")
        def wire(there): pi.qmp("set_link", name="lan", up=there); t = time.time(); r = until(lambda: pi.state()["ethernet"]["up"] == there, 10); return r and time.time() - t
        for wait in (1, 6):                                       # only its network cable
            gone = wire(False); time.sleep(wait); s = pi.state()["ethernet"]; w = ping(air); wire_line = " ".join(l for l in pi.ask("net").splitlines() if "ethernet" in l)
            if wait > 1: pi.picture("no-cable.png")
            back = wire(True); b = until(lambda: (b := cable()) and ping(b) and b, 40)
            tell(gone and s["there"] and not s["up"] and w and back and b, f"the network cable out of the adapter: known after {gone or 99:.1f} s, Wi-Fi answers: {w}, {wire_line!r}; in again after {wait} s: known after {back or 99:.1f} s, address {b}")
        for turn in range(1, turns + 1):
            wait, mac = (0, 4, 1.5)[turn % 3], TWO if turn % 4 == 3 else ONE
            # while it answers: somebody is sending just when it is pulled out
            busy = subprocess.Popen(["docker", "exec", pi.NAME, "ping", "-q", "-i", "0.005", "-c", "400", "-s", "1430", a], stdout=subprocess.DEVNULL); time.sleep(.5)
            gone = unplug(); time.sleep(wait); n = until(alive, 10); m = until(lambda: (v := alive()) > n and v, 10); down = not wait or until(lambda: not pi.state()["ethernet"]["up"], 5); w = ping(air)
            if turn == 1: pi.picture("without.png"); print("    " + pi.ask("net").strip().replace("\n", "\n    "))
            if not tell(gone and m and down and w, f"out, time {turn}: the picture goes on ({n} -> {m}), Wi-Fi answers: {w}"): break
            plug(mac); t = time.time(); r = ""
            def answers():
                global r
                b = pi.state()["ethernet"]["mac"] == mac and cable(); r = fetch(b, "state", 3) if b else ""; return r.startswith("200") and ping(b) and b
            b = until(answers, 40); busy.wait(); a = b or a
            if not tell(b, f"in again after {wait} s with {mac}: http://{b}/state answers after {time.time() - t:.1f} s: {r}"): break
        unplug(); time.sleep(2); plug(); pi.qmp("set_link", name="lan", up=False)                    # one without a network cable. It comes later
        s = until(lambda: (e := pi.state()["ethernet"])["there"] and "ueth" in pi.ask("usb") and not e["up"] and e, 20); time.sleep(5); up = pi.state()["ethernet"]["up"]; start = len(pi.serial()); wire(True); t = time.time()
        got = until(lambda: "dhcp: IP address is" in pi.serial()[start:] and time.time() - t, 40); b = until(lambda: (b := cable()) and ping(b) and b, 40)
        tell(s and not up and got and b, f"an adapter without a network cable: {s}; {got or 99:.1f} s after the cable is in there is an address: {b}")
    print("mem:", pi.ask("mem").strip()); print("tasks:", len(pi.ask("ps").splitlines()))
    until(lambda: "is ready" in pi.serial(), 90); f = pi.state()["screen"]["fps"]; pi.say(str(lab / "test/moon.wav"))
    text = until(lambda: (x := pi.ask("said", 60)) and any("\u0e00" <= c <= "\u0e7f" for c in x) and x, 90); tell(text and "พื้นผิวของดวงจันทร์" in text, f"said: {(text or 'NOTHING').strip()}")
    n = alive(); time.sleep(1); s = pi.state()["screen"]; tell(s["frames"] > n and s["fps"] > min(5, f / 2), f"the orb moves: {s['fps']} pictures a second (before {f})"); pi.picture("end.png")
finally:
    try:
        for p in ("before", "with", "no-cable", "without", "end"):
            if (pi.RUN / f"{p}.png").exists(): shutil.copy(pi.RUN / f"{p}.png", out / f"{p}.png")
        log = pi.ask("log") if pi.powered() else ""; (out / "log.txt").write_text(log); (out / "serial.log").write_text(pi.serial()); (out / "qemu.log").write_text((pi.RUN / "qemu.log").read_text()[-20000:])
    except (Exception, SystemExit) as e: print("no log:", e)
    pi.rm()
print(f"{bad} bad"); sys.exit(bool(bad))
