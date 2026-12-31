#!/usr/bin/env python3
"""Does the loader stop by itself, before it has loaded its system? Many starts of the card from ./build in emulated Pis, and what each stop looked like. In the emulator only.

  tools/stops.py [--pis 8] [--starts 15] [--on memory | disk] [--with stick | cable] [--slow WHAT]

--on memory     the files of the Pis lie in /dev/shm, so that no disk can hold the emulator up. disk: in .work/
--slow stand:S  the whole emulator stands still for S seconds, once in each start, at a random moment of the first second (SIGSTOP). S may be 3,14,17: they take turns
--slow disk:B   the card, and what the emulator has not used so far of its own program, are not in the memory of the computer any more, and it may read B bytes/s from the disk (needs --on disk). B may be a list, too
--slow cpu:C    the emulator gets C processors, 0.1 for example
--slow hang     to compare: the emulator runs well, and the loader gets an endless loop written to where it is just then

Only processes of its own get slowed down. A stop is a second "net-boot-pi v" at the serial port before START. For each one: the last line before it, the loader's clock when it is back,
and what the thread of the emulator that plays the processor did in the silence. If it used no processor for a second, the computer held it up; if it used all of one, it is the loader that goes
round in a circle. (A loader that sleeps well uses little, too, but then its other tasks go on and the watchdog gets its food.) The logs of the stops: .work/stops/
./build first."""
import argparse, collections, importlib.machinery, importlib.util, json, os, pathlib, random, re, shutil, signal, socket, subprocess, sys, tempfile, time

sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parent.parent
WORK, OUT = LAB / ".work", LAB / ".work/stops"
BANNER, SILENT = "net-boot-pi v", 5                     # the way into a Wi-Fi is silent for 3.5 s, and that is no stop


def arguments():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--pis", type=int, default=8); p.add_argument("--starts", type=int, default=15); p.add_argument("--on", choices=("memory", "disk"), default="memory")
    p.add_argument("--with", dest="way", choices=("stick", "cable"), default="stick"); p.add_argument("--slow", default="no"); p.add_argument("--one", nargs=3, help=argparse.SUPPRESS)
    a = p.parse_args(); a.how, _, a.values = a.slow.partition(":"); a.values = [float(v) for v in a.values.split(",") if v]
    if a.how not in ("no", "hang", "stand", "disk", "cpu") or (a.how in ("stand", "disk", "cpu")) != bool(a.values): p.error("--slow stand:S, disk:B, cpu:C or hang")
    if a.how == "disk" and a.on != "disk": p.error("--slow disk needs --on disk")
    return a


def ask(command, **more):                               # QMP without the patience of ./run. Returns the answer and how long it took
    begin = time.time()
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(100); s.connect("qmp.sock"); f = s.makefile("rw"); f.readline()
        for c in ({"execute": "qmp_capabilities"}, {"execute": command, "arguments": more}):
            f.write(json.dumps(c) + "\n"); f.flush()
            while not {"return", "error"} & set(answer := json.loads(f.readline())): pass
    return answer.get("return"), time.time() - begin


def where(): return re.search(r"PC=(\w+)", ask("human-monitor-command", **{"command-line": "info registers"})[0])[1]


def threads(pid):                                       # of QEMU, over one second: which state, how much processor (ms), how many pages had to come from a disk since its start, and where in the kernel it waits
    def look():
        found = {}
        for t in pathlib.Path(f"/proc/{pid}/task").iterdir():
            try:
                v = (t / "stat").read_text().rpartition(") ")[2].split()
                found[(t / "comm").read_text().strip()] = v[0], (int(v[11]) + int(v[12])) * 1000 // os.sysconf("SC_CLK_TCK"), int(v[9]), (t / "wchan").read_text()
            except OSError: pass                        # it has just ended
        return found
    a = look(); time.sleep(1); b = look(); return {n: [b[n][0], b[n][1] - a[n][1], *b[n][2:]] for n in b if n in a and (n.startswith(("CPU 0", "qemu")))}


def endless():                                          # "b ." to where the first core is, over the emulator's door for gdb
    ask("human-monitor-command", **{"command-line": "gdbserver unix:gdb.sock,server=on,wait=off"})
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(20); s.connect("gdb.sock"); f = s.makefile("rwb", 0)
        def say(what):
            f.write(b"$%s#%02x" % (what, sum(what) % 256))
            while f.read(1) != b"$": pass
            got = b""
            while (c := f.read(1)) != b"#": got += c
            f.read(2); f.write(b"+"); return got
        say(b"?"); pc = int.from_bytes(bytes.fromhex(say(b"g")[32 * 16:33 * 16].decode()), "little")
        if say(b"M%x,4:00000014" % pc) != b"OK": raise ValueError("the loop is not written")
        say(b"D")
    return f"{pc:016x}"


def one(a, place, number, key):
    os.environ.update(NET_BOOT_WORK=place, NET_BOOT_KEYS=f"{place}/keys", NET_BOOT_NAME=f"net-boot-{pathlib.Path(place).name.lower().replace('_', '-')}-{number}")
    l = importlib.machinery.SourceFileLoader("run", str(LAB / "run")); pi = importlib.util.module_from_spec(importlib.util.spec_from_loader("run", l)); l.exec_module(pi)
    pi.WAIT = 600; sh = pi.sh; value = a.values[int(number) % len(a.values)] if a.values else None
    if a.how == "disk":
        dev = os.stat(place).st_dev; at = pathlib.Path(f"/sys/dev/block/{os.major(dev)}:{os.minor(dev)}").resolve(); disk = f"/dev/{(at.parent if (at / 'partition').exists() else at).name}"
        tools = sh(LAB / "build", "tools-name").stdout.strip(); program = pathlib.Path(place, f"qemu-{number}"); inside = sh("docker", "run", "--rm", tools, "sh", "-c", "command -v qemu-system-aarch64").stdout.strip()
        with program.open("wb") as f: subprocess.run(["docker", "run", "--rm", tools, "cat", inside], stdout=f, check=True)
        program.chmod(0o755)
        def limited(*c, check=True): return sh(*c[:2], "--device-read-bps", f"{disk}:{int(value)}", "-v", f"{program}:{inside}:ro", *c[2:], check=check) if c[:2] == ("docker", "run") else sh(*c, check=check)
        pi.sh = limited
    try:
        pi.new("server = 10.0.5.2", "system = p-stops", f"key = {key}", "wifi_name = flow-lab", "wifi_password = starry-night"); pi.server(); os.chdir(pi.RUN)
        if a.how == "cpu": sh("docker", "update", "--cpus", value, pi.NAME)
        for n in range(a.starts):
            r = dict(pi=int(number), start=n, slow=a.how, value=value, silences=[]); card = pi.RUN / "card.img"; card.read_bytes()
            if a.how == "disk": program.read_bytes()
            if a.values and a.how == "stand": r["value"] = value = a.values[(n + int(number)) % len(a.values)]
            (pi.RUN / "serial.log").unlink(missing_ok=True); pi.power(True, "1280x720", "-S", "-name", "pi,debug-threads=on")
            pi.stick() if a.way == "stick" else pi.plug()
            if a.how == "disk":
                for cold in card, program:              # of the program, what it has not used so far
                    with cold.open("rb") as f: os.fsync(f.fileno()); os.posix_fadvise(f.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
            qemu = int(next(x.split()[0] for x in sh("docker", "top", pi.NAME, "-eo", "pid,comm").stdout.splitlines() if "qemu-system" in x))
            pi.qmp("cont"); begin = last = time.time(); size = 0; strike = None; asked = False; done = False
            while time.time() - begin < 200:
                text = pi.serial(); t = time.time()
                if len(text) != size:
                    if size and t - last > 3: r["silences"].append(round(t - last, 1))
                    size, last, asked = len(text), t, False
                if "START: p-stops" in text: done = True; break
                if a.how in ("stand", "hang") and BANNER in text:
                    if strike is None: strike = t + random.random()
                    if strike and t >= strike:
                        strike = 0; r["struck_after"] = (text.strip().splitlines() or [""])[-1]
                        if a.how == "hang": r["loop_at"] = endless()
                        else: os.kill(qemu, signal.SIGSTOP); r["answers"] = [[None, None, threads(qemu)]]; time.sleep(max(0, value - 1)); os.kill(qemu, signal.SIGCONT)      # threads() takes a second, and has to look now: afterwards the thread catches up, and that looks like an endless loop
                if size and not asked and t - last > SILENT:
                    asked = True; took = ask("query-status")[1]; r.setdefault("answers", []).append([round(took, 2), where(), threads(qemu)]); r.setdefault("at", []).append(round(t, 1))
                time.sleep(.01)
            text = pi.serial(); parts = re.split(r"(?m)^logger: Circle [^\n]*\n(?=\[ *[\d.]+\] net-boot-pi v)", text)[1:]
            r.update(done=done, seconds=round(time.time() - begin, 1), version=(re.findall(r"net-boot-pi (v\S+)", text) or ["?"])[0], stops=[
                dict(last=(p.strip().splitlines() or ["?"])[-1], back=float(re.match(r"\[ *([\d.]+)", q)[1])) for p, q in zip(parts, parts[1:])], fault=[x for x in text.splitlines() if "itself has a fault" in x or "assertion failed" in x])
            if r["stops"] or not done: shutil.copy(pi.RUN / "serial.log", OUT / f"{a.how}-{a.on}-{a.way}-{number}-{n}.log")
            print("RESULT " + json.dumps(r), flush=True); pi.power(False)
    finally: pi.rm()


def main():
    a = arguments()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    if a.one: return one(a, *a.one)
    OUT.mkdir(parents=True, exist_ok=True); (WORK / "runs").mkdir(exist_ok=True)
    place = pathlib.Path(tempfile.mkdtemp(prefix="stops-", dir="/dev/shm" if a.on == "memory" else WORK / "runs")); running = []
    try:
        env = {**os.environ, "NET_BOOT_KEYS": str(place / "keys")}; made = subprocess.run([LAB / "build", "key"], env=env, capture_output=True, text=True, check=True).stdout
        (place / "serve").mkdir(); (place / "out").mkdir(); subprocess.run([LAB / "build", "pack", "egg", "--name", "p-stops"], env=env, stdout=subprocess.DEVNULL, check=True)
        shutil.copytree(WORK / "serve/p-stops", place / "serve/p-stops"); shutil.copy(WORK / "out/net-boot-pi.img", place / "out")
        begin = time.time(); log = (OUT / f"{a.how}-{a.on}-{a.way}.jsonl").open("w+")
        for n in range(a.pis): running.append(subprocess.Popen([sys.executable, "-B", __file__, *sys.argv[1:], "--one", place, str(n), made.split("key = ")[1].strip()], stdout=log))
        bad = sum(p.wait() != 0 for p in running); log.seek(0); all_ = [json.loads(l[7:]) for l in log if l.startswith("RESULT ")]
    finally:
        for p in running: p.terminate() if p.poll() is None else None
        for p in running: p.wait()
        shutil.rmtree(place, ignore_errors=True)
    print(f"{all_[0]['version'] if all_ else '?'}, files in {a.on}, {a.way}, slow: {a.slow}. {len(all_)} starts in {time.time() - begin:.0f} s, load {os.getloadavg()[0]:.0f}, in the emulator")
    for value in sorted({r["value"] for r in all_}, key=lambda v: v or 0):
        of = [r for r in all_ if r["value"] == value]; stops = [s for r in of for s in r["stops"]]; busy = [x[2]["CPU 0/TCG"] for r in of if r["stops"] for x in r.get("answers", [])[:1] if "CPU 0/TCG" in x[2]]
        print(f"  {'' if value is None else f'{value:g}: '}{len(of)} starts, {sum(bool(r['stops']) for r in of)} with a stop, {sum(not r['done'] for r in of)} that never loaded the system, {sum(bool(r['fault']) for r in of)} with a fault; "
              f"longest silence {max([0, *(x for r in of for x in r['silences'])])} s")
        for last, many in collections.Counter(re.sub(r"^\[ *[\d.]+\] ", "", s["last"])[:70] for s in stops).most_common(): print(f"      {many} x last line \"{last}\"")
        if stops: print(f"      back at {min(s['back'] for s in stops)} to {max(s['back'] for s in stops)} s of the loader's clock; in one second of the silence the thread of its processor worked {sorted(b[1] for b in busy)} ms, waiting in {dict(collections.Counter(b[3] for b in busy))}")
    if bad or len(all_) != a.pis * a.starts: sys.exit(f"{bad} of the Pis ended with an error, {len(all_)} of {a.pis * a.starts} starts")


if __name__ == "__main__": main()
