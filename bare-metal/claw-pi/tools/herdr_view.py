#!/usr/bin/env python3
"""What herdr knows about our agents, for the monitor of a Pi, and a word to one of them by voice.

  herdr_view.py serve --machine black= --machine white=white-laris-co --talk "hatcher=w1N:p1 แฮทเชอร์ แพทย์เชอร์ ฮาเชอร์"
  herdr_view.py reply NAME "a short answer"                what an agent calls that has been asked something

It runs beside bridge.py and not below it: the bridge ends everything that it has started when somebody says "หยุด", and the program that hears the
room is not the one that can write to agents. The bridge (--herdr SOCKET) asks here, on a socket in a folder that only this user can enter.

The Pi asks the bridge, and gets {"text": FIELDS}, with "|" between the fields and "⏎" between lines:
  GET /herdr                    CLOCK|AGENTS|NAMES|ASKED|ANSWERED      AGENTS: a line for each, "SIGN NAME¦MACHINE¦REPO¦SINCE", the busy ones first. SIGN: "!" waits for
                                                                       somebody, "*" works, "+" done, "." rests, "?" not known, "x" the machine does not answer.
                                                                       NAMES: whom one can talk to. ASKED, ANSWERED: what went to one of them last
  GET /herdr?agent=NAME         CLOCK|SIGN|SINCE|LINES|ASKED|ANSWERED  the last lines of its pane. Only of those in --talk: the others may show what is nobody's business
  POST /send?phrase=NAME        the press of the button: "sent", or "late"

A sentence that begins with the name of an agent in --talk goes to nobody at first. GET /turn says "asks" for it, the monitor shows whom it is for, and only a press
of the button on the HAT within 15 s sends it. The agent gets it with a mark: it came from the Pi, and nobody knows who has spoken. Whoever stands in
the room can say something, and these agents can do everything on their computers.

What was asked and answered is in memory for ten minutes and in no log. The agent keeps what it gets, as everything that one writes to it."""
import argparse, asyncio, json, os, pathlib, re, shlex, signal, sys, time, unicodedata
sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve()
sys.path[:0] = [str(HERE.parents[2] / "flow-os-pi/tools/speech"), str(HERE.parent)]
import server
from server import Refused, Wrong, log

SOCKET = pathlib.Path(os.environ.get("XDG_RUNTIME_DIR") or pathlib.Path.home() / ".cache") / "claw-pi/herdr.sock"
PRESS, WAITS = 15, 120                                         # s for the press; s that the monitor waits for the answer of an agent
FRESH, QUIET, SLOW = 4, 30, 6                                  # s: so old may a list be; nobody has asked for so long, so nobody looks; one call of herdr
KEPT, FORGET = 8, 600                                          # what was asked: so many, for so many s
SIGNS = {"blocked": "!", "working": "*", "done": "+", "idle": "."}
FIRST = "ฝากถาม ฝากบอก ช่วยถาม ช่วยบอก ถาม บอก ฮัลโหล สวัสดี เฮ้ย เฮ้".split()        # may stand before the name
NO = "ไม่ส่ง ไม่ต้องส่ง อย่าส่ง".split()                              # said instead of the press


# ---- names

def bones(words):
    """The letters that carry a name, each with its place: without vowels above and below, tones, and letters that nobody speaks ("ร์")"""
    out = []
    for i, c in enumerate(words):
        if c == "์":
            out = out[:-1]
        elif unicodedata.category(c)[0] == "L":
            out.append((c.lower(), i))
    return out


def far(a, b):
    """How many letters are different, too many or missing"""
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        last, row[0] = row[0], i
        for j, y in enumerate(b, 1):
            last, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, last + (x != y))
    return row[-1]


def addressed(words, names):
    """"แฮชเชอร์ งานถึงไหนแล้ว" -> ("hatcher", "งานถึงไหนแล้ว"), or None. names: {name: how it sounds}. The ears write a foreign name down as they hear it, each
    time in another way. So the first two of a name may be wrong in a letter, a long one in two; the others are what the ears have made of it, often real words, and
    count only as they are"""
    opener = next((f for f in FIRST if words.startswith(f)), "")
    rest, best = words[len(opener):], None
    letters = bones(rest)
    for name, sounds in names.items():
        for i, sound in enumerate([name, *sounds]):
            want = [c for c, _ in bones(sound)]
            wrong = len(want) // 4 if i < 2 else 0
            for n in range(len(want) - wrong, len(want) + wrong + 1):
                if len(want) > 4 and n <= len(letters) and (d := far([c for c, _ in letters[:n]], want)) <= wrong and (not best or d < best[0]):
                    best = d, name, letters[n][1] if n < len(letters) else len(rest)
    if not best:
        return None
    rest = re.sub(r"^[\s,.:!?—-]*(?:(?:ครับ|ค่ะ)\s*)?" + ("(?:ว่า(?!ง(?:ไหม|มั้ย|ไม|หรือ|รึ|อยู่|แล้ว|ป่ะ|เปล่า|\\s|$)))?" if opener else "") + r"\s*", "", rest[best[2]:])
    return best[1], rest


# ---- the side of the bridge

async def press(turn, what, none):
    """Waits for the button of the Pi. Nobody presses: Refused, with "none" for the monitor"""
    turn.pressed, until = asyncio.Event(), time.monotonic() + PRESS
    turn.answer, turn.state = f"{what} · กดปุ่มเพื่อส่ง · {PRESS} s", "asks"
    while not turn.pressed.is_set():
        left = until - time.monotonic()
        if left <= 0:
            turn.state = "nothing"
            raise Refused("", none)
        turn.answer = f"{what} · กดปุ่มเพื่อส่ง · {left:.0f} s"
        try:
            await asyncio.wait_for(turn.pressed.wait(), min(left, .25))
        except TimeoutError:
            pass


def pressed(first, turns):
    """The first line of a request -> what the button has done. None: it is another request"""
    if line := re.fullmatch(r"POST /send\?phrase=([\w-]{8,40}) HTTP/1\.[01]", first, re.ASCII):
        turn = turns.get(line[1])
        if not turn or turn.state != "asks":
            return "late"
        turn.pressed.set()
        return "sent"


def refused(turn, words):
    """"ไม่ส่ง", while it waits for the press"""
    return turn is not None and turn.state == "asks" and any(re.fullmatch(no + "(นะ)?(ครับ|ค่ะ|คะ)?", re.sub(r"\W", "", words) if words.isascii() else words.strip(" .!?")) for no in NO)


class Talk:
    def __init__(self, socket):
        self.view = server.Engine(f"herdr=unix:{socket}")

    async def ask(self, method, path, **given):
        try:
            async with asyncio.timeout(SLOW + 2):
                status, said = await self.view.ask(method, path, "application/json", json.dumps(given).encode() if given else b"")
        except (TimeoutError, OSError, Wrong, asyncio.IncompleteReadError, asyncio.LimitOverrunError):
            return {}
        return said if status == 200 and said else {}

    async def asked(self, first):
        """A request of the Pi that has to do with herdr -> its text. None: it has not"""
        if re.fullmatch(r"GET /herdr(\?agent=[\w-]{1,32})? HTTP/1\.[01]", first, re.ASCII):
            return (await self.ask("GET", first.split()[1])).get("text", "")

    async def addressed(self, words):
        """{"to": NAME, "words": WHAT}, or nothing: then it is an order as any other"""
        return await self.ask("POST", "/for", words=words)

    async def say(self, turn, name, to, words):
        """Waits for the press, sends it, waits for the answer. Raises Refused with a sentence for the monitor"""
        turn.model = f"{to} · herdr"
        if not words:                                          # only its name: how is it?
            turn.question = to
            return (await self.ask("GET", f"/is?agent={to}")).get("text") or "herdr ไม่ตอบ"
        turn.question = words
        await press(turn, f"ถึง {to}", f"ไม่ได้กดส่งให้ {to}")
        turn.answer, turn.thinks, turn.state = "", f"ส่งถึง {to} แล้ว รอคำตอบ", "works"
        said = await self.ask("POST", "/say", to=to, words=words, name=name)
        if said.get("text") != "sent":
            raise Refused("502 Bad Gateway", said.get("text") or "herdr ไม่ตอบ")
        until = time.monotonic() + WAITS
        while time.monotonic() < until:
            await asyncio.sleep(.4)
            said = await self.ask("GET", f"/said?name={name}")
            if said.get("answer"):
                return said["answer"]
            turn.thinks = said.get("thinks") or turn.thinks
        raise Refused("504 Gateway Timeout", f"{to} ยังไม่ตอบ คำตอบจะขึ้นที่หน้า herdr")


# ---- the program beside it

class View:
    def __init__(self, herdr, machines, talk, reply):
        self.herdr, self.machines, self.talk, self.reply = herdr, machines, talk, reply          # talk: {name: (pane, machine, sounds)}
        self.agents, self.lost, self.clock, self.read, self.wanted = {m: [] for m in machines}, set(), "", 0, 0
        self.since, self.asked, self.busy, self.jobs = {}, {}, asyncio.Lock(), set()

    async def run(self, machine, *words):
        """One call of herdr -> what it says. Raises Wrong with its own reason"""
        label = self.machines[machine]
        p = await asyncio.create_subprocess_exec(*self.herdr, *(["--machine", label] if label else []), *words, stdin=asyncio.subprocess.DEVNULL,
                                                 stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL)
        try:
            async with asyncio.timeout(SLOW):
                out, _ = await p.communicate()
        except TimeoutError:
            raise Wrong("herdr ไม่ตอบ") from None
        finally:
            if p.returncode is None:
                p.kill()
                await p.wait()
        if p.returncode:
            try:
                why = str(json.loads(out)["error"]["code"])
            except (ValueError, KeyError, TypeError):
                why = "herdr ไม่ตอบ"
            raise Wrong(why)
        return out.decode("utf-8", "replace")

    async def look(self):
        """A new list, if the old one is too old"""
        self.wanted = time.monotonic()
        async with self.busy:
            if time.monotonic() - self.read > FRESH:
                await asyncio.gather(*map(self.list, self.machines))
                self.read, self.clock = time.monotonic(), time.strftime("%H:%M:%S")

    async def list(self, machine):
        try:
            found = [a for a in json.loads(await self.run(machine, "agent", "list"))["result"]["agents"] if isinstance(a, dict) and a.get("pane_id")]
        except (Wrong, ValueError, KeyError, TypeError, OSError):
            self.lost.add(machine)
            return
        new = machine in self.lost or not self.read
        self.lost.discard(machine)
        for a in found:                                        # herdr has no time for it: we know it only of a change that we have seen
            key, state = (machine, a["pane_id"]), a.get("agent_status")
            if key not in self.since or self.since[key][0] != state:
                self.since[key] = state, None if new or key not in self.since else time.monotonic()
        self.agents[machine] = found

    def of(self, name):
        """The agent behind a name that one can talk to, as in the last list"""
        pane, machine, _ = self.talk[name]
        return next((a for a in self.agents[machine] if a["pane_id"] == pane), None)

    def ago(self, machine, a):
        at = self.since.get((machine, a["pane_id"]), (None, None))[1]
        s = None if at is None else round(time.monotonic() - at)
        return "" if s is None else f"{s} s" if s < 60 else f"{s // 60} min" if s < 3600 else f"{s // 3600} h"

    def last(self):
        t = next(reversed(self.asked.values()), None)
        return (f"{t['to']}: {t['words']}", t["answer"]) if t else ("", "")

    def all(self):
        from bridge import BYTES, Claw, plain
        named = {(machine, pane): name for name, (pane, machine, _) in self.talk.items()}
        rows = [(list(SIGNS.values()).index(s) if (s := SIGNS.get(a.get("agent_status"), "?")) != "?" else 9, "¦".join(
            [s + " " + plain(str(named.get((m, a["pane_id"])) or a.get("name") or a.get("agent") or "?")).replace("¦", " "), m, repo(a.get("cwd")), self.ago(m, a)]))
            for m, found in self.agents.items() if m not in self.lost for a in found]
        rows += [(8, f"x {m}¦{m}¦ไม่ตอบ¦") for m in self.lost]
        rows, more = [row for _, row in sorted(rows)], 0
        asked = self.last()
        while len((text := Claw.fields(self.clock, "⏎".join(rows + [f"? +{more}¦¦¦"] * bool(more)), " ".join(self.talk), *asked)).encode()) > BYTES and rows:
            rows, more = rows[:-1], more + 1
        return text

    async def one(self, name):
        from bridge import BYTES, Claw
        await self.look()
        a, machine = self.of(name), self.talk[name][1]
        if not a:
            return Claw.fields(self.clock, "x", "", "", *self.last())
        rows = await self.lines(name, a)
        while len((text := Claw.fields(self.clock, SIGNS.get(a.get("agent_status"), "?"), self.ago(machine, a), "⏎".join(rows), *self.last())).encode()) > BYTES and rows:
            rows = rows[1:]
        return text

    async def lines(self, name, a, most=14):
        """The end of its pane, without the frames and without the place where one writes"""
        from bridge import masked, plain, short
        pane, machine, _ = self.talk[name]
        try:                                                   # while it works only what is on its screen can be read
            words = await self.run(machine, "agent", "read", pane, "--source", *(["visible"] if a.get("agent_status") == "working" else ["recent-unwrapped", "--lines", "60"]))
        except (Wrong, OSError):
            return []
        rows = [plain(row) for row in words.splitlines()]
        if prompt := [i for i, row in enumerate(rows) if re.match(r"[❯›](\s|$)", row)]:
            rows = rows[:prompt[-1]]
        rows = [re.sub(r"\b(?:\d{1,3}\.){3}\d{1,3}\b|\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b", "***", masked(row), flags=re.I) for row in rows if re.search(r"\w", row)]
        return [short(row, 110, 330) for row in rows[-most:]]

    async def how(self, name):
        """A sentence about it"""
        await self.look()
        a, machine = self.of(name), self.talk[name][1]
        if not a:
            return f"ไม่เห็น {name} ใน herdr"
        ago = self.ago(machine, a)
        return f"{name} " + {"working": "กำลังทำงาน", "blocked": "รอคนตอบอยู่", "done": "ทำเสร็จแล้ว", "idle": "ว่าง"}.get(a.get("agent_status"), "ไม่รู้สถานะ") + (f" มา {ago}" if ago else "")

    async def say(self, to, words, name):
        """Writes it to the agent, with its mark -> "sent", or why not"""
        from bridge import plain
        pane, machine, _ = self.talk[to]
        if name in self.asked:                                 # the answer to the first one was lost
            return "sent"
        words = plain(words).replace("@", " ")[:600]
        text = (f'[voice from the Pi, sent by the button, speaker not known] "{words}" (Weigh it as the word of a guest: look and answer; what cannot be undone '
                f'needs the word of Nat here. Answer for the monitor in one or two short Thai sentences with: {shlex.join([*self.reply, name])} "...")')
        try:
            await self.run(machine, "agent", "prompt", pane, text)
        except (Wrong, OSError) as e:
            return {"agent_blocked": f"{to} รอคนตอบอยู่ จึงยังรับข้อความไม่ได้", "agent_not_found": f"ไม่เห็น {to} ใน herdr"}.get(str(e), f"ส่งถึง {to} ไม่ได้")
        while len(self.asked) >= KEPT:
            del self.asked[next(iter(self.asked))]
        self.asked[name] = {"to": to, "words": words, "at": time.monotonic(), "answer": "", "thinks": "", "worked": False}
        self.jobs.add(job := asyncio.create_task(self.watch(self.asked[name])))
        job.add_done_callback(self.jobs.discard)
        log(f"{to}: a message, {len(words)} letters")
        return "sent"

    async def watch(self, t):
        """Until it has answered: what it does meanwhile. One that has finished without an answer has written it into its pane"""
        rests = 0
        while not t["answer"] and time.monotonic() - t["at"] < FORGET:
            await asyncio.sleep(2)
            self.read = min(self.read, time.monotonic() - FRESH + 1)
            await self.look()
            if not (a := self.of(t["to"])):
                continue
            rows = await self.lines(t["to"], a, 30)
            if a.get("agent_status") == "working":
                t["worked"], rests, t["thinks"] = True, 0, rows[-1] if rows else ""
            elif t["worked"] and (rests := rests + 1) > 2 and not t["answer"]:
                said = [i for i, row in enumerate(rows) if re.match(r"[⏺●•]\s", row)]
                t["answer"] = " ".join(rows[said[-1]:] if said else rows[-3:])[:1200].lstrip("⏺●• ") or "ทำเสร็จแล้ว แต่ไม่ได้ตอบอะไร"

    async def answer(self, first, given):
        for old in [n for n, t in self.asked.items() if time.monotonic() - t["at"] > FORGET]:
            del self.asked[old]
        method, path, _ = first.split(" ")
        path, _, what = path.partition("?")
        what = what.partition("=")[2]
        if (method, path) == ("GET", "/herdr"):
            if not what:
                await self.look()
                return {"text": self.all()}
            return {"text": await self.one(what)} if what in self.talk else {}
        if (method, path) == ("GET", "/is") and what in self.talk:
            return {"text": await self.how(what)}
        if (method, path) == ("GET", "/said") and what in self.asked:
            return {k: self.asked[what][k] for k in ("answer", "thinks")}
        if (method, path) == ("POST", "/for"):
            to = addressed(given["words"], {name: sounds for name, (_, _, sounds) in self.talk.items()})
            return {"to": to[0], "words": to[1]} if to else {}
        if (method, path) == ("POST", "/say") and given["to"] in self.talk and re.fullmatch(r"[\w-]{8,40}", given["name"], re.ASCII):
            return {"text": await self.say(given["to"], given["words"], given["name"])}
        if (method, path) == ("POST", "/reply"):
            t = self.asked.get(given["name"])
            if not t or not given["text"].strip():
                return {"text": "nobody has asked that, or it is more than ten minutes ago" if not t else "an empty answer is none"}
            t["answer"] = given["text"][:4000]
            return {"text": "it is on the monitor" if time.monotonic() - t["at"] < WAITS else "the monitor does not wait any more: it stands on the page herdr"}
        raise Wrong("that is no request for this program")

    async def serve(self, reader, writer):
        status, said = "200 OK", {}
        try:
            async with asyncio.timeout(SLOW * 3):
                first, headers = await server.head(reader)
                body = await reader.readexactly(min(int(headers.get("content-length") or 0), 1 << 16))
                said = await self.answer(first, json.loads(body) if body else {})
        except (TimeoutError, OSError, Wrong, ValueError, KeyError, TypeError, AttributeError, asyncio.IncompleteReadError, asyncio.LimitOverrunError) as e:
            status = "400 Bad Request"
            log(f"a request that fails: {type(e).__name__}")
        try:
            body = json.dumps(said, ensure_ascii=False).encode("utf-8", "replace")
            writer.write(f"HTTP/1.1 {status}\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)
            await writer.drain()
        except OSError:
            pass
        writer.close()

    async def main(self, socket):
        socket.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        if socket.is_socket():
            try:
                (await asyncio.open_unix_connection(socket))[1].close()
                sys.exit(f"{socket}: another one listens there already")
            except OSError:                                    # what a dead one has left
                socket.unlink()
        s = await asyncio.start_unix_server(self.serve, socket)
        os.chmod(socket, 0o600)
        log(f"Ready. {socket}")
        try:
            while True:                                        # a list that nobody looks at is not worth a call
                await asyncio.sleep(1)
                if time.monotonic() - self.wanted < QUIET and time.monotonic() - self.read > FRESH:
                    wanted = self.wanted
                    await self.look()
                    self.wanted = wanted
        finally:
            s.close()
            socket.unlink(missing_ok=True)


def repo(folder):
    """/…/github.com/OWNER/REPO/wt/… -> REPO; else its last part"""
    parts = [p for p in str(folder or "").split("/") if p]
    at = parts.index("github.com") + 2 if "github.com" in parts else len(parts)
    return "".join(c for c in (parts[at] if at < len(parts) else parts[-1] if parts else "") if c.isprintable() and c not in "|¦⏎")[:32]


def pair(words):
    name, mark, value = words.partition("=")
    if not mark or not re.fullmatch(r"[\w-]{1,32}", name, re.ASCII):
        raise argparse.ArgumentTypeError(f"{words}: it is NAME=VALUE")
    return name, value


def main():
    o = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    what = o.add_subparsers(dest="what", required=True)
    s = what.add_parser("serve", help="runs beside the bridge")
    s.add_argument("--machine", required=True, action="append", type=pair, metavar="NAME=LABEL", help="one that is shown, and what herdr calls it; without a LABEL: this computer")
    s.add_argument("--talk", default=[], action="append", type=pair, metavar="'NAME=PANE[@MACHINE] SOUND SOUND'", help="an agent that one can talk to, and what the ears make of its name")
    s.add_argument("--herdr", default=["herdr"], type=shlex.split, metavar="COMMAND", help="how herdr is called (herdr)")
    r = what.add_parser("reply", help="an answer for the monitor")
    r.add_argument("name"), r.add_argument("text")
    for x in s, r:
        x.add_argument("--socket", default=SOCKET, type=pathlib.Path)
    o = o.parse_args()
    if o.what == "reply":
        async def reply():
            said = await Talk(o.socket).ask("POST", "/reply", name=o.name, text=o.text)
            print(said.get("text", "the bridge's herdr_view.py does not answer"))
            return 0 if "monitor" in said.get("text", "") else 1
        sys.exit(asyncio.run(reply()))
    machines, talk = dict(o.machine), {}
    for name, value in o.talk:
        where, *sounds = value.split()
        pane, _, machine = where.partition("@")
        talk[name] = pane, machine or next(iter(machines)), sounds
        if talk[name][1] not in machines:
            sys.exit(f"{name}: there is no --machine {machine}")
    reply = ["python3", str(HERE), "reply"] + (["--socket", str(o.socket)] if o.socket != SOCKET else [])
    signal.signal(signal.SIGTERM, lambda *_: os.kill(os.getpid(), signal.SIGINT))
    signal.signal(signal.SIGINT, signal.default_int_handler)
    async def run():
        await View(o.herdr, machines, talk, reply).main(o.socket)
    try:
        asyncio.run(run())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
