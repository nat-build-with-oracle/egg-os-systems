"""The emulated Pi of ../../net-boot-pi/run, and beside it a Mosquitto that plays the broker on black. For ../run and ../prove."""
import importlib.machinery, importlib.util, os, pathlib, shutil, subprocess, sys, time

LAB = pathlib.Path(__file__).resolve().parent.parent
WORK = pathlib.Path(os.environ.get("HATCHER_WORK", LAB / ".work")).resolve()
NETBOOT = LAB.parent / "net-boot-pi"
MOSQUITTO = "eclipse-mosquitto@sha256:fa12172a051310efe5bcb7a6a11b77bd5faacb82cbacd7742aa758bf024fd8e4"           # as in net-boot-pi/prove
HAT = ("-chardev", "socket,id=hat,path=hat.sock,server=on,wait=off", "-device", "respeaker-2mic,id=hat,version=2,chardev=hat")
ID = "00530a"                                                   # the last six digits of the emulated adapter's address
ME = f"pi/{ID}"


def load(name):
    """name: of the container. Its own keys and its own .work: nothing here touches those of a real card"""
    os.environ.update(NET_BOOT_NAME=f"net-boot-hatcher-{name}", NET_BOOT_WORK=str(WORK), NET_BOOT_KEYS=str(WORK / "keys"))
    sys.dont_write_bytecode = True
    l = importlib.machinery.SourceFileLoader("run", str(NETBOOT / "run"))
    pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", l)); l.exec_module(pi)
    plain = pi.sh

    def sh(*c, **kw):
        if str(c[-1]) == "tools-name": c = (LAB / "build", "tools-name")                     # the emulator is in our own tool box
        if c[:2] == ("docker", "run"): c = (*c[:2], "--ulimit", "fsize=200000000", *c[2:])      # no file of a Pi gets larger than 200 MB, because
        return plain(*c, **kw)
    pi.sh, memory = sh, pathlib.Path("/dev/shm", pi.NAME)       # they lie in memory: a Pi must not stand still when a disk does (issue #48)
    if memory.exists() or os.access("/dev/shm", os.W_OK) and shutil.disk_usage("/dev/shm").free > 2 << 30: pi.RUN = memory
    return pi


def pack(*names):
    """These systems for the server of the loader, from .work/out/NAME.img. The line "key = ..." for the card"""
    os.environ.update(NET_BOOT_WORK=str(WORK), NET_BOOT_KEYS=str(WORK / "keys"))
    def do(*c): return subprocess.run([str(x) for x in c], check=True, capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
    key = next(x for x in do(NETBOOT / "build", "key").splitlines() if x.startswith("key = "))
    for n in names: do(NETBOOT / "build", "pack", "file", f"/work/out/{n}.img", "--name", n, "--watchdog", "on")
    return key


def signed(name):
    """.work/out/NAME.img, signed for the place "egg", in a folder of its own: what hatcher does beforehand for each app on the shelf"""
    at = WORK / "signed" / name; at.mkdir(parents=True, exist_ok=True); shutil.copyfile(WORK / "out" / f"{name}.img", at / "app.img")
    subprocess.run([NETBOOT / "build", "pack", "file", "/work/app.img", "--name", "egg", "--watchdog", "on"], check=True, capture_output=True, stdin=subprocess.DEVNULL, env={**os.environ, "NET_BOOT_WORK": str(at), "NET_BOOT_KEYS": str(WORK / "keys")})
    return at / "serve/egg"


class Broker:
    """A Mosquitto in the network of the Pi, 10.0.5.2, without anything in its memory. "heard" is all that anybody has said below pi/, in its order: (retained, topic, text)"""
    def __init__(self, pi): self.pi, self.name, self.log, self.listener = pi, pi.NAME + "-far", pi.RUN / "mqtt.log", None

    def start(self):
        (self.pi.RUN / "far.conf").write_text("listener 1883 0.0.0.0\nallow_anonymous true\nlog_type all\nlog_dest file /pi/broker.log\n")          # not to docker: that writes to the disk
        self.pi.sh("docker", "run", "-d", "--rm", "--name", self.name, "--network", f"container:{self.pi.NAME}", "--memory", "200m", "--memory-swap", "200m", "--user", self.pi.ME,
                   "-v", f"{self.pi.RUN}:/pi", MOSQUITTO, "mosquitto", "-c", "/pi/far.conf")
        while self.do("mosquitto_pub", "-h", "127.0.0.1", "-t", "ready", "-n").returncode: time.sleep(.05)
        self.listener = subprocess.Popen(["docker", "exec", self.name, "mosquitto_sub", "-h", "127.0.0.1", "-t", "pi/#", "-F", "%r\t%t\t%p"], stdout=open(self.log, "ab"), stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
        time.sleep(.3)

    def stop(self):
        self.pi.sh("docker", "stop", "-t", "1", self.name, check=False)
        while self.pi.sh("docker", "inspect", self.name, check=False).returncode == 0: time.sleep(.05)
        if self.listener: self.listener.wait()

    def do(self, *c, **kw): return subprocess.run(["docker", "exec", *(["-i"] if "input" in kw else []), self.name, *c], capture_output=True, **kw)
    def say(self, topic, text="", *more):
        text = text if isinstance(text, bytes) else text.encode()
        r = self.do("mosquitto_pub", "-h", "127.0.0.1", "-t", topic, *more, *(["-s"] if text else ["-n"]), input=text)
        if r.returncode: raise RuntimeError(r.stderr.decode())

    @property
    def heard(self):
        if not self.log.exists(): return []
        return [tuple(x.split("\t", 2)) for x in self.log.read_bytes().decode(errors="replace").split("\n")[:-1] if x.count("\t") >= 2]

    @property
    def notes(self): return (self.pi.RUN / "broker.log").read_text(errors="replace")
    def sent(self): return self.notes.count(f"Sending PUBLISH to pi-{ID}")          # so many messages the broker has given to the Pi so far. It throws away what a client does not take fast enough

    def said(self, topic, since=0): return [t for _, x, t in self.heard[since:] if x == f"{ME}/{topic}"]       # by the Pi, or to it

    def kept(self):
        """What somebody gets who comes now: the retained messages"""
        lines = self.do("mosquitto_sub", "-h", "127.0.0.1", "-t", "pi/#", "-W", "1", "-F", "%r\t%t\t%p").stdout.decode(errors="replace").split("\n")[:-1]
        return {x.split("\t")[1].removeprefix(ME + "/"): x.split("\t", 2)[2] for x in lines if x.startswith("1\t")}
