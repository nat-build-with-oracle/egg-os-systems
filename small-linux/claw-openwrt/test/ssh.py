#!/usr/bin/env python3
"""The way in over SSH, in the emulator (#194): with the right key, and in no other way.
  ssh.py with SYSTEM      a package for the emulator, on trial, its root made with SSH_KEYS=.work/prove/ssh/right.pub (ssh-keygen -t ed25519; "foreign" beside it is a key that the package does not know)
  ssh.py without SYSTEM   one without keys: nobody listens
CLAW_LINUX_WORK is .work of this folder"""
import importlib.machinery, importlib.util, os, pathlib, re, subprocess, sys, time
HERE = pathlib.Path(__file__).resolve().parent.parent; what, system = sys.argv[1:]; os.environ["CLAW_LINUX_WORK"] = str(HERE / ".work"); os.environ["BROWSER_LINUX_NAME"] = "browser-claw-ssh-" + what; sys.dont_write_bytecode = True
l = importlib.machinery.SourceFileLoader("claw_run", str(HERE.parent / "claw-linux/run")); r = importlib.util.module_from_spec(importlib.util.spec_from_loader("claw_run", l)); l.exec_module(r); sh = r.shell; bad = 0; PI = "10.0.5.15"
def tell(good, text): globals().__setitem__("bad", bad + (not good)); print("ok  " if good else "BAD ", what + ":", text, flush=True)
def until(f, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if x := f(): return x
        except (TimeoutError, OSError): pass
        time.sleep(.5)
def room(command, seconds=60):                                 # in the computer beside the Pi
    try: p = subprocess.run(["docker", "exec", "-u", "0", r.NAME, "sh", "-c", command], capture_output=True, text=True, timeout=seconds, stdin=subprocess.DEVNULL); return p.returncode, p.stdout + p.stderr
    except subprocess.TimeoutExpired: return 124, "no end"
def ssh(command="", key="right", more="", seconds=60): return room(f"ssh -F none -o IdentitiesOnly=yes -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR -o ConnectTimeout=20 {f'-i /tmp/{key}' if key else '-o PubkeyAuthentication=no'} {more} root@{PI} {command}", seconds)
KNOCK = """import functools, socket, sys, time; print = functools.partial(print, flush=True)
s = socket.socket(); s.settimeout(6); s.bind((sys.argv[1], 0))
try: s.connect((sys.argv[2], int(sys.argv[3]))); print("connected"); print(s.recv(7).decode() or "closed"); time.sleep(float(sys.argv[4]))
except OSError as e: print(type(e).__name__)"""
knock = lambda at=PI, port=22, me="0.0.0.0", stay=0: f"python3 -I /tmp/knock.py {me} {at} {port} {stay}"
free = lambda: int(sh("sed -n 's/^MemAvailable: *\\([0-9]*\\).*/\\1/p' /proc/meminfo")) / 1024
listeners = lambda: sorted({("" if set(x.split()[1].split(":")[0]) == {"0"} else "inside " if x.split()[1].startswith("0100007F:") else "?? ") + str(int(x.split()[1].split(":")[1], 16)) for f in ("tcp", "tcp6") for x in sh(f"cat /proc/net/{f}").splitlines()[1:] if x.split()[3] == "0A"})
try:
    r.rm(); r.new(system=system); r.power(True); r.plug(); until(lambda: "START: " in r.serial(), 240); until(lambda: "STATE: NO ADAPTER" in r.serial(), 90); r.unplug(); time.sleep(1); r.plug()
    tell(until(lambda: "door: there" in sh("cat /run/state/line"), 120), "the Pi is in the network"); time.sleep(8)
    subprocess.run(["docker", "exec", "-i", "-u", "0", r.NAME, "sh", "-c", "cat > /tmp/knock.py"], input=KNOCK, text=True, check=True)
    if what == "without":
        tell(listeners() == [], f"no program listens: {listeners()}"); until(lambda: "TALK: listening" in sh("dmesg | grep TALK"), 60); time.sleep(20); print(f"     memory available: {free():.1f} MB"); tell(sh("ls /tmp/ssh /run/state/ssh /etc/dropbear 2>/dev/null; pidof visitors dropbear").strip() == "", "no host key, no visitors")
        tell(room(knock())[1].split() == ["ConnectionRefusedError"] and "refused" in ssh("id")[1], "port 22: refused")
    else:
        room("cp /work/prove/ssh/right /work/prove/ssh/foreign /tmp/; chmod 600 /tmp/right /tmp/foreign"); until(lambda: "TALK: listening" in sh("dmesg | grep TALK"), 60); time.sleep(20); before = free()
        tell(listeners() == ["22", "inside 2200"], f"port 22, and dropbear behind it, inside the Pi only: {listeners()}")
        o = ssh("'id -u; cat /proc/self/oom_score_adj; readlink /proc/self/ns/net'"); tell(o[0] == 0 and o[1].split()[:2] == ["0", "500"], "the right key: root, and it goes first when the memory is short: " + " ".join(o[1].split())); tell(o[1].split()[-1:] == [sh("readlink /proc/1/ns/net").strip()], "in the system, not in the cage")
        for c, w in (("free", "Mem:"), ("top -bn1", "Load average"), ("dmesg", "claw: "), ("uci show", None), ("ps w", "keeper")):
            o = ssh(f"'{c}'"); tell(o[0] == 0 and (w is None or w in o[1]), f"{c}: {len(o[1].splitlines())} lines")
        o = room(f"(sleep 4; echo 'echo \"I am $0 at $(tty)\"'; sleep 2; echo exit) | ssh -tt -F none -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -o LogLevel=ERROR -i /tmp/right root@{PI}")[1].replace("\r", "")
        tell(re.search(r"I am -ash at /dev/pts/\d", o), "a real prompt with a terminal"); m = re.search(r"claw-openwrt, version (\S+)\. (\d+) MB free\n On trial: it restarts in (\d+) min \d+ s", o); tell(m, "it says what it is and how long the trial goes on: " + (m[0].replace("\n", " |") if m else o[-500:])); print("\n".join("     " + x for x in o.splitlines()[:22]))
        o = ssh("id", "foreign"); tell(o[0] == 255 and "Permission denied (publickey)" in o[1] and "uid" not in o[1], "a foreign key: " + o[1].strip()[-60:])
        o = ssh("id", "", "-o PreferredAuthentications=none,password,keyboard-interactive -o BatchMode=yes"); tell(o[0] == 255 and "(publickey)" in o[1], "without a key: only a key is asked for, no password: " + o[1].strip()[-60:]); tell(sh("grep ^root: /etc/shadow").startswith("root:*:"), "and no password opens root")
        o = room(f"ssh -N -v -F none -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -i /tmp/right -L 9999:127.0.0.1:22 -R 9998:127.0.0.1:22 root@{PI} > /tmp/f 2>&1 & p=$!; sleep 5; {knock("127.0.0.1", 9999)}; kill $p; sleep 1; cat /tmp/f")[1]
        tell("Authenticated to" in o and "connected\nSSH" not in o and "administratively prohibited" in o, "nothing is passed on to another place"); tell(re.search("remote port forwarding failed|remote forward failure", o), "and nothing back"); tell(listeners() == ["22", "inside 2200"], "no new port on the Pi")
        port = "nc -w 4 {} 22 < /dev/null | head -c 7"
        o = room(knock())[1].split(); tell(o == ["connected", "SSH-2.0"], f"a neighbour is asked for a key: {o}"); sh("ip route add 10.9.9.0/24 dev $(ip route | sed -n 's/^10.0.5.*dev \\([^ ]*\\).*/\\1/p' | head -n 1)"); n = sh("dmesg | grep -c 'not from this network'")
        o = room("ip addr add 10.9.9.9/32 dev br0; " + knock(me="10.9.9.9"))[1].split(); tell(o in (["connected", "closed"], ["connected", "ConnectionResetError"]) and int(sh("dmesg | grep -c 'not from this network'")) > int(n), f"somebody from another network: closed before dropbear says a word: {o}"); tell("SSH" not in sh(port.format("127.0.0.1")), "from the Pi itself: closed")
        o = sh("term --run /bin/sh -c \"cage -p --permission-mode auto 'RUN nc -w 4 " + PI + " 22 < /dev/null | head -c 7; echo KNOCKED' < /dev/null 2>&1\"", 90); tell("KNOCKED" in o and "SSH-2.0" not in o, "from the cage of thClaws: no way there: " + " ".join(o.split())[-160:])
        mine = sh("cat /run/state/ssh").strip(); o = room(f"ssh-keyscan -t ed25519 {PI} 2>/dev/null | ssh-keygen -lf -")[1]; tell(re.fullmatch(r"SHA256:\S{43}", mine) and mine in o, "the host shows the key whose fingerprint is in the log: " + mine); tell(mine in sh("dmesg | grep 'claw: SSH'"), "it is in the log")
        sh("echo -n D > /run/talk/view"); tell(until(lambda: mine in sh("cat /run/talk/debug"), 15), "and on the page Debug"); (HERE / ".work/prove/ssh/debug.png").write_bytes(pathlib.Path(r.pi.picture()).read_bytes())
        tell(sh("ls -ln /tmp/ssh/host; ls -lnd /tmp/ssh").count("root") == 0 and sh("stat -c '%a %u' /tmp/ssh /tmp/ssh/host 2>/dev/null || ls -ln /tmp/ssh").split()[:1] in (["700"], ["total"]) and "Permission denied" in sh("term --run /bin/sh -c 'cat /tmp/ssh/host 2>&1'"), "its private key: only root can read it")
        old = HERE / ".work/prove/ssh/last-host"; last = old.read_text() if old.exists() else ""; tell(mine.startswith("SHA256:") and last != mine, f"not the key of the last start: {last or 'there was none, so this says nothing yet'}"); old.write_text(mine)
        none = free(); room(f"for i in 1 2 3 4 5 6 7 8; do {knock(stay=25)} > /tmp/n$i 2>&1 & done; sleep 6"); o = room("cat /tmp/n? | grep -ac SSH-2.0")[1].strip(); five = free(); tell(o == "5" and "too many at once" in sh("dmesg | tail -n 40"), f"eight at once: {o} of them get in, the others are closed"); time.sleep(26); tell(ssh("true")[0] == 0, "and afterwards there is room again")
        room(f"ssh -tt -F none -o UserKnownHostsFile=/dev/null -o StrictHostKeyChecking=no -i /tmp/right root@{PI} sleep 12 > /dev/null 2>&1 & sleep 5"); one = free(); print(f"     memory available: {before:.1f} MB before the first visitor, {none:.1f} after the tests, {one:.1f} with one inside, {five:.1f} with five who knock"); print("     " + " | ".join(l.strip() for l in sh("for p in $(pidof visitors); do sed -n 's/^VmRSS/visitors/p' /proc/$p/status; done; for p in $(pidof dropbear); do sed -n 's/^Pss:/dropbear/p' /proc/$p/smaps_rollup; done").splitlines()))
        v = sh("pidof visitors").split(); sh("kill -9 $(cat /tmp/ssh/pid)"); tell(until(lambda: ssh("id -u")[1].strip() == "0" and sh("pidof visitors").split() != v, 30) and mine == sh("cat /run/state/ssh").strip(), "dropbear is killed: it comes back by itself, with the same host key"); tell("door: there" in sh("cat /run/state/line") and "TALK: listening" in sh("dmesg | grep TALK"), "all the rest goes on"); print("     the log: " + " | ".join(re.sub(r"^\[ *[\d.]+\] ", "", x)[:120] for x in sh("dmesg | grep -iE 'SSH|auth|\\] \\[[0-9]' | head -n 9").splitlines()))
except Exception as e: tell(False, "stopped: " + repr(e)[-600:])
finally: r.rm()
sys.exit(bad > 0)
