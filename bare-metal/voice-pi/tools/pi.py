"""The emulated Pi of ../../net-boot-pi/run, with a HAT on its pins, a cable, and black beside it: the receiver and a speech model that only counts. For ../run and ../prove."""
import array, importlib.machinery, importlib.util, os, pathlib, shutil, socket, subprocess, sys, time

LAB = pathlib.Path(__file__).resolve().parent.parent
WORK = pathlib.Path(os.environ.get("VOICE_WORK", LAB / ".work")).resolve()
NETBOOT, FLOW = LAB.parent / "net-boot-pi", LAB.parent / "flow-os-pi"
HAT, ROOM = "/machine/peripheral/hat", "/pi/a/b/tools"


def load(name):
    """name: of the container. Its own keys and its own .work: nothing here touches those of a real card"""
    os.environ.update(NET_BOOT_NAME=f"net-boot-voice-{name}", NET_BOOT_WORK=str(WORK), NET_BOOT_KEYS=str(WORK / "keys"))
    sys.dont_write_bytecode = True
    l = importlib.machinery.SourceFileLoader("run", str(NETBOOT / "run"))
    pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", l)); l.exec_module(pi)
    # The files of the emulated Pi lie in memory: on a busy disk it stands still, and that looks like a fault of ours (#48). About 70 MB each, and rm() throws them away
    shm = pathlib.Path("/dev/shm")
    if shm.is_dir():
        if shutil.disk_usage(shm).free < 1 << 30: sys.exit("less than 1 GB is free in /dev/shm: not now")
        pi.RUN = shm / f"voice-pi-{os.getuid()}" / name

    def on(key, version=2, size="1280x720", before=lambda: None):
        pi.new("server = 10.0.5.2", "system = voice-pi", key); room = pi.RUN / "a/b/tools"; room.mkdir(parents=True)
        for f in (LAB / "tools/receive.py", LAB / "tools/wire.py", LAB / "test/model.py", FLOW / "tools/speech/sound.py"): shutil.copy(f, room)
        pi.server(); background("model.py"); receiver(); before()
        pi.power(True, size, "-chardev", "socket,id=hat,path=hat.sock,server=on,wait=off", "-global", "respeaker-2mic.buffer=3000", "-device", f"respeaker-2mic,id=hat,version={version},chardev=hat"); pi.plug()
    def background(program, *options, user=pi.ME): pi.inside("sh", "-c", f'exec python3 -B {ROOM}/{program} "$@" >> /pi/{program}.log 2>&1', "-", *options, user=user, detach=True)
    def receiver(there=True):
        if there: background("receive.py", "--listen", "10.0.5.2:6415", "--engine", "http://127.0.0.1:7000/", "--keep", "/pi/kept")
        else: pi.inside("pkill", "-f", "tools/receive.py")
    def look(name): return pi.qmp("qom-get", path=HAT, property=name)
    def button(down): pi.qmp("qom-set", path=HAT, property="button", value=down)
    def play(frames):
        """bytes: 48000 a second, two channels. Comes back when the Pi has got all of it"""
        os.chdir(pi.RUN)
        with socket.socket(socket.AF_UNIX) as s:
            s.connect("hat.sock"); s.settimeout(len(frames) / 192000 * 5 + 30); s.sendall(frames); s.shutdown(socket.SHUT_WR); s.recv(1)
        end = time.time() + 30
        while look("waiting") and time.time() < end: time.sleep(.02)
    pi.on, pi.background, pi.receiver, pi.look, pi.button, pi.play = on, background, receiver, look, button, play
    return pi


def broker(pi):
    """The Mosquitto of ../../hatcher-os/tools/pi.py, in the network of this Pi"""
    l = importlib.machinery.SourceFileLoader("hatcher_pi", str(LAB.parent / "hatcher-os/tools/pi.py"))
    m = importlib.util.module_from_spec(importlib.util.spec_from_loader("hatcher_pi", l)); l.exec_module(m)
    return m.Broker(pi)


def pack():
    """Our system for the server of the loader. The line "key = ..." for the card"""
    def do(*c): return subprocess.run([str(x) for x in c], check=True, capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
    os.environ.update(NET_BOOT_WORK=str(WORK), NET_BOOT_KEYS=str(WORK / "keys"))
    key = next(x for x in do(NETBOOT / "build", "key").splitlines() if x.startswith("key = "))
    do(NETBOOT / "build", "pack", "file", "/work/out/voice-pi.img", "--name", "voice-pi", "--watchdog", "on")
    return key
