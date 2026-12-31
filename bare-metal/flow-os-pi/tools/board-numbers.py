#!/usr/bin/env python3
"""board-numbers.py FOLDER COMMAND...: asks a real Pi over ssh for everything that says how fast it is. That takes some minutes, perhaps ten. COMMAND opens a shell on the Pi, for example

    tools/board-numbers.py first-run ssh 192.168.7.50

Each answer goes into a file of FOLDER, and a summary in Markdown to the screen. It changes nothing on the card. The picture jerks while "bench" runs, and speech
to text waits. "gpu" and "layer" are not in it: they can stop the board, so somebody has to be there. "pmu" can, too, but that is not likely: it comes last, when all else is
said. If the Pi does not answer any more after it, pull the plug and start it again. Nobody should speak in the first two minutes.
QUICK=1: everything short, only to see whether it works. How it is while somebody speaks: measure.py."""
import json, os, pathlib, re, shutil, subprocess, sys, time

QUICK = bool(os.environ.get("QUICK"))
RUNS = 5                                                       # of the same work. They should agree within 2 %
folder = command = None
began = time.monotonic()


def ask(name, *words, seconds=60):
    """One command on the Pi. What it says goes into FOLDER/name.txt, whole or not"""
    at = time.monotonic()
    try:
        r = subprocess.run([*command, *words], capture_output=True, text=True, timeout=seconds)
        text = r.stdout + (f"\n[ended with {r.returncode}] {r.stderr}" if r.returncode else "")
    except subprocess.TimeoutExpired as e:
        text = (e.stdout or b"").decode(errors="replace") + f"\n[no end after {seconds} s]"
    (folder / f"{name}.txt").write_text(text, encoding="utf-8")
    print(f"{time.monotonic() - began:5.0f} s  {' '.join(words)}: {time.monotonic() - at:.1f} s, {len(text.splitlines())} lines", flush=True)
    return text


def state(name, needed=True):
    text = ask(name, "state")
    try:
        return json.loads(text.strip().splitlines()[-1])
    except (ValueError, IndexError):
        if not needed: return None
        sys.exit(f"the Pi does not answer: {text.strip()[-300:] or 'nothing came'}")


def ways(text):
    """Of "bench flow": each way to draw -> ms for one picture"""
    return {" ".join(m[1].split()): float(m[2]) for m in re.finditer(r"^\s*(\d+\s+\d+ x \d+\s+\w+)\s+([\d.]+) ", text, re.M)}


def doubts(answers):
    """name -> what "bench flow" said. Why some of it says nothing about the speed of this Pi"""
    said, sums = [], {}
    for name, text in answers.items():
        said += [f"{name}: {line.strip()}" for line in text.splitlines() if "DOES NOT COUNT" in line]
        if not re.search("(?m)^(THIS DOES NOT COUNT|this counts)", text): said.append(f"{name}: it has not come to its end")
        for m in re.finditer(r"^\s*\d+\s+(\d+ x \d+) .* ([0-9a-f]{8})$", text, re.M): sums.setdefault(m[1], {}).setdefault(m[2], []).append(name)
    for size, by in sums.items():                              # the same pictures in all runs, whatever draws them
        if len(by) > 1: said.append(f"soft parts of {size}: not the same picture each time. " + ", ".join(f"{sum_} in {' '.join(dict.fromkeys(names))}" for sum_, names in by.items()))
    return said


def show(title, text, wanted=""):
    print(f"\n**{title}**\n")
    for line in text.splitlines():
        if line.strip() and re.search(wanted, line):
            print("    " + line)


def main():
    global folder, command
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    folder, command = pathlib.Path(sys.argv[1]), sys.argv[2:]
    if not shutil.which(command[0]):                           # the folder or the word ssh is missing
        sys.exit(f"there is no program {command[0]!r} here. Like this: tools/board-numbers.py first-run ssh 192.168.7.50")
    folder.mkdir(parents=True, exist_ok=True)
    wait = lambda seconds: time.sleep(seconds / 20 if QUICK else seconds)

    first, log = state("state-1"), ask("log-1", "log")
    for what in "mem", "ps", "usb", "net", "wifi", "mic", "loops":
        ask(what, what)
    ask("times-new", "times", "new")
    a = state("state-2")
    wait(60)
    b, quiet = state("state-3"), ask("times-quiet", "times")
    answers = {f"bench-{i + 1}": ask(f"bench-{i + 1}", "bench", "flow", "4" if QUICK else "100", seconds=600) for i in range(RUNS)}
    runs = [ways(text) for text in answers.values()]
    loops = {}
    try:
        for which in "old", "new":
            ask(f"loops-{which}", "loops", which)
            answers[f"bench-{which}"] = ask(f"bench-{which}", "bench", "flow", "4" if QUICK else "300", seconds=900)
            loops[which] = ways(answers[f"bench-{which}"])
    finally:
        ask("loops-auto", "loops", "auto")                     # as it was, also after Ctrl-C
    last = state("state-4", needed=False)
    ask("mem-2", "mem"), ask("said", "said")
    log = "\n".join(dict.fromkeys((log + "\n" + ask("log-2", "log")).splitlines()))      # what the work has caused, too. The Pi keeps only the last lines

    screen = b["screen"]
    print(f"\n## {first['board']}, {first['version']}\n")
    print(f"- quiet: {(screen['frames'] - a['screen']['frames']) / max(.001, b['up'] - a['up']):.1f} pictures a second, {screen['ms']} ms for one, "
          f"{screen['width']}x{screen['height']}, soft parts for {screen['cell']} x {screen['cell']} pixels")
    chip = b.get("processor", {})
    if chip.get("mhz"): print(f"- processor {chip['mhz']} MHz, what leads to the memory {chip.get('core') or '?'} MHz")
    after = f"{last['temperature']} after the work" if last else "THE PI DID NOT ANSWER ANY MORE after the work"
    print(f"- {b['temperature']} degrees, and {after}")
    show("trouble in the log", log, r"(?i)power|too hot|panic|assert|error|fail")
    show("the loops, as tried at the start", (folder / "loops.txt").read_text(encoding="utf-8"))
    show("where the time goes while nobody speaks", quiet)
    print(f"\n**bench flow**: ms for one picture, the middle of {RUNS} runs and how far they are apart; then with the old loops and with the new ones\n")
    wrong = doubts(answers)
    if wrong: print("\n".join(f"- {w}" for w in wrong) + "\n")
    print("| cores, soft part, where | ms | apart | old loops | new loops | new of old |\n|---|---|---|---|---|---|")
    apart = []
    for way in runs[0]:
        ms = sorted(r[way] for r in runs if way in r)
        old, new = loops["old"].get(way), loops["new"].get(way)
        apart.append(100 * (ms[-1] / ms[0] - 1))
        print(f"| {way} | {ms[len(ms) // 2]:.2f} | {apart[-1]:.1f} % | {old or '-'} | {new or '-'} | {f'{100 * new / old:.0f} %' if old and new else '-'} |")
    if not apart:
        sys.exit("bench flow has said nothing: see bench-1.txt")
    print(f"\nThe {RUNS} runs agree within {max(apart):.1f} %." + (" But not all of them count: see above the table." if wrong else "") + ("" if max(apart) <= 2 else " More than 2 % means that something else was at work, or that the Pi was held back."), flush=True)

    if not last: return
    ask("pmu-1", "pmu")                                        # the firmware may forbid it, and then the Pi stands still. So nothing comes after it
    wait(20)
    counters = ask("pmu-2", "pmu")
    ask("pmu-3", "pmu", "off")
    if state("state-5", needed=False): show("counters of the processor", counters)
    else: print("\nThe Pi does not answer any more since \"pmu\": its firmware forbids the counters. Pull the plug, and leave \"pmu\" out on this Pi. All else is said above.")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(f"stopped. What the Pi has said until now is in {folder}")
