#!/usr/bin/env python3
"""stick-pi.py [--no-stick] [--board 3a+|4] [--open] [WHAT ...]: the card from "./build card" in an emulated 3 A+ with HAT 2 and an emulated Wi-Fi stick with the RT3070. The stick's own
access point is behind tap0 (10.0.2.2), that of the chip on the board behind tap1 (10.0.3.2): so the address says who is used.
WHAT: join traffic unplug ap words (all of these if none is named), and late long rekey"""
import importlib.machinery, importlib.util, os, pathlib, re, shutil, subprocess, sys, time
args = sys.argv[1:]; no_stick = "--no-stick" in args; is_open = "--open" in args; board = "4" if "--board" in args and args[args.index("--board") + 1] == "4" else "3a+"
extra = [a for a in args if a.startswith("prop:")]
do = [a for a in args if not a.startswith("--") and a not in ("4", "3a+") and not a.startswith("prop:")] or ["join", "traffic", "unplug", "ap", "words"]
if set(do) - {"join", "traffic", "unplug", "ap", "words", "late", "long", "rekey"}: sys.exit(__doc__)          # else it would try nothing, and say that all is well
lab = pathlib.Path(__file__).resolve().parent.parent
os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-stick"); os.environ.setdefault("RPI_FLOW_VIEW", "6418"); sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("run", str(lab / "run")); pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", loader)); loader.exec_module(pi)
out = pi.WORK / ("proof" if board == "4" else "proof-3a+") / "stick"; out.mkdir(parents=True, exist_ok=True); pi.rm(); bad = 0; USB = {"3a+": "usb-bus.0", "4": "xhci.0"}[board]
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", " ".join(what.split()), flush=True); return good          # one line for each fact: ./prove reads them
def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.2)
def wifi(): w = pi.state()["wifi"]; return w if w["up"] and w["address"] else None
def prop(name): return pi.qmp("qom-get", check=False, path="/machine/peripheral/stick", property=name)
def alive(): return pi.state()["screen"]["frames"]
def ping(address, size=100, n=4, every="0.05"): r = re.search(r"(\d+) received", pi.inside("ping", "-q", "-c", str(n), "-i", every, "-W", "2", "-s", str(size), address, check=False).stdout); return int(r[1]) if r else 0
def fetch(address, path): return pi.inside("curl", "-s", "-m", "30", "-o", "/dev/null", "-w", "%{http_code} %{size_download} bytes %{time_total} s", f"http://{address}/{path}", check=False).stdout
MAC = os.environ.get("MAC", "00:00:5e:00:53:03"); TAP = "tap0" if board == "3a+" else "tap2"; more = dict(a[5:].split("=", 1) for a in extra)
if is_open: more["passphrase"] = ""
def plug(mac=MAC): pi.qmp("netdev_add", type="tap", id="there", ifname=TAP, script="no", downscript="no", check=False); pi.qmp("device_add", driver="usb-rt3070", id="stick", netdev="there", bus=USB, port="1.3", mac=mac, **more)
def unplug(): pi.qmp("device_del", id="stick"); return until(lambda: not pi.plugged("stick"), 10)
try:
    o = [] if no_stick or "late" in do else ["-netdev", f"tap,id=there,ifname={TAP},script=no,downscript=no", "-device", ",".join([f"usb-rt3070,id=stick,netdev=there,bus={USB},port=1.3,mac={MAC}", *(f"{k}={v}" for k, v in more.items())])]
    pi.new("--board", board, "--hat", "2", *o)
    if is_open: pi.settings("wifi_password =")
    if board == "4":                                           # tap0 is the cable there
        print(pi.inside("sh", "-c", "ip tuntap add tap2 mode tap user " + str(os.getuid()) + "; ip addr add 10.0.4.2/24 dev tap2; ip link set tap2 up; dnsmasq --interface=tap2 --bind-interfaces --except-interface=lo --user=root --dhcp-leasefile=/tmp/leases2 --no-resolv --no-hosts --port=0 --pid-file=/tmp/dns2 --dhcp-range=10.0.4.15,10.0.4.50,1h --dhcp-host=" + MAC + ",10.0.4.15; ip -br a", user="root", check=False).stdout)
    pi.power_on(); t = time.time()
    tell(until(alive, 60), f"it starts ({time.time() - t:.0f} s)")
    if "late" in do:
        until(wifi, 60); print("    before:", pi.ask("net").strip()); plug(); time.sleep(5)
    w = until(wifi, 60); room = ("10.0.2." if board == "3a+" else "10.0.4.") if not no_stick and "late" not in do else "10.0.3."
    tell(w and w["address"].startswith(room), f"an address after {time.time() - t:.0f} s: {w}")
    if not no_stick: print("    program:", prop("program"), "online:", prop("online"), "refused:", prop("refused"), "tx", prop("tx-frames"), "rx", prop("rx-frames"))
    print("    " + pi.ask("usb").strip().replace("\n", "\n    ") + "\n    " + pi.ask("wifi").strip().replace("\n", "\n    ") + "\n    " + pi.ask("net").strip().replace("\n", "\n    "))
    a = w and w["address"]
    if a and "traffic" in do:
        n = ping(a, 100, 100, "0.02"); tell(n >= 99, f"ping: {n} of 100")
        answers = pi.inside("sh", "-c", f"for s in $(seq 18 7 1472); do echo $s $(ping -q -c 1 -W 2 -s $s {a} | grep -o '[0-9]* received'); done", check=False).stdout
        lost = [int(l.split()[0]) for l in answers.splitlines() if l.split()[1:2] != ["1"]]; tell(len(lost) < 2, f"ping with {len(answers.splitlines())} lengths from 18 to 1472: lost {lost[:9]}")
        got = pi.inside("ping", "-q", "-c", "4", "-W", "2", "-s", "4000", a, check=False).stdout; tell(" 0 received" in got and ping(a), "a ping in pieces: dropped, as in every network of the Pi (Circle knows no fragments), and the next whole one is answered")
        for path in ("state", "log", ""): r = fetch(a, path); tell(r.startswith("200"), f"http://{a}/{path}: {r}")
        r = subprocess.run([str(lab / "run"), "ssh", "mem"], capture_output=True, text=True, timeout=60); tell(r.returncode == 0 and " MB free" in r.stdout, "ssh mem: " + " ".join(r.stdout.split())[:110])
    if a and "long" in do:
        r = pi.inside("ping", "-D", "-O", "-c", "1500", "-i", "0.02", "-W", "2", "-s", "100", a, check=False).stdout; seq = {int(x) for x in re.findall(r"from .*icmp_seq=(\d+)", r)}; lost = sorted(set(range(1, 1501)) - seq)
        print(f"LONG lost {len(lost)} of 1500: {lost[:3]}..{lost[-3:]}, uptime at the end {pi.ask('log').strip().splitlines()[-1][:60]}")
    if a and "rekey" in do:
        pi.qmp("qom-set", path="/machine/peripheral/stick", property="rekey", value=5); time.sleep(12); n = ping(a, 100, 20); tell(n == 20 and prop("online") and not prop("refused"), f"two new group keys later: ping {n} of 20, refused: {prop('refused')!r}")
        pi.inside("ip", "neigh", "flush", "all", user="root", check=False); n = ping(a, 100, 5); tell(n == 5, f"and it hears a question to all (ARP): {n} of 5"); pi.qmp("qom-set", path="/machine/peripheral/stick", property="rekey", value=3600)
    if a and "ap" in do:
        pi.qmp("qom-set", path="/machine/peripheral/stick", property="up", value=False); t = time.time(); gone = until(lambda: not wifi() and pi.state()["wifi"], 40); tell(gone, f"access point off: noticed after {time.time() - t:.0f} s: {gone and gone['state']}")
        pi.qmp("qom-set", path="/machine/peripheral/stick", property="up", value=True); t = time.time(); b = until(wifi, 60); t = time.time() - t; n = ping(a); all4 = n == 4 or until(lambda: ping(a) == 4, 10)
        tell(b and all4, f"on again: {b and b['address']} after {t:.0f} s, ping {n} of 4{', a moment later 4 of 4' * (n < 4 and bool(all4))}")          # a packet of the first moment may get lost
    for turn in range(1, 1 + (int(os.environ.get("TURNS", 3)) if a and "unplug" in do else 0)):
        busy = subprocess.Popen(["docker", "exec", pi.NAME, "ping", "-q", "-i", "0.005", "-c", "400", "-s", "1430", a], stdout=subprocess.DEVNULL); time.sleep(.5)
        gone = unplug(); n = until(alive, 10); time.sleep((1, 5, .3)[turn % 3]); m = until(alive, 10); busy.wait()
        if not tell(gone and m and n and m > n, f"unplugged, time {turn}: the picture goes on ({n} -> {m}), {pi.state()['wifi']['state']}"): break
        plug(); t = time.time(); b = until(lambda: prop("online") and wifi(), 60); n = until(lambda: ping(b["address"]) == 4, 10); tell(b and n, f"plugged in again: {b and b['address']} after {time.time() - t:.0f} s, ping answers: {n}")
        if not b: break
    if "words" in do:
        if pi.plugged("mic"): pi.qmp("device_del", id="mic")
        until(lambda: "is ready" in pi.serial() and pi.state()["mic"]["hat"], 90); time.sleep(3)            # the HAT takes over. Whoever speaks before that loses a word
        f = pi.state()["screen"]["fps"]; pi.say(str(lab / "test/moon.wav"))
        text = until(lambda: (x := pi.ask("said", 60)) and any("\u0e00" <= c <= "\u0e7f" for c in x) and x, 90); tell(text and "พื้นผิวของดวงจันทร์" in text, f"said: {(text or 'NOTHING').strip()}")
        n = alive(); time.sleep(1); s = pi.state()["screen"]; tell(s["frames"] > n and s["fps"] > min(5, f / 2), f"the orb moves: {s['fps']} pictures a second (before {f})"); pi.picture("end.png")
finally:
    try:
        if (pi.RUN / "end.png").exists(): shutil.copy(pi.RUN / "end.png", out / "end.png")
        log = pi.ask("log") if pi.powered() else ""; (out / "log.txt").write_text(log); (out / "serial.log").write_text(pi.serial()); (out / "qemu.log").write_text((pi.RUN / "qemu.log").read_text()[-20000:])
        print("--- log\n" + (log or pi.serial()[-3000:])); print("--- qemu.log\n" + (out / "qemu.log").read_text()[-1500:])
    except (Exception, SystemExit) as e: print("no log:", e)
    pi.rm()
print(f"{bad} bad"); sys.exit(bool(bad))
