#!/usr/bin/env python3
"""The USB microphone of a Pi that runs, from end to end: what goes into mic.sock must come out on the SD card, sample for sample.

  gomic-live.py [FOLDER]    in the container of a running Pi, FOLDER is the Pi's: /pi if nothing is said. Takes about a minute

It records with the Pi's own shell (record SECONDS FILE), pulls the microphone out and plugs it in again, and presses its buttons.
Nobody else may use the microphone or the serial port meanwhile. The recordings stay on the card, as gomic-*.wav.
It ends with 0 only if every line says ok."""
import json, math, os, random, re, socket, struct, subprocess, sys, threading, time

RATE, PROMPT, MIC = 48000, "flow> ", "/machine/peripheral/mic"
failed = 0


def say(good, text):
    global failed
    failed += not good
    print(("ok     " if good else "FAILED ") + text, flush=True)


def connect(name, seconds=10):
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(seconds)
    s.connect(name)
    return s


def qmp(command, **arguments):
    with connect("qmp.sock") as s, s.makefile("rw") as f:
        f.readline()
        for c in ({"execute": "qmp_capabilities"}, {"execute": command, "arguments": arguments}):
            f.write(json.dumps(c) + "\n")
            f.flush()
            while not {"return", "error"} & set(answer := json.loads(f.readline())):
                pass
            if "error" in answer:
                raise RuntimeError(f"QEMU, {command}: {answer['error']['desc']}")
    return answer["return"]


def read(name): return qmp("qom-get", path=MIC, property=name)
def put(name, value): qmp("qom-set", path=MIC, property=name, value=value)


def ask(command, seconds=20):
    """What the Pi's shell answers, without the lines of its log that come in between."""
    with connect("serial.sock", seconds) as s:
        s.sendall(b"\x15" + command.encode() + b"\n")
        got = b""
        while True:
            got += (piece := s.recv(65536))
            if not piece:
                raise RuntimeError("the Pi went off")
            text = re.sub(rb"[^\n]*\r\x1b\[K", b"", got).decode(errors="replace").replace("\r", "")
            _, asked, answer = text.partition(PROMPT + command + "\n")
            if asked and re.search(r"(^|\n)" + PROMPT + "$", answer):
                return "".join(l for l in answer[:-len(PROMPT)].splitlines(True) if not re.match(r"\[ *\d+\.\d\] |flow> $", l))


def state(): return json.loads(ask("state"))


def wait_for(what, found, seconds=15):
    end = time.time() + seconds
    while not (r := found()):
        if time.time() > end:
            raise RuntimeError(f"no {what} after {seconds} s")
        time.sleep(0.2)
    return r


def speak(data):
    """The microphone takes no more than it has room for, so this lasts as long as the sound. Whoever closes the socket before
    the microphone has read everything loses the rest: first say that this was all, then wait until the other side closes."""
    with connect("mic.sock", 60) as s:
        s.sendall(data)
        s.shutdown(socket.SHUT_WR)
        s.recv(1)


def record(seconds):
    """Starts a recording. Returns a function that waits for its end and brings the samples."""
    name, said, start = f"gomic-{time.time_ns() // 10 ** 8 % 10 ** 9}.wav", [], time.time()
    t = threading.Thread(target=lambda: said.append(ask(f"record {seconds} {name}", seconds * 4 + 30)))
    t.start()

    def end():
        t.join()
        took = time.time() - start
        if not said or "stopped" in said[0] or "seconds" not in said[0]:
            raise RuntimeError(f"record: {said}")
        wav = subprocess.run(["mcopy", "-n", "-i", "card.img@@4M", f"::{name}", "-"], check=True, capture_output=True).stdout
        kind, channels, rate, _, _, bits = struct.unpack("<HHIIHH", wav[20:36])
        assert (wav[:4], wav[36:40], kind, channels, rate, bits) == (b"RIFF", b"data", 1, 2, RATE, 16), wav[:44]
        return wav[44:], took
    return end


def noise(seconds, seed):
    """Random, and left is not right: a sample that is lost, doubled or swapped cannot hide in it. It ends 5 frames into a packet."""
    return b"\1\2\3\4" + random.Random(seed).randbytes((int(RATE * seconds) + 4) * 4)


def exact(what, seconds, seed):
    data, before = noise(seconds, seed), {n: read(n) for n in ("dropped", "cut")}
    end = record(seconds + 3)
    time.sleep(1)
    speak(data)
    heard, took = end()
    at = next((i for i in range(0, len(heard), 4) if heard[i:i + 4] != bytes(4)), len(heard))
    part = heard[at:at + len(data)]
    wrong = next((i // 4 for i in range(0, len(data), 4) if part[i:i + 4] != data[i:i + 4]), None)
    quiet = not any(heard[at + len(data):])
    dropped, cut = (read(n) - before[n] for n in ("dropped", "cut"))
    say(wrong is None and quiet and not dropped and not cut,
        f"{what}: {seconds} s of noise, on the card after {at / 4 / RATE:.2f} s of silence: "
        + (f"every one of {len(data) // 4} samples is right, left and right" if wrong is None else f"sample {wrong} is wrong")
        + ("" if quiet else ", and something comes behind it") + (f", but the microphone dropped {dropped}" if dropped else "")
        + (f", but a real microphone would have lost {cut} packets: the Pi has too little room for them" if cut else "")
        + f"; {len(heard) / 4 / RATE:.0f} s took {took:.1f} s")


def hears(hz):
    """Plays a tone, at most 10 s, until the Pi says so. It takes the last 18 pictures or so into account: on a busy computer that is some seconds."""
    values = (round(16000 * math.sin(2 * math.pi * hz * i / RATE)) for i in range(RATE // 2))
    half_a_second = b"".join(struct.pack("<hh", v, v) for v in values)
    with connect("mic.sock", 60) as s:
        for _ in range(20):
            s.sendall(half_a_second)
            heard = state()["sound"]
            if good := abs(heard["peak_hz"] - hz) < 50 and heard["level"] > 0.05:
                break
        s.shutdown(socket.SHUT_WR)
        s.recv(1)
    say(good, f"a tone of {hz} Hz: the Pi hears {heard['peak_hz']} Hz, level {heard['level']}")


def main():
    mic = wait_for("microphone in the Pi", lambda: (m := state()["mic"])["there"] and m)
    wait_for("Pi that listens", lambda: read("streaming"))      # false for a moment if the computer has far too much to do
    rate = read("rate")
    say((mic["name"], mic["rate"], mic["channels"], rate) == ("Samson Go Mic", RATE, 2, RATE),
        f"the Pi says: {mic['name']}, {mic['rate']} Hz, {mic['channels']} channels; the microphone: {rate} Hz, and the Pi listens")
    before = time.time(), read("frames"), state()["mic"]["frames"]
    time.sleep(4)
    after = time.time(), read("frames"), state()["mic"]["frames"]
    took, given, came = (b - a for a, b in zip(before, after))
    # On a busy computer the emulated Pi stands still at times. It makes up for 100 ms of that, for the rest it is late: nothing is lost
    say(0.5 < given / took / RATE < 1.05 and abs(given - came) < RATE / 4,
        f"the microphone gave {given} samples in {took:.1f} s ({given / took / RATE * 100:.1f} % of {RATE} a second), "
        f"and the Pi has {came} more (it was asked a moment later)")

    exact("recorded", 5, 1)

    # A packet of the real one may have 49 samples. If its clock is 0.1 % faster than the Pi's, 48 of the 1000 packets in a second do.
    # A Pi without room for them would lose these packets. The emulated one sends the rest later and counts them as "cut"
    options = {n: read(n) for n in ("chardev", "buffer", "latency", "drift")}
    put("drift", 1000)
    try:
        exact("its clock is 0.1 % faster", 3, 3)
    finally:
        put("drift", options["drift"])

    hears(440)
    hears(2000)

    plugged = qmp("human-monitor-command", **{"command-line": "info usb"})
    port = re.search(r"Port ([\d.]+),[^\n]*ID: mic\b", plugged)[1]
    qmp("device_del", id="mic")
    wait_for("Pi that notices it", lambda: not state()["mic"]["there"])
    say(True, "pulled out: the Pi says that there is no microphone")
    qmp("device_add", driver="usb-gomic", id="mic", bus="xhci.0", port=port, **options)
    wait_for("microphone in the Pi again", lambda: state()["mic"]["there"])
    exact("plugged in again", 3, 2)

    gain = [state()["mic"]["gain"]]
    for name in ("volume-up", "volume-down"):
        put(name, True)
        time.sleep(0.3)
        put(name, False)
        wait_for(f"answer to {name}", lambda: state()["mic"]["gain"] != gain[-1], 5)
        time.sleep(0.3)                                         # it changes once, and not again
        gain.append(state()["mic"]["gain"])
    say(gain[0] < gain[1] > gain[2] == gain[0],
        f"its buttons, up and down: the gain of the Pi goes from {gain[0]} to {gain[1]} dB and back to {gain[2]}")


if __name__ == "__main__":
    os.chdir(sys.argv[1] if sys.argv[1:] else "/pi")            # a socket's path has at most 107 characters
    try:
        main()
    except Exception as e:
        say(False, f"it broke off: {type(e).__name__}: {e}")
    print("all passed" if not failed else f"{failed} failed")
    sys.exit(bool(failed))
