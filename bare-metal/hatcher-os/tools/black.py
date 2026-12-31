"""The MQTT broker from the side of black, for ../record and ../shelf: Mosquitto's own two programs do the talking. MOSQUITTO="docker exec -i NAME" in front of them: the broker of an emulated Pi"""
import atexit, os, queue, shutil, subprocess, threading, time

BEFORE = os.environ.get("MOSQUITTO", "").split()


def listen(host, topics, trouble=lambda what: None):
    """Endless: (retained, topic, bytes) for each message, and None when there was none for half a second"""
    if not BEFORE and not shutil.which("mosquitto_sub"): raise SystemExit("there is no mosquitto_sub here. On Ubuntu: apt install mosquitto-clients")
    q = queue.Queue(1000)

    def hear():
        said = None
        while True:                                     # in hex: a line that somebody sends in a message must not look like a message
            p = subprocess.Popen([*BEFORE, "mosquitto_sub", "-h", host, "-F", "%r %t %x", *(x for t in topics for x in ("-t", t))], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")
            atexit.register(p.terminate)
            for line in p.stdout:
                said = None
                try: old, rest = line.rstrip("\n").split(" ", 1); topic, _, text = rest.rpartition(" "); one = old == "1", topic, bytes.fromhex(text)
                except ValueError: trouble(f"a line that is no message: {line[:100]!r}"); continue      # nobody would notice that it has become deaf
                q.put(one)
            why = p.stderr.read().strip() or f"mosquitto_sub has ended with {p.wait()}"
            if why != said: said = why; trouble(why)
            time.sleep(2)

    threading.Thread(target=hear, daemon=True).start()
    while True:
        try: yield q.get(timeout=.5)
        except queue.Empty: yield None


def tell(host, topic, text, retained=False):
    """True: the broker has it"""
    try: return subprocess.run([*BEFORE, "mosquitto_pub", "-h", host, "-q", "1", "-t", topic, "-s" if text else "-n", *(["-r"] if retained else [])], input=text.encode(), capture_output=True, timeout=5).returncode == 0
    except subprocess.TimeoutExpired: return False
