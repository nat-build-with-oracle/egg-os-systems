#!/usr/bin/env python3
"""Soft voices, and rooms that are not silent: does the cutter lose words, and does the early start in the pause change a letter?

  rooms.py run FOLDER ROWS.tsv [-j PROCESSES] [options of rooms.c]     compiles rooms.c, runs it, writes a line for each sentence in each room
  rooms.py table ROWS.tsv...                                           one table out of them, a line for each group
  rooms.py change BEFORE.tsv AFTER.tsv                                 only the groups where something is another number, "before > after"

FOLDER: sentences as WAV files, 16000 Hz, mono. We used the first 120 of the Thai test set of FLEURS (CC-BY-4.0). No sound is in git.
It needs .work/ears.bin and .work/words.bin (tools/ears/README.md), clang (or gcc, which makes it half as quick), and no other Python package. A sentence in one room takes about
a second of one core, all 68 groups of 120 sentences two hours of it: -j 6 shares that, "-r fan,hum" does only some rooms, "-n 20" fewer
sentences, and "table" puts the pieces together again. -l: how loud, -26,-38,-50,-62; -d: distances, 30,20,10,5; -w: also the texts;
-c: only the cutter, in a twentieth of the time: "missing" is voice that is in no phrase."""
import collections, pathlib, shutil, statistics, subprocess, sys, tempfile

LAB = pathlib.Path(__file__).resolve().parents[2]
ROOM = ["silence", "quiet", "fan", "hum", "people"]


def run(folder, rows, options):
    many = 4
    if "-j" in options:
        at = options.index("-j")
        many = int(options[at + 1])
        options = options[:at] + options[at + 2:]
    with tempfile.TemporaryDirectory() as t:
        source = [LAB / "tools/phrases/rooms.c", LAB / "src/core/phrase.c", *sorted(LAB.glob("src/core/ears*.c")), *sorted(LAB.glob("src/core/thai*.c"))]
        subprocess.run([shutil.which("clang") or "gcc", "-std=gnu11", "-O3", "-march=native", "-Wall", "-Wextra", "-o", f"{t}/rooms", *source, "-lm"], check=True)
        # every one with files of its own: long lines of several programs in one pipe would get mixed up
        parts = [open(f"{t}/{i}", "w+") for i in range(many)]
        running = [subprocess.Popen(["nice", "-n", "19", f"{t}/rooms", "-p", f"{i}/{many}", *options, LAB / ".work/ears.bin", LAB / ".work/words.bin", folder],
                                    stdout=parts[i]) for i in range(many)]
        bad = [p.wait() for p in running]
        with open(rows, "w") as to:
            for p in parts:
                p.seek(0)
                shutil.copyfileobj(p, to)
    if any(bad):
        sys.exit("one of them has failed")


def read(paths):
    """-> group (room, distance, loud): its rows"""
    groups, name = collections.defaultdict(dict), None
    for path in paths:
        for line in open(path, encoding="utf-8"):
            cells = line.rstrip("\n").split("\t")
            if cells[0] == "clip":
                name = cells
            elif line[0] != "#":
                row = {k: v if k in ("clip", "room") else float(v) for k, v in zip(name, cells)}
                groups[row["room"], row["distance"], row["loud"]][row["clip"]] = row
    return groups


COLUMNS = ["sentences", "not found", "early differs", "guesses", "in vain", "no time", "first lost: whole", "cut", "by the cutter", "last lost: whole", "cut",
           "by the cutter", "never over", "0.3 s missing", "more pieces", "phrases of others", "wrong letters: whole", "cut", "READY after"]


def numbers(rows):
    rows = list(rows)
    total = lambda what: int(sum(r[what] for r in rows))
    count = lambda f: sum(map(bool, map(f, rows)))
    letters = total("letters") or 1
    return [len(rows), count(lambda r: not r["pieces"]), total("differ"), total("guesses"), total("vain"), total("dropped"),
            total("first_whole"), total("first_cut"), count(lambda r: r["first_cut"] > r["first_whole"]),
            total("last_whole"), total("last_cut"), count(lambda r: r["last_cut"] > r["last_whole"]),
            total("open"), count(lambda r: r["missing"] >= 300), count(lambda r: r["pieces"] > r["clean"]), total("others"),
            f"{100 * total('wrong_whole') / letters:.1f} %", f"{100 * total('wrong_cut') / letters:.1f} %",
            f"{statistics.median([r['waited'] for r in rows if r['pieces']] or [0]) / 1000:.2f} s"]


def order(group):
    """by how far the room is below the voice, the easy ones first; then the kind of room; then how loud"""
    return -group[1], ROOM.index(group[0]), -group[2]


def show(lines):
    print("| room | dB below the voice | voice, dB | " + " | ".join(COLUMNS) + " |\n" + "|---" * (3 + len(COLUMNS)) + "|")
    for (room, away, loud), cells in lines:
        print(f"| {room} | {'all' if room == 'silence' else format(away, 'g')} | {loud:g} | " + " | ".join(map(str, cells)) + " |")


def main():
    how, *rest = sys.argv[1:] or [""]
    if how == "run" and len(rest) >= 2:
        run(rest[0], rest[1], rest[2:])
        rest = rest[1:2]
    if how in ("run", "table") and rest:
        groups = read(rest)
        show([(g, numbers(groups[g].values())) for g in sorted(groups, key=order)])
        every = [r for g in groups.values() for r in g.values()]
        print("\nall: " + ", ".join(f"{c} {n}" for c, n in zip(COLUMNS, numbers(every))))
    elif how == "change" and len(rest) == 2:
        old, new = read(rest[:1]), read(rest[1:])
        lines = []
        for g in sorted(set(old) & set(new), key=order):
            both = old[g].keys() & new[g].keys()
            a, b = (numbers(x[g][k] for k in both) for x in (old, new))
            if a != b:
                lines.append((g, [f"{x} > {y}" if x != y else x for x, y in zip(a, b)]))
        show(lines)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
