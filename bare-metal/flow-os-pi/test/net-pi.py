#!/usr/bin/env python3
"""net-pi.py [IMAGE]: our system as one file, as a boot loader starts it that has got it from the network (net-boot-pi). An emulated 3 A+ with HAT 2. The loader's part is played: its
mark lies in the memory, and the card in the socket is the loader's, with its boot.txt, and with a flow.txt that nobody may read.
IMAGE: .work/out/flow-net.img from "./build net", or if that is not there flow-net-small.img from "./build net small"."""
import hashlib, importlib.machinery, importlib.util, json, os, pathlib, re, shutil, subprocess, sys, time
lab = pathlib.Path(__file__).resolve().parent.parent
os.environ.setdefault("RPI_FLOW_NAME", "rpi-flow-test-net"); os.environ.setdefault("RPI_FLOW_VIEW", "6416"); sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("run", str(lab / "run")); pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", loader)); loader.exec_module(pi)
out = pi.WORK / "proof-3a+/net"; out.mkdir(parents=True, exist_ok=True); pi.rm(); bad = 0
image = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else next((f for f in (pi.WORK / "out/flow-net.img", pi.WORK / "out/flow-net-small.img") if f.exists()), None)
AIR, SECRET, OTHER = "10.0.3.15", "starry-night", "not-this-password"
STARTED, CAME = "rpi-flow-baremetal on a", "card: this system came over the network"
def tell(good, what): global bad; bad += not good; print("ok  " if good else "BAD ", " ".join(what.split()), flush=True); return good          # one line for each fact: ./prove reads them
def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.2)
def frames(): return pi.state()["screen"]["frames"]
def web(path): return pi.inside("curl", "-s", "-m", "8", f"http://{AIR}/{path}", check=False).stdout
def card(): return hashlib.sha256((pi.RUN / "card.img").read_bytes()).hexdigest()
def write(name, text): (pi.RUN / "to-card").write_bytes(text.replace("\n", "\r\n").encode()); pi.inside("mcopy", "-o", "-i", "/pi/card.img@@4M", "/pi/to-card", f"::{name}")
def boot(*wifi): write("boot.txt", "# net-boot-pi: where this Raspberry Pi gets its system\nserver = 10.0.3.2\nsystem = flow\nusb = slow\n" + "".join(w + "\n" for w in wifi))
def starts(): return pi.serial().count(STARTED)


try:
    if not image: sys.exit("there is no .work/out/flow-net.img and no flow-net-small.img: ./build net small")
    pi.new("--board", "3a+", "--hat", "2", "-device", "loader,file=mark,addr=0x61000,force-raw=on")
    (pi.RUN / "mark").write_bytes(b"NETBOOT\0flow".ljust(64, b"\0"))           # as in src/arrived.h of net-boot-pi
    for f in "ears.bin", "words.bin", "kernel8.img": pi.inside("mdel", "-i", "/pi/card.img@@4M", f"::{f}", check=False)
    shutil.copy(image, pi.RUN / "loader.img"); pi.inside("mcopy", "-o", "-i", "/pi/card.img@@4M", "/pi/loader.img", "::loader.img")
    write("config.txt", "arm_64bit=1\nkernel=loader.img\n")
    write("flow.txt", f"wifi_name = nobody\nwifi_password = {OTHER}\nname = another\nscreen = 960x544\n")
    boot("wifi_name = flow-lab", f"wifi_password = {SECRET}", "wifi_country = TH"); before = card()

    pi.power_on(); t = time.time()
    s = until(lambda: frames() and pi.state(), 90)
    tell(s and CAME in pi.serial() and "a boot loader has got this system" in pi.serial(), f"{image.name}, {image.stat().st_size / 1e6:.1f} MB: a picture after {time.time() - t:.1f} s, and the log says where it came from")
    tell(s["screen"]["width"] == 1280 and s["card"]["works"] and s["card"]["free"] > 8, f"its settings are those that came along, and so is its card: {s['card']}")
    files = pi.ask("ls"); tell("firmware" in files and "loader.img" not in files and "boot.txt" not in files, "ls: " + ", ".join(files.split()[:12]))
    w = until(lambda: (w := pi.state()["wifi"])["address"] and w, 180)
    tell(w and w["name"] == "flow-lab" and "from boot.txt on the card in the socket" in pi.serial(), f"the Wi-Fi is that of the loader: {w and w['address']} after {time.time() - t:.1f} s")
    page = web(""); tell(page.lstrip().lower().startswith("<!doctype html>"), f"its page: {len(page)} letters")
    everything = pi.serial() + web("log") + web("state") + page + pi.ask("log") + pi.ask("wifi") + pi.ask("cat flow.txt")
    tell(SECRET not in everything and OTHER not in everything, "neither password is in the log, the state or the page")
    for word in "try " + 64 * "0", "keep", "back":
        a = pi.ask(word); tell("came over the network" in a, f"{word.split()[0]}: {a.strip()}")

    until(lambda: pi.state()["mic"]["hat"] or pi.qmp("device_del", check=False, id="mic") and None, 20); until(lambda: pi.state()["mic"]["hat"], 20)
    if pi.state()["speech"]["on"]:
        until(lambda: "helps it" in pi.serial(), 120); pi.say(str(lab / "test/moon.wav"))
        text = until(lambda: (x := pi.ask("said", 60)) and any("\u0e00" <= c <= "\u0e7f" for c in x) and x, 120); tell(text and "พื้นผิวของดวงจันทร์" in text, f"said: {(text or 'NOTHING').strip()}")
    pi.ask("record 2 try.wav", 60); until(lambda: "try.wav" in pi.ask("ls"), 30); a = [l for l in pi.ask("ls").splitlines() if "try.wav" in l]
    tell(a and int(a[0].split()[0]) > 300000, f"a recording lands on the card in the memory: {' '.join(a).strip()}")
    pi.card_out(); n = frames(); time.sleep(2)
    tell(frames() > n and "try.wav" in pi.ask("ls"), "somebody pulls the card out of the socket: the picture goes on, and all files are there"); pi.card_in(); pi.picture("net.png")

    t, n = time.time(), starts()                               # "log" has written the first line once more
    try: pi.ask("crash", 3)
    except SystemExit: pass
    tell(until(lambda: starts() == n + 1 and frames(), 60), f"it hangs: the watchdog of the loader starts the Pi again after {time.time() - t:.0f} s")
    tell("try.wav" not in pi.ask("ls"), "and it begins with a new card, without the recording")
    try: pi.ask("reboot", 3)
    except SystemExit: pass
    tell(until(lambda: starts() == n + 2 and frames(), 60), "\"reboot\": it starts again")
    pi.power_off(); tell(card() == before, "nothing was written to the card in the socket: it is the same, byte by byte")

    boot("wifi_name =", "wifi_password =", "wifi_country = TH"); pi.power_on()
    tell(until(frames, 60) and pi.state()["wifi"]["state"] == "OFF" and "that of the boot loader" not in pi.serial(), "a loader that came by cable has no Wi-Fi in boot.txt: it stays off, and all else runs"); pi.power_off()
    options = json.loads((pi.RUN / "options").read_text()); (pi.RUN / "options").write_text(json.dumps([*options, "-S"]))
    pi.power_on(); pi.card_out(); pi.qmp("cont")
    tell(until(frames, 60) and CAME in pi.serial() and "there is no SD card that answers" in pi.serial() and pi.state()["card"]["works"], "no card in the socket at all: it runs with its own")
finally:
    try:
        if (pi.RUN / "net.png").exists(): shutil.copy(pi.RUN / "net.png", out / "net.png")
        (out / "serial.log").write_text(pi.serial()); print("--- the last log\n" + pi.serial()[-2500:])
    except (Exception, SystemExit) as e: print("no log:", e)
    pi.rm()
print(f"{bad} bad"); sys.exit(bool(bad))
