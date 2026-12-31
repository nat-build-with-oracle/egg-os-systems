#!/usr/bin/env python3
"""The same clips through several engines of server.py: how many letters are wrong, and how long you wait for a text.

  compare.py CLIPS.tsv [ENGINE ...]      without a name: every engine that the server has

A line of CLIPS.tsv is: a WAV file, a tab, what is said in it. The files (16000 Hz, 16 bits, one channel) lie next to it, or in --clips. The
test.tsv of Google's FLEURS works as it is, but its sound has to be converted first:
  for f in test/*.wav; do ffmpeg -loglevel error -i "$f" -c:a pcm_s16le "clips/${f##*/}"; done

Wrong letters: how many have to be put in, thrown out or changed until the text is right, of a hundred. Blanks, signs and capitals do not
count. The time is what the Pi would wait, without its own network; "engine" is the part of it that the engine took, "way" the rest."""
import argparse, concurrent.futures, http.client, json, os, pathlib, socket, statistics, sys, time, unicodedata


def letters(text):
    return "".join(c for c in unicodedata.normalize("NFC", text.lower()) if unicodedata.category(c)[0] in "LMN")


def distance(a, b):
    """So many letters to put in, throw out or change"""
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        above, row[0] = row[0], i
        for j, y in enumerate(b, 1):
            above, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, above + (x != y))
    return row[-1]


class Unix(http.client.HTTPConnection):
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.connect(self.host)


def ask(method, path, body=b"", kind="text/plain"):
    c = Unix(options.at[5:]) if options.at.startswith("unix:") else http.client.HTTPConnection(
        options.at.removeprefix("http://").rstrip("/"), timeout=120)
    try:
        c.request(method, path, body, {"Content-Type": kind})
        r = c.getresponse()
        return json.loads(r.read())
    except (OSError, http.client.HTTPException, ValueError) as e:
        sys.exit(f"{options.at}: {e or type(e).__name__}. Is server.py there?")
    finally:
        c.close()


def hear(engine, wav):
    """A clip -> the text, ms until it was here, ms that the engine took"""
    edge = "clip-" + os.urandom(12).hex()
    body = (f'--{edge}\r\nContent-Disposition: form-data; name="model"\r\n\r\n{engine}\r\n'
            f'--{edge}\r\nContent-Disposition: form-data; name="file"; filename="c.wav"\r\n\r\n')
    body = body.encode() + wav + f"\r\n--{edge}--\r\n".encode()
    begin = time.perf_counter()
    answer = ask("POST", "/v1/audio/transcriptions", body, f"multipart/form-data; boundary={edge}")
    if "text" not in answer:
        sys.exit(f"{engine}: {answer.get('error', {}).get('message', answer)}")
    return answer["text"], (time.perf_counter() - begin) * 1000, answer["ms"]


def main():
    table = pathlib.Path(options.table)
    folder, clips = pathlib.Path(options.clips or table.parent), {}
    for line in table.read_text().splitlines():
        cells = line.split("\t")
        name = next((i for i, cell in enumerate(cells[:-1]) if cell.endswith(".wav")), None)
        if name is not None and (folder / cells[name]).exists():
            clips.setdefault(cells[name], cells[name + 1])
    names = sorted(clips)[:options.first]
    if not names:
        sys.exit(f"none of the clips in {table} is in {folder}")
    about = ask("GET", "/health")["engines"]
    engines = options.engine or list(about)
    sounds, truth = {n: (folder / n).read_bytes() for n in names}, {n: letters(clips[n]) for n in names}
    print(f"{len(names)} clips, {options.together} at a time, load of this computer {os.getloadavg()[0]:.0f}\n")
    print(f"{'engine':10} {'wrong letters':>13} {'median ms':>10} {'90 %':>7} {'slowest':>8} {'engine':>7} {'way':>5} "
          f"{'a second':>9}  model")
    everything = {}
    for engine in engines:
        hear(engine, sounds[names[0]])                         # the first phrase after a pause is slower
        with concurrent.futures.ThreadPoolExecutor(options.together) as pool:
            begin = time.perf_counter()
            rounds = [list(pool.map(lambda n: hear(engine, sounds[n]), names)) for _ in range(options.rounds)]
            seconds = time.perf_counter() - begin
        wrong = sum(distance(truth[n], letters(text)) for n, (text, *_) in zip(names, rounds[0]))
        all_, own = (sorted(r[i] for one in rounds for r in one) for i in (1, 2))
        health = ask("GET", "/health")["engines"].get(engine, {})
        cer, at = 100 * wrong / sum(map(len, truth.values())), lambda q: all_[min(len(all_) - 1, int(q * len(all_)))]
        print(f"{engine:10} {cer:11.2f} % {statistics.median(all_):10.0f} {at(0.9):7.0f} {all_[-1]:8.0f} {statistics.median(own):7.0f} "
              f"{statistics.median(r[1] - r[2] for one in rounds for r in one):5.1f} {len(all_) / seconds:9.1f}  "
              f"{' on '.join(str(health[k]) for k in ('model', 'on') if k in health)}", flush=True)
        everything[engine] = {
            "cer": round(cer, 2), "median_ms": round(statistics.median(all_), 1), "p90_ms": round(at(0.9), 1), "max_ms": round(all_[-1], 1),
            "engine_ms": statistics.median(own), "clips": len(names), "rounds": options.rounds, "together": options.together,
            "a_second": round(len(all_) / seconds, 2), "load": os.getloadavg()[0], "health": health,
            "all": {n: [r[i] for r in rounds] for i, n in enumerate(names)}}
    if options.keep:
        pathlib.Path(options.keep).write_text(json.dumps(everything, ensure_ascii=False))


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    options.add_argument("table", metavar="CLIPS.tsv")
    options.add_argument("engine", nargs="*", metavar="ENGINE")
    options.add_argument("--clips", metavar="FOLDER", help="where the WAV files are, if not next to the table")
    options.add_argument("--at", default="http://127.0.0.1:6414", metavar="ADDRESS",
                         help="of server.py; also unix:/a/file (http://127.0.0.1:6414)")
    options.add_argument("--first", type=int, metavar="N", help="only so many clips, in the order of their names")
    options.add_argument("--rounds", type=int, default=1, metavar="N", help="all of it so many times: the times are over all rounds (1)")
    options.add_argument("--together", type=int, default=1, metavar="N",
                         help="so many phrases at the same time, as if there were several Pis (1)")
    options.add_argument("--keep", metavar="FILE", help="write all texts and times into this file, as JSON")
    options = options.parse_args()
    main()
