#!/usr/bin/env python3
"""measure.py ADDRESS [MINUTES]: how fast a real Pi is. Asks http://ADDRESS/state every two seconds for so many minutes (10), and prints a table in Markdown, with what
to try next. ADDRESS stands on the second line of the Pi's screen, and is something like 192.168.7.50.

Start the Pi again, start this, and say the same sentence now and then: at the beginning, after 5 minutes, and near the end."""
import http.client, json, math, sys, time, urllib.error, urllib.request

EVERY = 2                                                      # seconds
LOST = OSError, ValueError, KeyError, http.client.HTTPException                        # the last one: an answer that ends too early


def ask(address, what, seconds=5):
    with urllib.request.urlopen(f"http://{address}/{what}", timeout=seconds) as r:
        return r.read().decode(errors="replace")


def look(address):
    """What counts of one answer. An older version of the system does not tell all of it: None"""
    s = json.loads(ask(address, "state"))
    screen, speech, chip, monitor = s["screen"], s["speech"]["by"], s.get("processor", {}), s.get("monitor", {})
    pi = next((w for w in speech if w["name"] == "Pi"), None)
    times = s.get("times", {})
    return {"at": time.monotonic(), "up": s["up"], "version": s["version"], "board": s["board"], "size": f"{screen['width']}x{screen['height']}", "fps": screen["fps"], "ms": screen["ms"],
            "cell": screen["cell"], "speaking": s["sound"]["speaking"] or bool(pi and pi["busy"]), "written": pi["written"] if pi else 0, "sentence": pi["ms"] / 1000 if pi else None,
            "mhz": chip.get("mhz") or None, "core": chip.get("core") or None, "weak": chip.get("weak"), "hot": chip.get("hot"), "degrees": s["temperature"], "turn": monitor.get("turn"), "wanted": monitor.get("wanted"),
            "held": times.get("quiet", {}).get("held") or times.get("held")}       # while text is written each picture may stay longer, on purpose


def usual(values):
    values = sorted(v for v in values if v is not None)
    return values[len(values) // 2] if values else None


def show(value, places=0): return "-" if value is None else f"{value:.{places}f}"


def held(looks):
    """In these looks: how many of 100 pictures stayed for one turn of the monitor, for two, and so on"""
    if len(looks) < 2 or not looks[0]["held"] or not looks[-1]["held"]:
        return None
    n = [b - a for a, b in zip(looks[0]["held"], looks[-1]["held"])]
    if min(n) < 0 or not sum(n):                               # somebody typed "times new", or this version does not count it
        return None
    return {i: 100 * v / sum(n) for i, v in enumerate(n) if v}


def row(name, before, looks):
    """looks: the last minute of this row, for what changes slowly. before: all since the row above, for what happens only now and then: that somebody speaks"""
    if not looks:
        return {"name": name}
    texts = [l["sentence"] for l in before if l.get("new")]
    return {"name": name, "quiet": usual(l["fps"] for l in looks if not l["speaking"]), "speaking": usual(l["fps"] for l in before if l["speaking"]), "sentence": texts[-1] if texts else None,
            "mhz": min((l["mhz"] for l in looks if l["mhz"]), default=None), "degrees": max(l["degrees"] for l in looks), "ms": usual(l["ms"] for l in looks),
            "cell": usual(l["cell"] for l in looks), "held": held(looks)}


def advice(rows, looks, log):
    """The table of issue #127"""
    first, last = rows[0], rows[-1]
    weak = "too little voltage" in log or (looks[-1]["weak"] or 0) > 0
    hot = "are too hot" in log or (looks[-1]["hot"] or 0) > 0
    a, b = first.get("quiet"), last.get("quiet")
    turn, wanted = looks[-1]["turn"], looks[-1]["wanted"] or 60
    hz = 1000 / turn if turn else 60                           # a 4K monitor gets 30 from the Pi, and flow.txt may want less
    goal = hz / max(1, math.ceil(hz / wanted - .05))           # each picture stays for whole turns, as in src/core/pace.c: 75 Hz are 37.5 pictures and not 60
    stayed = last.get("held") or {}                            # an older version trembles, and so does this one if many pictures are late
    trembles = max(stayed.values(), default=0) < 95
    said = []
    if weak: said.append("Too little voltage: the firmware slows the processor down. A better power supply, before anything else. Then measure again.")
    if hot or (a and b and b < a * .95):
        said.append(("FPS falls after some minutes" if a and b and b < a * .95 else "It gets too hot") + (", and it is too hot" if hot and a and b and b < a * .95 else "")
                    + (": a heat sink or a fan, and on a 3 A+ temp_soft_limit=70 under [pi3+] in config.txt." if hot else ", but the Pi says nothing of heat: look at the degrees and MHz."))
    if (looks[-1].get("core") or 999) < 350 and "Pi 3" in looks[-1].get("board", ""):
        said.append(f"What leads to the memory runs with {looks[-1]['core']} MHz, and 400 are usual on this board, so each picture takes longer. "
                    "Is there enable_uart=1 in config.txt? Add core_freq_fixed=1, or take it out.")
    if b is None: said.append("No picture was counted while it was quiet: be silent for a while.")
    elif b >= goal * .98: said.append(f"FPS stays at {b:.0f}, as fast as wanted: drawing is fast enough. Nothing to try here; go on with #128 and #129.")
    elif b >= 30.5 and trembles: said.append("FPS between 30 and 59, and not all pictures stay for the same time, so it trembles. Try fps = 30 in flow.txt.")
    else: said.append(f"FPS of {b:.0f}, and {goal:.0f} are wanted: too much work for a picture. Try screen = 960x540 in flow.txt: 56 % of the pixels, softer letters.")
    c = last.get("speaking")
    if b and c and c < b * .95: said.append(f"While somebody speaks it is slower: {c:.0f} and not {b:.0f}. That is meant to be so: then the text gets more of the processor.")
    return said


def main(address, minutes):
    try:
        looks = [look(address)]
    except LOST as e:
        sys.exit(f"nobody answers at http://{address}/state as this system does: {e}")
    begin, l = looks[0]["at"], looks[0]
    print(f"{l['board']}, version {l['version']}, {l['size']}. It asks for {minutes:g} min. Say the same sentence now and then", file=sys.stderr)
    if l["up"] > 120: print(f"this Pi runs for {l['up']:.0f} s already. For a good first row: start it again, then this", file=sys.stderr)
    lost, told = 0, begin
    while time.monotonic() - begin < minutes * 60:
        time.sleep(EVERY)
        try:
            l = look(address)
        except LOST:                                           # Wi-Fi: once in a while an answer gets lost
            lost += 1
            continue
        if l["up"] < looks[-1]["up"]: sys.exit("the Pi has started again meanwhile: none of this counts")
        l["new"] = l["written"] > looks[-1]["written"]         # a sentence has got its text since then
        looks.append(l)
        if l["at"] - told >= 30:
            told = l["at"]
            print(f"{(told - begin) / 60:4.1f} min: FPS {l['fps']:.1f}, {l['ms']:.1f} ms, soft part {l['cell']}, {show(l['mhz'])} MHz, {l['degrees']} degrees", file=sys.stderr)
    window = min(60, minutes * 60 / 3)                         # seconds for each row: the first ones, and the last ones before 5 and 10 minutes
    part = lambda a, b: [l for l in looks if a <= l["at"] - begin <= b]
    marks = [m for m in (5, 10) if m < minutes] + [minutes]
    rows, since = [row("after the start", part(0, window), part(0, window))], window
    for m in marks:
        rows.append(row(f"after {m:g} minute{'s' * (m != 1)}", part(since, m * 60 + EVERY), part(m * 60 - window, m * 60 + EVERY)))
        since = m * 60
    try:
        log = ask(address, "log", 20)
    except LOST:
        log = ""
    print(f"{l['board']}, version {l['version']}, {l['size']}, {len(looks)} answers{f', {lost} lost' if lost else ''}\n")
    print("| | FPS quiet | FPS speaking | seconds for a sentence | MHz | degrees | ms for a picture | soft part | turns of the monitor for a picture |\n|---|---|---|---|---|---|---|---|---|")
    for r in rows:
        turns = ", ".join(f"{i}{'+' * (i == 5)}: {v:.1f} %" for i, v in (r.get("held") or {}).items()) or "-"
        print(f"| {r['name']} | {show(r.get('quiet'), 1)} | {show(r.get('speaking'), 1)} | {show(r.get('sentence'), 1)} | {show(r.get('mhz'))} | {show(r.get('degrees'))} "
              f"| {show(r.get('ms'), 1)} | {show(r.get('cell'))} | {turns} |")
    print()
    for a in advice(rows, looks, log): print(f"- {a}")
    for line in log.splitlines():
        if "power:" in line or "too hot" in line: print(f"- The log says: {line}")


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3): sys.exit(__doc__)
    try:
        minutes = float(sys.argv[2]) if len(sys.argv) > 2 else 10
    except ValueError:
        sys.exit(__doc__)
    try:
        main(sys.argv[1].removeprefix("http://").strip("/"), minutes)
    except KeyboardInterrupt:
        sys.exit("stopped")
