#!/usr/bin/env python3
"""The file of "./build net small" behind the real boot loader (../net-boot-pi), which gets it over a network adapter with a cable: several starts in a row with a ReSpeaker
HAT V1 and V2, four emulated Pis at a time. All of it in the emulator.

  EARS=ears.bin test/loader.py [STARTS]       for each of the four Pis, two with V1 and two with V2 (3)

It needs just net-boot-pi build, and in .work/flow/net.txt, before the image is built: send_to = claw http://10.0.3.2:6416
In the second after the start broadcasts go through the network: the loader must not leave a packet in the memory of the next system (#55).
After ../flow-os-pi/test/loader-starts.py. Logs and pictures: .work/loader/"""
import hashlib, importlib.machinery, importlib.util, json, multiprocessing, os, pathlib, re, shutil, signal, subprocess, sys, time
sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parents[1]; BOOT, FLOW, OUT = LAB.parent / "net-boot-pi", LAB / ".work/tree", LAB / ".work/loader"
IMAGE, SENTENCE, MAC = LAB / ".work/flow/out/flow-net-small.img", LAB.parents[1] / "esp32/thai-stt-esp32/test/speech/3.wav", bytes.fromhex("00005e00530a")
SAID = "ฉันจองโรงแรมในบาหลีประเทศอินโดนีเซียสำหรับวันหยุดนี้"
NOISE = """import socket, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1); seen = 0; end = time.time() + 400
while time.time() < end:
    try: n = open("/pi/serial.log", "rb").read().count(b"rpi-flow-baremetal on a")
    except OSError: n = 0
    if n > seen:
        for _ in range(10): s.sendto(b"NOISE" * 20, ("10.0.5.255", 9)); time.sleep(.03)
    seen = n; time.sleep(.01)
"""


def load(name, file):
    l = importlib.machinery.SourceFileLoader(name, str(file)); m = importlib.util.module_from_spec(importlib.util.spec_from_loader(name, l)); l.exec_module(m); return m


def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if r := f(): return r
        except (Exception, SystemExit): pass
        time.sleep(.3)


def pi(name, hat, starts, bad, wrong):
    os.environ["NET_BOOT_NAME"], os.environ["RPI_FLOW_NAME"] = f"net-boot-claw-{name}", "rpi-flow-behind-loader"
    boot, flow = load("boot", BOOT / "run"), load("flow", FLOW / "run")
    boot.RUN = pathlib.Path("/dev/shm") / boot.NAME; flow.RUN, flow.NAME, flow.START = boot.RUN, boot.NAME, os.getcwd()
    system, sent = f"claw-{name}", IMAGE.read_bytes(); serve = boot.WORK / "serve" / system

    def strays():
        """What is in the place of our file now and looks like a packet"""
        boot.qmp("stop"); boot.qmp("pmemsave", val=0x80000, size=len(sent), filename="memory"); boot.qmp("cont"); is_ = (boot.RUN / "memory").read_bytes()
        return sum((is_[b:b + 6] in (b"\xff" * 6, MAC) or is_[b:b + 2] == b"33") and is_[b + 12:b + 14] in (b"\x08\x00", b"\x08\x06", b"\x86\xdd") and is_[b:b + 14] != sent[b:b + 14] for b in range(0, len(sent) - 14, 4))

    def one(n):
        boot.inside("pkill", "-f", "NOISE", check=False); boot.inside("pkill", "-f", "bridge.py", check=False); (boot.RUN / "serial.log").unlink(missing_ok=True); (boot.RUN / "bridge.log").unlink(missing_ok=True)
        boot.power(True, "1280x720", "-chardev", "socket,id=hat,path=hat.sock,server=on,wait=off", "-device", f"respeaker-2mic,id=hat,version={hat},chardev=hat")
        boot.inside("python3", "-Ic", NOISE, detach=True); boot.plug(); t = time.time()
        if not until(lambda: f"START: {system}" in boot.serial(), 120): return "the loader never got there"
        address = until(lambda: re.findall(r"ethernet: this Pi is http://([\d.]+)", boot.serial()), 60); found = strays()
        if not address: return "no address"
        boot.inside("sh", "-c", f"exec python3 -Bu /pi/x/claw-pi/tools/bridge.py --ears ears=unix:/lab/.work/speech.sock#ears --only {address[-1]} --listen 10.0.3.2:6416 --command /pi/x/keep > /pi/bridge.log 2>&1", detach=True)
        if not until(lambda: "Ready" in (boot.RUN / "bridge.log").read_text() and "microphone: ReSpeaker" in boot.serial(), 40): return "no bridge or no microphone"
        time.sleep(1); flow.say(str(SENTENCE)); answer = until(lambda: "order 1: an answer" in boot.serial(), 40); time.sleep(1.2)
        shutil.copy(boot.picture(), OUT / f"{name}-{n}.png"); log = boot.serial(); (OUT / f"{name}-{n}-serial.log").write_text(log)
        name_ = re.search(r"microphone: (ReSpeaker.*?),", log)[1]
        if not answer: return "no answer"
        heard = (boot.RUN / "heard").read_text().strip(); (OUT / f"{name}-{n}-heard.txt").write_text(heard + "\n"); right = heard.replace(" ", "") == SAID.replace(" ", "")
        if "โรงแรมในบาหลี" not in heard: return f"it has heard something else: {heard}"
        wrong.value += not right
        if found: return f"{found} packets in the memory of the system"
        if log.count("net-boot-pi v") != 1: return "it began anew"
        if "the button" in log.lower() and "claw: muted" in log: return "it was muted"
        return f"ok   {name}, start {n}: {name_}, from the loader over the cable, nothing pressed, question and answer after {time.time() - t:.0f} s, " + ("every word right" if right else f"NOT every word right: {heard}")

    try:
        boot.rm(); (boot.WORK / "serve").mkdir(parents=True, exist_ok=True); boot.new("server = 10.0.5.2", f"system = {system}", "usb = fast")
        shutil.copytree(LAB / "tools", boot.RUN / "x/claw-pi/tools"); shutil.copytree(FLOW / "tools/speech", boot.RUN / "x/flow-os-pi/tools/speech")
        (boot.RUN / "x/keep").write_text("#!/usr/bin/env python3\nimport sys, time\nq = sys.stdin.read(); open('/pi/heard', 'w').write(q); time.sleep(1); print('ได้ยินแล้ว', len(q.strip()), 'ตัวอักษร')\n"); (boot.RUN / "x/keep").chmod(0o755)
        boot.inside("ip", "addr", "add", "10.0.3.2/32", "dev", "tap0", user="0")                    # the address in the image. The Pi asks its router for it, and that is us
        shutil.rmtree(serve, ignore_errors=True); serve.mkdir(); (serve / "kernel").write_bytes(sent)
        (serve / "plan").write_text(f"net-boot-pi 1\nsystem {system}\nkind bare-metal\nwatchdog on\nkernel {len(sent)} {hashlib.sha256(sent).hexdigest()}\n"); boot.server()
        for n in range(1, starts + 1):
            try: r = one(n)
            except (Exception, SystemExit) as e: r = repr(e)[:300]
            if not r.startswith("ok"): bad.value += 1; r = f"BAD  {name}, start {n}, HAT V{hat}: {r}"; (OUT / f"{name}-{n}-serial.log").write_text(boot.serial())
            print(r, flush=True)
            if boot.powered(): boot.power(False)
    except (Exception, SystemExit) as e: bad.value += 1; print(f"BAD  {name}: {e!r}", flush=True)
    finally: boot.rm(); shutil.rmtree(serve, ignore_errors=True)


if __name__ == "__main__":
    ears, starts = pathlib.Path(os.environ.get("EARS", "")), int((sys.argv[1:] or ["3"])[0])
    if not ears.is_file(): sys.exit("which speech model? EARS=FILE test/loader.py")
    shutil.rmtree(OUT, ignore_errors=True); OUT.mkdir(parents=True); (BOOT / ".work/speech.sock").unlink(missing_ok=True)
    print(f"{IMAGE.name}, {IMAGE.stat().st_size} bytes, SHA-256 {hashlib.sha256(IMAGE.read_bytes()).hexdigest()}; loader {(BOOT / 'VERSION').read_text().strip()}", flush=True)
    hears = subprocess.Popen([FLOW / "tools/speech/start.sh", f"ears=cpu:{ears.resolve()}", "--listen", "unix:.work/speech.sock"], cwd=BOOT, env={**os.environ, "SPEECH_BOX": "claw-ears-loader"}, stdout=open(OUT / "ears.log", "w"), stderr=subprocess.STDOUT)
    try:
        if not until(lambda: "Ready" in (OUT / "ears.log").read_text(), 120): sys.exit((OUT / "ears.log").read_text())
        bad, wrong = multiprocessing.Value("i", 0), {hat: multiprocessing.Value("i", 0) for hat in "12"}; all_ = [multiprocessing.Process(target=pi, args=(f"v{hat}{x}", hat, starts, bad, wrong[hat])) for hat in "12" for x in "ab"]
        [p.start() for p in all_]; [p.join() for p in all_]
    finally: hears.send_signal(signal.SIGTERM); hears.wait()
    print("".join(f"HAT V{hat}: {w.value} of {2 * starts} sentences with a wrong word. " for hat, w in wrong.items()))
    print(f"{bad.value} BAD of {4 * starts} starts. Pictures: {OUT}"); sys.exit(bad.value > 0)
