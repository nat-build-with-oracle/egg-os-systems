#!/usr/bin/env python3
"""An independent judge for the emulated Wi-Fi chip: Raspberry Pi OS with its own driver (brcmfmac), firmware and NetworkManager.
A model that agrees with one driver only may be wrong in the same way as the reading of that driver.

  test/wifi-linux.py IMAGE         "Raspberry Pi OS Lite (64-bit)" as it is published, .img or .img.xz. Trixie of 24 December 2026 was tried
  test/wifi-linux.py IMAGE shell   only starts it. Then .work/wifi-linux/serial.sock is its root shell and qmp.sock QEMU's. Ends with Ctrl-C

The image is not changed: a copy (4 GB, mostly holes) lands in .work/wifi-linux/. 2 GB of memory, 6 minutes; 20 on a busy computer.
RPI_FLOW_TOOLS=NAME takes another tool box, RPI_FLOW_QEMU=FILE another emulator than the one in it.
"""
import base64, ctypes, hashlib, http.server, json, os, pathlib, random, re, shutil, socket, struct, subprocess, sys, threading, time

LAB = pathlib.Path(__file__).resolve().parent.parent
HOST, PI = "10.0.3.2", "10.0.3.15"
WLAN = "/machine/soc/peripherals/wlan"
failed = 0


# ---- on this computer

def outside(args):
    if not args or args[0].startswith("-") or args[1:] not in ([], ["shell"]):
        sys.exit(__doc__)
    work = pathlib.Path(os.environ.get("RPI_FLOW_WORK", LAB / ".work")).resolve()
    run, image = work / "wifi-linux", pathlib.Path(args[0]).resolve()
    if not os.environ.get("RPI_FLOW_TOOLS") and subprocess.run([LAB / "build", "tools"]).returncode:
        sys.exit("there is no tool box with the chip as it is now")
    shutil.rmtree(run, ignore_errors=True)
    run.mkdir(parents=True)
    if image.suffix == ".xz":
        with open(run / "card.img", "wb") as to:
            subprocess.run(["xz", "-dc", image], stdout=to, check=True)
    else:
        subprocess.run(["cp", "--sparse=always", image, run / "card.img"], check=True)
    os.truncate(run / "card.img", 4 << 30)                     # QEMU wants a power of two
    tools = os.environ.get("RPI_FLOW_TOOLS") or (work / "tools-tag").read_text().strip()
    qemu = os.environ.get("RPI_FLOW_QEMU")
    return subprocess.run(["docker", "run", "--rm", "--init", "--name", "rpi-flow-wifi-linux", "--memory", "2g", "--memory-swap", "2g",
                           "--cap-add", "NET_ADMIN", "--device", "/dev/net/tun", "-v", f"{LAB}:/lab:ro", "-v", f"{run}:/run/pi",
                           *(["-v", f"{pathlib.Path(qemu).resolve()}:/usr/local/bin/qemu-system-aarch64:ro"] if qemu else []),
                           tools, "/lab/test/wifi-linux.py", "--inside", str(os.getuid()), *args[1:]]).returncode


# ---- in the tool box

def check(good, text):
    global failed
    failed += not good
    print(f"{'ok    ' if good else 'FAILED'} {text}", flush=True)
    return good


def tree():
    """Changes only the device tree that QEMU gets. The firmware of a real Pi switches the pins behind these two, QEMU's does not know
    all of it: the voltage of the card slot; and Bluetooth, which would take the serial port."""
    fdt = ctypes.CDLL("libfdt.so.1")
    old = pathlib.Path("bcm2711-rpi-4-b.dtb").read_bytes()
    t = ctypes.create_string_buffer(old, len(old) + 4096)
    assert fdt.fdt_open_into(t, t, len(t)) == 0
    def node(path): return fdt.fdt_path_offset(t, path)
    for name in (b"vqmmc-supply", b"vmmc-supply"):
        assert fdt.fdt_delprop(t, node(b"/emmc2bus/mmc@7e340000"), name) == 0
    assert fdt.fdt_setprop(t, node(b"/soc/serial@7e201000/bluetooth"), b"status", b"disabled\0", 9) == 0
    pathlib.Path("pi4.dtb").write_bytes(t.raw)


# A root shell on the serial port, through the kernel's command line: nothing on the card has to change for it
SHELL = """[Unit]
After=NetworkManager.service systemd-user-sessions.service
[Service]
ExecStart=/bin/bash -c "echo the shell is ready; exec /bin/bash --norc -i"
Environment=TERM=dumb PS1= HOME=/root
StandardInput=tty-force
StandardOutput=tty
StandardError=tty
TTYPath=/dev/ttyAMA1
"""


class Linux:
    def __init__(self, user):
        part = "card.img@@8M"
        for f in ("kernel8.img", "initramfs8", "bcm2711-rpi-4-b.dtb"):
            subprocess.run(["mcopy", "-n", "-o", "-i", part, f"::{f}", "."], check=True)
        tree()
        for f in pathlib.Path(".").iterdir():
            os.chown(f, user, user)
        unit = base64.b64encode(SHELL.encode()).decode()
        line = ("console=ttyAMA1,115200 root=/dev/mmcblk0p2 rootfstype=ext4 rootwait rw mem=1G initcall_blacklist=bcm2835_wdt_driver_init "
                "cloud-init=disabled systemd.mask=serial-getty@ttyAMA1.service systemd.mask=rpi-resize.service "
                "systemd.mask=userconfig.service "
                "systemd.default_device_timeout_sec=900 systemd.default_timeout_start_sec=900 "     # this computer may be busy
                f"systemd.set_credential_binary=systemd.extra-unit.judge.service:{unit} systemd.wants=judge.service")
        with open("qemu.log", "w") as log:
            self.process = subprocess.Popen(
                ["qemu-system-aarch64", "-M", "raspi4b", "-accel", "tcg,thread=multi,tb-size=256",
                 "-kernel", "kernel8.img", "-initrd", "initramfs8", "-dtb", "pi4.dtb", "-append", line,
                 "-drive", "if=sd,format=raw,file=card.img,cache=unsafe", "-netdev", "tap,id=air,ifname=tap1,script=no,downscript=no",
                 "-net", "nic,model=bcm43455,netdev=air,macaddr=00:00:5e:00:53:02",
                 "-global", "bcm43455.neighbours=cafe:1:-61,library:11:-78,five:36:-70",
                 "-chardev", "socket,id=serial,path=serial.sock,server=on,wait=off,logfile=serial.log", "-serial", "chardev:serial",
                 "-qmp", "unix:qmp.sock,server=on,wait=off", "-display", "none", "-d", "guest_errors,unimp", "-trace", "bcm43455_*",
                 *(x for e in ("cmd*", "reg*", "irq") for x in ("-trace", f"enable=-bcm43455_{e}"))],
                user=user, group=user, extra_groups=[], stdout=log, stderr=log)
        self.qmp_file = self.connect("qmp.sock").makefile("rw")
        self.qmp_file.readline()
        self.qmp("qmp_capabilities")
        self.count = 0

    def connect(self, name):
        for _ in range(200):
            s = socket.socket(socket.AF_UNIX)
            try:
                s.connect(name)
                return s
            except OSError:
                s.close()
                if self.process.poll() is not None:
                    break
                time.sleep(0.05)
        sys.exit("the emulator did not start:\n" + pathlib.Path("qemu.log").read_text())

    def qmp(self, command, **arguments):
        self.qmp_file.write(json.dumps({"execute": command, "arguments": arguments}) + "\n")
        self.qmp_file.flush()
        while not {"return", "error"} & set(answer := json.loads(self.qmp_file.readline())):
            pass
        if "error" in answer:
            raise RuntimeError(answer["error"]["desc"])
        return answer["return"]

    def get(self, name): return self.qmp("qom-get", path=WLAN, property=name)

    def set(self, name, value): self.qmp("qom-set", path=WLAN, property=name, value=value)

    def sh(self, command, seconds=180):
        """What a command says, and its exit status. Its lines come between two marks, so what else is on the port does not matter."""
        self.count += 1
        a, b = f"<<{self.count}", f"{self.count}>>"
        self.serial.settimeout(seconds)
        self.serial.sendall(f"stty -echo; echo '<<'{self.count}; ( {command} ) 2>&1 < /dev/null; echo \"[$?]{self.count}>\"'>'\n".encode())
        got = b""
        try:
            while b.encode() not in got or a.encode() not in got:
                piece = self.serial.recv(65536)
                if not piece:
                    raise RuntimeError("Linux went off")
                got += piece
        except TimeoutError:
            raise RuntimeError(f"no answer to \"{command}\" in {seconds} s: {got[-300:]!r}") from None
        text = re.sub(r"\x1b\[[0-9;]*[A-Za-z]|\r", "", got.decode(errors="replace"))      # without colours
        m = re.search(re.escape(a) + r"\n(.*)\[(\d+)\]" + re.escape(b), text, re.S)
        return m[1], int(m[2])

    def boot(self, seconds=1200):                              # says nothing before the shell does: QEMU's serial port gets stuck otherwise
        start = time.time()
        while b"the shell is ready" not in pathlib.Path("serial.log").read_bytes():
            if self.process.poll() is not None:
                sys.exit("the emulator ended:\n" + pathlib.Path("qemu.log").read_text()[-3000:])
            if time.time() - start > seconds:
                sys.exit(f"Raspberry Pi OS did not start in {seconds} s; see serial.log")
            time.sleep(0.5)
        self.serial = self.connect("serial.sock")
        self.sh("true")
        return round(time.time() - start)


def within(seconds, found):
    start = time.time()
    while not (r := found()) and time.time() - start < seconds:
        time.sleep(0.2)
    return r, round(time.time() - start, 1)


def ping(count, size=56):
    r = subprocess.run(["ping", "-c", str(count), "-i", "0.05", "-W", "2", "-s", str(size), PI], capture_output=True, text=True)
    return int(m[1]) if (m := re.search(r"(\d+) received", r.stdout)) else 0


DATA = random.Random(7).randbytes(8 << 20)


class Files(http.server.BaseHTTPRequestHandler):               # 8 MB for Linux, and what it sends back
    got = b""
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(DATA)))
        self.end_headers()
        self.wfile.write(DATA)
    def do_PUT(self):
        Files.got = self.rfile.read(int(self.headers["Content-Length"]))
        self.send_response(204)
        self.end_headers()
    def log_message(self, *_): pass


def complaints(log):                                           # lines of the kernel's log that sound like trouble
    bad = r"(?i:fail|error|time.?out|timed out|unable|unsupported|reject)|WARN|BUG"
    return [l for l in log.splitlines() if re.search(bad, l) and "txcap" not in l]


def start(pi):
    check(True, f"Raspberry Pi OS runs {pi.boot()} s after power on, kernel {pi.sh('uname -r')[0].strip()}")
    pi.sh("dmesg -n 1; iw reg set TH; nmcli radio wifi on")       # it comes with Wi-Fi off, until somebody chooses a country
    log = pi.sh("dmesg | grep -i brcmf")[0]
    says = re.search(r"Firmware: (.*)", log)
    check(bool(says) and "43455" in log, f"brcmfmac takes the chip, and its firmware runs: {says and says[1]}")
    check(not complaints(log), f"it does not complain: {complaints(log) or 'nothing'}")
    # What arrived in the chip, by length and SHA-256. brcmfmac sends whole words: behind the end of the firmware comes what its buffer held
    # before, 32 KB further up in the file. Of the settings it sends the lines without comments, a zero behind each, and one more.
    for kind, end, sent in (("firmware", "bin", "cat $f; tail -c +$((n - 32767)) $f | head -c $((-n & 3))"),
                            ("settings", "txt", r'sed "s/#.*//" $f | tr -d "\r" | grep -a . | tr "\n" "\0"; printf "\0"'),
                            ("clm", "clm_blob", "cat $f")):
        names = [f"brcmfmac43455-sdio{board}.{end}" for board in (".raspberrypi,4-model-b", "")]
        said = pi.sh(f"cd /lib/firmware/brcm; for f in {' '.join(names)}; do [ ! -e $f ] || break; done; n=$(stat -L -c %s $f); "
                     f"( {sent} ) > /tmp/sent; truncate -s %4 /tmp/sent; stat -c %s /tmp/sent; sha256sum < /tmp/sent")[0].split()
        check(f"{kind}:{said[0]}:{said[1]}" in pi.get("arrived").split(","), f"its {kind} arrived as it is on the card, {said[0]} bytes")
    r, _ = within(60, lambda: "wlan0:" in pi.sh("nmcli -t -f DEVICE,STATE dev")[0])
    check(bool(r) and "00:00:5e:00:53:02" in pi.sh("cat /sys/class/net/wlan0/address")[0], "wlan0 is there, with the address of the chip")


def scan(pi):
    found = pi.sh("nmcli -t -f SSID,CHAN,SECURITY,SIGNAL dev wifi list --rescan yes")[0]
    return {tuple(l.rsplit(":", 3)) for l in found.splitlines() if ":" in l}


def look(pi):
    r, _ = within(40, lambda: (s := scan(pi)) and len(s) >= 4 and s)
    names = {(n, int(c), s) for n, c, s, _ in r or scan(pi)}
    check(names == {("flow-lab", 6, "WPA2"), ("cafe", 1, "WPA2"), ("library", 11, "WPA2"), ("five", 36, "WPA2")},
          f"NetworkManager finds all networks: {sorted(r or names)}")
    r, _ = within(40, lambda: "BSS" in (s := pi.sh("iw dev wlan0 scan")[0]) and s)
    ours = next((b for b in re.split(r"(?m)^BSS ", r or "") if "SSID: flow-lab" in b), "")
    check(all(x in ours for x in ("signal: -48.00 dBm", "freq: 2437", "Group cipher: CCMP", "Authentication suites: PSK")),
          "iw reads the same from our beacon: "
          + ", ".join(re.findall(r"(?:signal|freq|Group cipher|Authentication suites): [^\n]*", ours)))


def wrong(pi):
    out, code = pi.sh("nmcli dev wifi connect flow-lab password wrong-password", 120)
    check(code != 0 and "wrong password" in pi.get("refused") and pi.get("state") != "online" and pi.get("tx-frames") == 0,
          f"a wrong password: \"{out.strip()}\"; the access point: \"{pi.get('refused')}\"")
    pi.sh("nmcli con delete flow-lab")


def join(pi):
    out, code = pi.sh("nmcli dev wifi connect flow-lab password starry-night", 120)
    check(code == 0 and pi.get("state") == "online", f"the right one: \"{out.strip()}\"; the chip: {pi.get('state')}")
    address = pi.sh("ip -4 -o addr show wlan0")[0]
    check(PI in address, f"an address by DHCP: {address.strip()}")
    link = pi.sh("iw dev wlan0 link; iw dev wlan0 station dump")[0]
    check("Connected to 00:00:5e:00:53:a0" in link and "SSID: flow-lab" in link and "signal:" in link,
          "iw: " + ", ".join(re.findall(r"(?:SSID|freq|signal|tx bitrate|authorized):.*", link)))


def pings(pi):
    out = pi.sh(f"ping -c 50 -i 0.05 -W 2 {HOST}", 60)[0]
    check(" 0% packet loss" in out, f"Linux pings us: {re.search('.*packet loss.*', out)[0] if 'packet loss' in out else out}")
    n = [ping(50, size) for size in (0, 56, 1472)]
    check(n == [50] * 3, f"we ping Linux: {n} of 50 each, with 0, 56 and 1472 bytes")


def traffic(pi):
    server = http.server.ThreadingHTTPServer((HOST, 8000), Files)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    sha = hashlib.sha256(DATA).hexdigest()
    t = time.time()
    out = pi.sh(f"curl -s http://{HOST}:8000/ -o /dev/shm/x && sha256sum < /dev/shm/x", 200)[0]
    check(sha in out, f"8 MB to Linux in {time.time() - t:.1f} s, SHA-256 {'equal' if sha in out else 'NOT equal: ' + out}")
    t = time.time()
    pi.sh(f"curl -s -T /dev/shm/x http://{HOST}:8000/x", 200)
    check(Files.got == DATA, f"8 MB from Linux in {time.time() - t:.1f} s, SHA-256 {'equal' if Files.got == DATA else 'NOT equal'}")


def rekey(pi):
    pi.set("group-rekey", 3)
    time.sleep(16)
    pi.set("group-rekey", 3600)
    n = int(pi.sh("journalctl -b -u wpa_supplicant | grep -c 'Group rekeying completed'")[0])
    subprocess.run(["ip", "neigh", "flush", "dev", "tap1"])
    check(n >= 4 and pi.get("state") == "online" and ping(20) == 20, f"wpa_supplicant took {n} new group keys, and broadcasts still arrive")


def off(pi):
    pi.set("up", False)
    r, took = within(60, lambda: "Not connected" in pi.sh("iw dev wlan0 link")[0])
    check(bool(r), f"the access point goes off: Linux notices after {took} s")
    pi.set("up", True)
    r, took = within(180, lambda: pi.get("state") == "online" and ping(1))
    check(bool(r), f"on again: Linux comes back by itself after {took} s")


def without_password(pi):
    pi.sh("nmcli con delete flow-lab")
    pi.set("passphrase", "")
    within(30, lambda: ("flow-lab", "6", "") in {x[:3] for x in scan(pi)})
    out, code = pi.sh("nmcli dev wifi connect flow-lab", 120)
    check(code == 0 and pi.get("state") == "online" and ping(20) == 20, f"an open network: \"{out.strip()}\"")


def hidden(pi):
    pi.sh("nmcli con delete flow-lab")
    pi.set("passphrase", "starry-night")
    pi.set("hidden", True)
    def only_nameless():
        found = {x[:3] for x in scan(pi)}
        return ("", "6", "WPA2") in found and "flow-lab" not in {x[0] for x in found}
    r, took = within(120, only_nameless)
    check(bool(r), f"a network that hides its name: NetworkManager shows one without a name, after {took} s")
    # Not by "nmcli dev wifi connect ... hidden yes": nmcli 1.52.1 asks for a scan with this name, and looks at the list before it has ended
    pi.sh("nmcli con add type wifi con-name flow-lab ifname wlan0 ssid flow-lab wifi.hidden yes "
          "wifi-sec.key-mgmt wpa-psk wifi-sec.psk starry-night")
    out, code = pi.sh("nmcli con up flow-lab", 120)
    check(code == 0 and pi.get("state") == "online" and ping(20) == 20, f"asked for by its name it answers: \"{out.strip()}\"")


def end(pi):
    log = complaints(pi.sh("dmesg | grep -iE 'brcmf|mmc1|mmcnr|sdio|cfg80211'")[0])
    check(not log, f"at the end the kernel has nothing to say about the chip: {log or 'nothing'}")
    text = pathlib.Path("qemu.log").read_text(errors="replace")
    wrong = [l for l in text.splitlines() if l.startswith("bcm43455: ")]
    check(not wrong, f"and the chip has nothing to say about the driver: {len(wrong)} {wrong[:3]}")
    print("       refused as unsupported:", ", ".join(sorted(set(re.findall(r"bcm43455_command (.*) -> -23", text)))))


def inside(args):
    user = int(args[0])
    os.chdir("/run/pi")
    for c in (f"ip tuntap add dev tap1 mode tap user {user}", f"ip addr add {HOST}/24 dev tap1", "ip link set tap1 up"):
        subprocess.run(c.split(), check=True)
    subprocess.Popen(["dnsmasq", "--keep-in-foreground", "--interface=tap1", "--bind-interfaces", "--except-interface=lo", "--user=root",
                      "--no-resolv", "--no-hosts", "--port=0", "--dhcp-leasefile=/tmp/leases", f"--dhcp-range={PI},{PI},1h",
                      "--dhcp-authoritative", "--log-facility=/tmp/dnsmasq.log"])
    pi = Linux(user)
    try:
        if args[1:]:
            print(f"Raspberry Pi OS runs {pi.boot()} s after power on", flush=True)
            pi.serial.close()                                  # both sockets are for one guest at a time
            pi.qmp_file.close()
            pi.process.wait()
        else:
            for part in (start, look, wrong, join, pings, traffic, rekey, off, without_password, hidden, end):
                try:
                    part(pi)
                except (RuntimeError, OSError, ValueError, TypeError, IndexError) as e:
                    check(False, f"{part.__name__}: {type(e).__name__}: {e}")
            print("all is well" if not failed else f"{failed} FAILED", flush=True)
    finally:
        pi.process.terminate()
        pi.process.wait()
    return failed != 0


if __name__ == "__main__":
    a = sys.argv[1:]
    sys.exit(inside(a[1:]) if a[:1] == ["--inside"] else outside(a))
