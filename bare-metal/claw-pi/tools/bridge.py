#!/usr/bin/env python3
"""The bridge between a Pi with Flow OS and an agent such as thClaws: a phrase comes in as sound, a speech model writes it down, a command
gets it as its question, and the answer goes back to the monitor of the Pi.

  bridge.py --ears gpu=unix:/run/speech/gpu.sock --command "tools/stand-in.py" --only 192.168.7.30 --lan

For the Pi this is one more computer that writes down phrases: "send_to = claw http://ADDRESS:6416" in flow.txt. HTTP and the forms are
those of ../flow-os-pi/tools/speech/server.py, which this program loads. Python's own library is enough.

THE COMMAND GETS WHAT ANYBODY IN THE ROOM HAS SAID. So it runs in an empty folder of its own, never in a shell, with a time limit, one at a
time. That folder is no cage, and a list of allowed tools is none either: README.md. An agent that can do anything has to run as a user of its own,
without a shell, without a place to write, and with no network but its model.
  {}  as one of its words is the place for the question. Without it the question comes on its standard input, where "ps" does not show it.

Two ways to ask, both only from the addresses in --only:
  POST /v1/audio/transcriptions                  "question → answer" comes back in the same breath: Flow OS as it is, 25 s for all of it
  POST /v1/audio/transcriptions?phrase=NAME      comes back at once. The order goes on alone, up to --limit, and
  GET /turn?phrase=NAME                          says what became of it: {"text": "STATE|QUESTION|ANSWER|MODEL|TOKENS|TOOLS"}
                                                 STATE: ears, works, writes, done, failed, stopped, nothing, unknown. While it works, ANSWER is the end
                                                 of what the model thinks; writes: the answer as far as it is there. nothing: it is no order, QUESTION is what was heard, ANSWER why it is none
  POST /v1/audio/transcriptions?so-far=NAME      somebody still says it: {"text": WORDS} of its beginning, and nothing is kept of it
  POST /v1/audio/transcriptions?stop=NAME        a phrase that was said while the order NAME runs. Is it "หยุด"? Then that order ends at once, with
                                                 everything that it has started: {"text": "stopped"}. If not, "no", and nothing is kept of it
  POST /v1/orders?phrase=NAME&seconds=S&ears-ms=MS      a Pi with ears of its own ("ears = own"): the body is the words, as text. Else as ?phrase=NAME above;
                                                 /v1/orders?stop=NAME is the same for ?stop=NAME. No sound goes over the network, and the ears of the bridge do nothing.
                                                 ?phrase=NAME&typed: from a keyboard at the Pi
  POST /v1/audio/pieces?of=LONG&number=K         somebody speaks for longer than the Pi can keep: piece K, from 0, while it goes on. {"text": the words so far}. A path of its own:
                                                 a bridge that does not know pieces has to say no, and not take one for an order
  POST /v1/audio/transcriptions?phrase=NAME&after=LONG&pieces=N      the end of it: an order like any other, of all N pieces and this sound. One is missing: no order.
                                                 Longer than --long: STATE is "asks", and nothing goes out without a press of the button (POST /send?phrase=NAME)
  GET /about                                     {"text": "MODEL|TOOLS|FOLDER"}, what is known of the agent
  GET /rtc                                       with --rtc: does somebody want to look at the Pi from a browser? rtc_door.py
  GET /herdr, POST /send?phrase=NAME             with --herdr: our other agents, and a word to one of them: herdr_view.py. STATE is then also "asks": the sentence begins with
                                                 the name of one, QUESTION is what it would get, and nothing goes there without a press of the button
  GET /trace?phrase=NAME                         {"text": "CLOCK|EARS|EARS MS|WAY|CLOCK|COMMAND MS|EXIT|BYTES|LETTERS|ERROR|CALLS"}: the same order for a developer,
                                                 for the page "Debug" of the Pi. ERROR: the last line that a failed command has written to its error
                                                 output, and what looks like a key in it is "***". CALLS: requests and tools, below
  GET /speech?phrase=NAME                        what the answer sounds like, with --voice or --home: tools/voice.py. With &now while it is still being written
"⏎" is a new line in an answer, and stands between tools. Before each tool: "." at work, "+" done, "!" failed.
A NAME runs once, however often it comes: a Pi that has lost the answer may ask again.

With --stream the command writes JSON, an event in each line, as "--output-format stream-json" does: which tools it uses, and at the end its
answer. What is not known (a model, tokens) is left out, never made up. If no event comes at all, what it wrote counts as text, as without --stream:
thClaws 0.9.4 does that. It writes what it thinks first, in dim letters. That is no answer, and it stays here.

The command may also say what happens behind it, at once, on its error output: a line "claw-trace {JSON}" for each event, as claw-glm.py does. kind: request, tool,
thinking or answer (as far as it is written; what the command prints at its end is the final one); the same kind and id again adds to what is known. That goes to the monitor of the Pi and nowhere else, and what looks like a key is "***".

The last few orders are in memory for ten minutes, and nowhere else. The log has times and lengths, never a question or an answer. The way from
the Pi is not encrypted."""
import argparse, asyncio, contextvars, ctypes, datetime, ipaddress, json, os, pathlib, re, shlex, signal, subprocess, sys, tempfile, time, unicodedata
sys.dont_write_bytecode = True
sys.path[:0] = [str((here := pathlib.Path(__file__).resolve()).parents[2] / "flow-os-pi/tools/speech"), str(here.parent)]
import server
from server import Refused, log
from herdr_view import Talk, press, pressed, refused
import voice
from rtc_door import Ask as Door

PATIENCE = 25                                                  # s, for ears and command together. Flow OS hangs up after 30 (listen.cpp)
LETTERS, BYTES = 480, 1590                                     # Flow OS shows 500 letters (said.h) and keeps 1600 bytes with the 0 at the end (pi.h)
LEAST = 6                                                      # letters: less is a stray word, or what a model makes of a noise
SHORT = "หยุด พอแล้ว ยกเลิก ทำต่อ ต่อไป อีกครั้ง stop cancel continue again"             # orders although they are so short. No "yes", "ok" or "ใช่": people say
                                                               # these to each other all day, and models hear them in a noise
STOP = "หยุด ยกเลิก stop cancel"                               # they end the order that runs, and are no question for the agent
LONG = 60                                                      # s: a longer talk may not be meant for the Pi, so it waits for the button
PIECES = 20                                                    # of one talk. The Pi stops after three minutes, and a piece has 10 s at least
LIMIT, KEPT, FORGET = 300, 8, 600                              # s for an order that goes on alone; so many of them are kept, for so many s
MOST = 1 << 22                                                 # bytes that the command writes; what comes after them is not read. It may think long
ERRORS = 4096                                                  # bytes of the error output, the last ones
LINES, TOOLS = 12, 6                                           # of an answer; the last tools of an order
RESETS = 8                                                     # hours that the clock of Z.ai is ahead of UTC. It says when a limit ends, but not in which zone:
                                                               # on 29 December 2026 it said 16:44:20, and at 15:46:03 in Thailand (UTC+7) it answered again
CALLS, THINKS = 40, 200                                        # requests and tools that are kept of an order; letters of what the model thinks


def plain(words):
    """One line without colours and control characters, as the Pi can show it"""
    words = re.sub(r"\x1b(?:\[[0-?]*[ -/]*[@-~]|\][^\x07\x1b]*(?:\x07|\x1b\\)|[@-Z\\-_])", "", words)
    return " ".join("".join(c if c.isprintable() or c.isspace() else " " for c in words).split())


def spoken(words):
    """Without all that stands there in dim letters: so an agent writes what it only thinks"""
    out, dim, at = [], False, 0
    for code in re.finditer(r"\x1b\[([\d;:]*)m", words):
        out.append("" if dim else words[at:code.start()])
        at, n = code.end(), [int(x or 0) for x in re.split("[;:]", code[1])]
        while n:
            if (one := n.pop(0)) in (38, 48, 58) and n:        # a colour: the numbers behind it are its own, also a 2
                del n[:4 if n[0] == 2 else 2]
            elif one in (0, 2, 22):
                dim = one == 2
    return "".join(out) + ("" if dim else words[at:])


def unmarked(line):
    """A line of Markdown as one reads it. The Pi has only one kind of letters"""
    line = re.sub(r"^(\s*)(?:#{1,6}\s+|[*+]\s+(?=\S))", lambda m: m[1] + ("" if "#" in m[0] else "- "), line)
    line = re.sub(r"(?<![A-Za-z0-9*])\*\*(?=\S)(.+?)(?<=\S)\*\*(?![A-Za-z0-9*])", r"\1", line)
    return "" if re.fullmatch(r"\s*(```\w*|---+)\s*", line) else re.sub(r"`([^`]+)`", r"\1", line)


def lines(words):
    """The same with its line breaks, each a "⏎". A Pi has no room for many: the rest comes behind the last one"""
    all_ = [line for line in map(plain, map(unmarked, words.splitlines())) if line]
    return "⏎".join(all_[:LINES - 1] + [" ".join(all_[LINES - 1:])] * (len(all_) >= LINES))


def short(words, letters, size=BYTES):
    """At most so many letters and bytes. If something is missing, "…" says so. It ends at a space, if there is one near: Thai has few, and
    then at least no sign above or below a letter stays without it"""
    if len(words) <= letters and len(words.encode()) <= size:
        return words
    cut = words[:letters - 1].encode()[:size - 3].decode("utf-8", "ignore")
    rest = words[len(cut):]
    if not rest.startswith(" ") and (space := cut.rfind(" ")) > len(cut) - 40 and space > 0:
        cut = cut[:space]
    elif unicodedata.category(rest[0]) == "Mn":
        while unicodedata.category(cut[-1]) == "Mn":
            cut = cut[:-1]
        cut = cut[:-1]
    return cut.rstrip() + "…"


def ends(words):
    """A long talk on the monitor: how it begins and what was said last. The agent gets all of it"""
    if len(words) <= LETTERS // 3 and len(words.encode()) <= BYTES // 3:
        return words
    last = words[-LETTERS // 6:]
    if 0 <= (space := last.find(" ")) < 40:
        last = last[space + 1:]
    while last and unicodedata.category(last[0]) == "Mn":      # it belongs to a letter that is not there
        last = last[1:]
    return short(words, LETTERS // 6) + " " + last


def masked(words):
    """Without anything that may be a key: what stands behind such a name, what this program has in its environment under such a name, whatever is
    in an address before "@" or after "?", and each long word of letters with digits. Rather one too many"""
    secret = r"[\w-]*(?:key|token|secret|passw(?:or)?d|credential|cookie|auth(?:orization)?)[\w-]*"
    for name, value in os.environ.items():
        if re.fullmatch(secret, name, re.I) and len(value) > 5:
            words = words.replace(value, "***")
    words = re.sub(r"(://)[^/\s@]*@", r"\1***@", words)
    words = re.sub(r"(://[^\s?]*\?)\S+", r"\1***", words)
    words = re.sub(r"\b(bearer|basic)\s+\S+", r"\1 ***", words, flags=re.I)
    words = re.sub(rf"({secret}[\"']?\s*(?:[:=]|\bis\b)\s*)(?!(?:bearer|basic) \*\*\*)[\"']?[^\s\"',;]+", r"\1***", words, flags=re.I)
    return re.sub(r"(?=[\w.+=-]*[A-Za-z])(?=[\w.+=-]*\d)[\w.+=-]{20,}", "***", words, flags=re.ASCII)


class Errors:
    """The end of what a command writes to its error output. A pipe of our own: a child that lives on with it holds up nobody"""
    def __init__(self, turn):
        (self.pipe, self.end), self.tail, self.rest, self.turn = os.pipe(), b"", b"", turn
        os.set_blocking(self.pipe, False)
        asyncio.get_running_loop().add_reader(self.pipe, self.read)

    def read(self):
        try:
            more = os.read(self.pipe, 1 << 16)
        except BlockingIOError:
            return False
        *whole, self.rest = (self.rest + more).split(b"\n")
        if len(self.rest) > MOST >> 4 or not more:             # no line is so long; or it was the last one, without an end
            whole, self.rest = whole + [self.rest], b""
        for line in whole:
            if line.startswith(b"claw-trace "):
                try:
                    self.turn.event(json.loads(line[11:]))
                except (ValueError, TypeError, AttributeError, KeyError, RecursionError):
                    pass
            else:
                self.tail = (self.tail + line + b"\n")[-ERRORS:]
        if not more:
            asyncio.get_running_loop().remove_reader(self.pipe)
        return bool(more)

    def last(self):
        """Its last line, and that was all"""
        for _ in range(64):                                    # a pipe has 64 KB at most, so this is all of it
            if not self.read():
                break
        asyncio.get_running_loop().remove_reader(self.pipe)
        os.close(self.pipe)
        self.tail += self.rest
        all_ = [line for line in map(plain, self.tail.decode("utf-8", "replace").splitlines()) if line]
        return short(masked(all_[-1]), 200, 400) if all_ else ""


class Events:
    """What a command with --stream says about itself, line by line. Whatever has another form is passed over"""
    def __init__(self, turn, claw):
        self.turn, self.claw, self.rest, self.ids, self.words, self.result = turn, claw, b"", {}, [], None
        self.seen = False                                      # is there any event?

    def feed(self, data):
        *whole, self.rest = (self.rest + data).split(b"\n")
        for line in whole:
            try:
                self.event(json.loads(line))
            except (ValueError, TypeError, AttributeError, KeyError, RecursionError):
                pass

    def event(self, e):
        kind, turn = e.get("type"), self.turn
        self.seen = self.seen or kind in ("system", "assistant", "user", "result")
        if kind == "system":
            if isinstance(e.get("model"), str):
                self.claw.model = turn.model = short(plain(e["model"]), 40, 50)
            if isinstance(e.get("tools"), list):
                self.claw.tools = short(" · ".join(plain(t) for t in e["tools"] if isinstance(t, str)), 60, 180)
        elif kind == "result":
            self.result = e.get("result") if isinstance(e.get("result"), str) else None
            if e.get("is_error"):
                raise Refused("502 Bad Gateway", "ตัวแทนบอกว่าทำไม่สำเร็จ")
            u = e.get("usage") or {}
            if type(u.get("input_tokens")) is int and type(u.get("output_tokens")) is int:
                turn.tokens = f"{u['input_tokens']}in/{u['output_tokens']}out"
        elif kind in ("assistant", "user"):
            for part in e["message"]["content"]:
                if kind == "assistant" and part.get("type") == "text":
                    self.words.append(part["text"])
                elif kind == "assistant" and part.get("type") == "tool_use":
                    self.words = []                            # what it says before it looks is not the answer
                    given = part.get("input") or {}
                    file = next((plain(given[k]).rsplit("/", 1)[-1] for k in ("file_path", "path", "file") if isinstance(given.get(k), str)), "")
                    turn.tools.append(["."] + [short(plain(part["name"]) + (f" ({file})" if file else ""), 40, 80)])
                    self.ids[part.get("id")] = turn.tools[-1]
                elif kind == "user" and part.get("type") == "tool_result" and part.get("tool_use_id") in self.ids:
                    self.ids[part["tool_use_id"]][0] = "!" if part.get("is_error") else "+"

    def answer(self):
        return self.result or "\n".join(self.words)


async def surely(job):
    """Waits for the end of this in any case. If somebody wanted to end us meanwhile, that comes after it"""
    job, ends, me = asyncio.ensure_future(job), 0, asyncio.current_task()
    while not job.done():
        try:
            await asyncio.wait({job})
        except asyncio.CancelledError:
            ends += 1
            me.uncancel()
    for _ in range(ends):
        me.cancel()
    return job.result()


def below():
    """All processes that come from this one: {number: (its parent, is it dead already)}"""
    if os.path.exists(f"/proc/self/task/{os.getpid()}/children"):
        ours, new = {}, [os.getpid()]
        while new:                                             # only our own ones: to read all of a computer takes too long
            parent = new.pop()
            try:
                for thread in os.listdir(f"/proc/{parent}/task"):
                    for pid in map(int, pathlib.Path(f"/proc/{parent}/task/{thread}/children").read_text().split()):
                        ours[pid] = parent, pathlib.Path(f"/proc/{pid}/stat").read_text(errors="replace").rpartition(")")[2].split()[0] in "ZX"
                        new.append(pid)
            except OSError:                                    # it has just ended. The next round sees what became of its children
                pass
        return ours
    all_ = {}
    with subprocess.Popen(["ps", "-A", "-o", "pid=,ppid=,stat="], stdout=subprocess.PIPE, text=True) as ps:
        for pid, parent, state in map(str.split, ps.stdout):
            if int(pid) != ps.pid:
                all_[int(pid)] = int(parent), state[0] == "Z"
    ours, new = {}, {os.getpid()}
    while new := {pid for pid, (parent, _) in all_.items() if parent in new and pid not in ours}:
        ours.update((pid, all_[pid]) for pid in new)
    return ours


def keep_orphans():
    """Linux gives us each process whose parent has ended, if it comes from us. So none gets lost, also if it has left its group. A Mac cannot do
    that: there such a one is found only as long as its parent lives"""
    if sys.platform == "linux":
        ctypes.CDLL(None).prctl(36, 1, 0, 0, 0)                # PR_SET_CHILD_SUBREAPER


def its():
    """The same without the voice, which is not the agent's"""
    all_, ours = below(), {p.pid for p in voice.SPARED}

    def spared(pid):
        while pid in all_ and pid not in ours:
            pid = all_[pid][0]
        return pid in ours
    return {pid: about for pid, about in all_.items() if not spared(pid)}


async def end(p):
    """Ends the command and everything that it has started. Only one runs at a time, so all that comes from us is its"""
    until, nobody, found = time.monotonic() + 5, 0, its()                 # before the first one ends: later nobody knows whose child it was
    try:
        os.killpg(p.pid, signal.SIGKILL)
    except (ProcessLookupError, PermissionError):              # a Mac says the second if only dead ones are in it
        pass
    while True:
        for pid, (parent, dead) in found.items():
            try:
                if not dead:
                    os.kill(pid, signal.SIGKILL)
                elif parent == os.getpid() and pid != p.pid:   # we have got it from Linux, so we have to bury it
                    os.waitpid(pid, os.WNOHANG)
            except (ProcessLookupError, ChildProcessError):
                pass
        found = its()
        # A child whose parent ends just now comes to us, and may be missing in what was read a moment before. So this counts only when the command
        # itself is gone, and twice in a row
        nobody = nobody + 1 if not found and p.returncode is not None else 0
        if nobody == 2:
            break
        if time.monotonic() > until:
            log("something of the command does not end")
            raise Refused("502 Bad Gateway", "บางส่วนของคำสั่งยังไม่ยอมหยุด")
        await asyncio.sleep(.01)


async def ask(command, question, folder, seconds, events=None, turn=None):
    """Runs the command -> its answer, as it came. Raises Refused with a sentence for the monitor. turn: gets what a developer wants to know"""
    turn = turn or Turn()
    turn.ran, turn.ran_at, errors, good = time.monotonic(), time.strftime("%H:%M:%S"), Errors(turn), False
    words = [question if w == "{}" else w for w in command]
    try:
        p = await surely(asyncio.create_subprocess_exec(*words, cwd=folder, start_new_session=True, stdin=asyncio.subprocess.PIPE,
                                                        stdout=asyncio.subprocess.PIPE, stderr=errors.end))
    except OSError as e:
        turn.exit, turn.ran_ms = "does not start", 0
        errors.last()
        raise Refused("502 Bad Gateway", f"เริ่มคำสั่งไม่ได้: {e.strerror}") from None
    finally:
        os.close(errors.end)

    async def give():
        try:
            if "{}" not in command:
                p.stdin.write(question.encode() + b"\n")
                await p.stdin.drain()
            p.stdin.close()
        except OSError:                                        # it does not want to read. That is its own business
            pass

    async def take():
        got = bytearray()
        while len(got) < MOST and (more := await p.stdout.read(min(MOST - len(got), 1 << 16))):
            got += more
            turn.bytes = len(got)
            if events:
                events.feed(more)
        if events:
            events.feed(b"\n")
        return got, len(got) == MOST

    try:
        async with asyncio.timeout(seconds):
            _, got = await asyncio.gather(give(), take())
            got, much = got
            code = None if much else await p.wait()
            good = not code
            turn.exit = "too much" if much else f"exit {code}" if code >= 0 else f"signal {-code}"
    except TimeoutError:
        turn.exit = "time over"
        raise Refused("504 Gateway Timeout", f"ไม่มีคำตอบใน {seconds:g} วินาที") from None
    finally:                                                   # also if the Pi has hung up, or somebody has said "หยุด"
        try:
            await surely(end(p))
        finally:
            turn.ran_ms, error = round((time.monotonic() - turn.ran) * 1000), errors.last()
            turn.error = "" if good else error
    if code:
        raise Refused("502 Bad Gateway", turn.used_up() or f"คำสั่งล้มเหลว (รหัส {code})")
    answer = events.answer() if events and events.seen else spoken(got.decode("utf-8", "replace"))
    if not plain(answer):
        raise Refused("502 Bad Gateway", "คำสั่งไม่ได้ตอบอะไร")
    return answer


PHRASE = contextvars.ContextVar("phrase", default=None)        # the name in the request that is being answered
HALT = contextvars.ContextVar("halt", default=None)            # the same, if it only wants to know whether somebody says "หยุด"
WORDS = 1 << 15                                                # bytes of an order that comes as words. Three minutes are about 6000
PIECE = contextvars.ContextVar("piece", default=None)          # (LONG, K)
AFTER = contextvars.ContextVar("after", default=None)          # (LONG, N)
SO_FAR = contextvars.ContextVar("so far", default=None)        # the same, if somebody still speaks


class Long:
    """What was said so far by somebody who has not ended yet"""
    def __init__(self):
        self.words, self.seconds, self.at = {}, {}, time.monotonic()

    def __str__(self):
        return " ".join(self.words[k] for k in sorted(self.words) if self.words[k])


class Turn:
    def __init__(self):
        self.state, self.question, self.answer, self.ended = "ears", "", "", None
        self.model, self.tokens, self.tools = "", "", []
        self.task, self.halted, self.speech, self.stays, self.telling, self.own = None, False, {}, True, None, ""
        self.at, self.heard_ms = time.strftime("%H:%M:%S"), None       # for the page "Debug"
        self.ran, self.ran_at, self.ran_ms, self.exit, self.bytes, self.error = None, "", None, "", 0, ""
        self.calls, self.thinks, self.writes, self.events = {}, "", ("", ""), False   # events: the command says itself which tools it uses, on its output

    def event(self, e):
        """What happens behind the command, as it tells on its error output. Nothing of it is ever in the log"""
        kind, name = e["kind"], str(e.get("id"))
        words = lambda v: short(masked(plain(v if isinstance(v, str) else json.dumps(v, ensure_ascii=False))), THINKS)
        if kind == "answer":
            self.writes = name, short(lines(e["text"]), LETTERS)
            return
        if name.split(".")[0] != self.writes[0] or kind == "tool":                     # what it said before it looked is not the answer
            self.writes = "", ""
        if kind == "thinking":
            text = words(e["text"])
            self.thinks = ("…" if isinstance(e.get("letters"), int) and e["letters"] > len(text) else "") + text
        elif kind in ("request", "tool"):
            if (kind, name) not in self.calls and len(self.calls) >= CALLS:
                return
            call = self.calls.setdefault((kind, name), {})
            call.update((k, v if isinstance(v, (int, float)) else [words(x) for x in v[:12]] if isinstance(v, list) else words(v)) for k, v in e.items() if v is not None)
            if kind == "request":
                self.model = short(call.get("model", ""), 40, 50) or self.model
                both = [[c.get(k) for (what, _), c in self.calls.items() if what == "request" and type(c.get(k)) is int] for k in ("tokens_in", "tokens_out")]
                if not self.events and all(both):
                    self.tokens = f"{sum(both[0])}in/{sum(both[1])}out"
            elif not self.events:                              # for the terminal, as with --stream
                if "shown" not in call:
                    call["shown"] = ["."] + [short(call.get("name", "?") + (f" ({file})" if (file := self.file(e.get("with"))) else ""), 40, 80)]
                    self.tools.append(call["shown"])
                if "status" in call or "error" in call:
                    call["shown"][0] = "+" if call.get("status") == "ok" and "error" not in call else "!"

    @staticmethod
    def file(given):
        """Which file a tool looks at, if it says so"""
        try:
            given = json.loads(given) if isinstance(given, str) else given
            return next((masked(plain(given[k]).rstrip("/").rsplit("/", 1)[-1]) for k in ("file_path", "path", "file", "pattern") if isinstance(given.get(k), str)), "")
        except (ValueError, AttributeError):
            return given.rsplit("/", 1)[-1] if isinstance(given, str) and re.fullmatch(r"[^\s{}]{1,40}", given) else ""

    def used_up(self):
        """A sentence for the monitor if the last request was refused because the plan is used up (Z.ai: 1308 for five hours, 1310 for the week), with the time when that ends"""
        last = [c for (kind, _), c in self.calls.items() if kind == "request"][-1:]
        if not last or last[0].get("status") != 429 or not re.search(r"\b13(?:08|10)\b", why := str(last[0].get("error", ""))):
            return ""
        says, at = "โควตาของโมเดลหมดชั่วคราว", re.search(r"reset at (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)", why)
        try:
            if RESETS is None or not at:
                return says
            ends = datetime.datetime.fromisoformat(at[1]).replace(tzinfo=datetime.timezone(datetime.timedelta(hours=RESETS))).astimezone()
        except ValueError:                                     # no such day
            return says
        day = "" if ends.date() == datetime.date.today() else f"วันที่ {ends.day}/{ends.month} "
        return f"{says} ใช้ได้อีกครั้ง {day}{ends:%H:%M} น."

    def told(self):
        """The same for the page Debug, line by line, the newest ones if it is too much. The first sign: Q a request, A its answer, T a tool, R its result, E an error"""
        out, ms = [], lambda n: f"{n} ms" if n < 1000 else f"{n / 1000:.1f} s"
        size = lambda n: f"{n} B" if n < 1000 else f"{n / 1000:.1f} KB"
        number = lambda c, k: type(c.get(k)) in (int, float)
        for (kind, name), c in self.calls.items():
            when = time.strftime("%H:%M:%S", time.localtime(c["at"])) if number(c, "at") else " " * 8
            if kind == "request":
                out.append(f"Q{when}" + " · ".join(x for x in (f"{c.get('method', '')} {c.get('url', '')}".strip(), str(c.get("model", "")), size(c["out"]) + " out" if number(c, "out") else "",
                                                               f"{c['messages']} messages" if number(c, "messages") else "") if x))
                back = [f"HTTP {c['status']}" if "status" in c else "", size(c["in"]) + " in" if number(c, "in") else "", ms(c["ms"]) if number(c, "ms") else "",
                        f"first {ms(c['first'])}" if number(c, "first") else "", f"{c.get('tokens_in', '?')}in/{c.get('tokens_out', '?')}out" if "tokens_in" in c or "tokens_out" in c else "",
                        f"{c['tokens_thinking']} thinking" if number(c, "tokens_thinking") else "", str(c.get("finish", ""))]
            else:
                out.append(f"T{when}{name} {c.get('name', '?')} {c.get('with', '')}")
                back = [str(c.get("status", "")), size(c["in"]) if number(c, "in") else "", ms(c["ms"]) if number(c, "ms") else "", f"\"{short(c['back'], 80)}\"" if c.get("back") else ""]
            if any(back):
                out.append(("A" if kind == "request" else "R") + "→ " + " · ".join(x for x in back if x))
            elif "error" not in c:
                out.append(("A" if kind == "request" else "R") + "…")
            if c.get("error"):
                out.append(f"E{c['error']}")
        while len("⏎".join(out).encode()) > BYTES - 60:
            del out[0]
        return "⏎".join(out)


def halts(question, stop):
    """Nothing but one of these words, also several times ("หยุด หยุด") and with a polite ending. "หยุดเพลงนี้" is an order as any other"""
    word = "".join(c for c in question.casefold() if unicodedata.category(c)[0] in "LM")
    return bool(stop) and bool(re.fullmatch(f"(?:{'|'.join(map(re.escape, stop))})+(นะ)?(ครับ|ค่ะ|คะ|นะ|please)?", word))


def stray(question, least, short=()):
    """One word that somebody in the room has said is no order, unless it is in the list "short", alone or with a polite ending. Thai has no
    spaces: there the letters count, without vowels above and below"""
    word = "".join(c for c in question.casefold() if unicodedata.category(c)[0] in "LM")
    if word in short or re.sub("(นะ)?(ครับ|ค่ะ|คะ|นะ|please)$", "", word) in short:
        return False
    letters = [c for c in question if unicodedata.category(c)[0] == "L"]
    return len(letters) < least or (all(c < "\u0250" for c in letters) and len(question.split()) < 2 <= least)


class Look(Exception):
    """GET /turn?phrase=NAME, /trace?phrase=NAME or /about: what comes back"""


class Speech(Exception):
    """GET /speech?phrase=NAME, maybe with &to=home or &now"""


async def spoken_to(writer, reader, name, body):
    """server.py gives a Pi 3 s to take an answer. This one it takes as fast as it speaks"""
    writer.write(f"HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nX-Voice: {name}\r\nContent-Length: {len(body)}\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n".encode())
    async with asyncio.timeout(3 * voice.SECONDS):
        for i in range(0, len(body), 1 << 16):
            writer.write(body[i:i + (1 << 16)])
            await writer.drain()
        writer.write_eof()
        while await reader.read(1 << 12):
            pass


class Said:
    """What the Pi has written down itself: the words, of how many seconds, and how long that took. ms None: somebody has typed them"""
    def __init__(self, words, seconds, ms):
        self.words, self.seconds, self.ms = words, seconds, ms


async def body_of(reader, headers):
    size = headers.get("content-length", "")
    if "transfer-encoding" in headers or not re.fullmatch(r"\d{1,9}", size, re.ASCII):
        raise Refused("411 Length Required", "say in Content-Length how many bytes will come")
    if int(size) > WORDS:
        raise Refused("413 Content Too Large", "ยาวเกินไป")
    async with asyncio.timeout(10):
        return plain((await reader.readexactly(int(size))).decode("utf-8", "replace"))


def named(head, claw):
    """What server.py does not know: the names of orders. It reads each request with head(), and what stands behind a "?" is nothing to it"""
    theirs = server.answer

    async def ours(reader):
        first, headers = await head(reader)
        if line := re.fullmatch(r"(GET /turn|GET /trace|POST " + re.escape(server.PATH) + r")\?(phrase|stop|so-far)=([\w-]{8,40}) HTTP/1\.[01]", first, re.ASCII):
            if line[1].startswith("GET") and line[2] == "phrase" and "origin" not in headers:
                raise Look(claw.trace(line[3]) if "trace" in line[1] else claw.look(line[3]))
            if line[1].startswith("POST"):
                {"phrase": PHRASE, "stop": HALT, "so-far": SO_FAR}[line[2]].set(line[3])
        if line := re.fullmatch(r"POST /v1/audio/pieces\?of=([\w-]{8,40})&number=(\d{1,2}) HTTP/1\.[01]", first, re.ASCII):
            PIECE.set((line[1], int(line[2])))
            return f"POST {server.PATH} HTTP/1.1", headers
        if line := re.fullmatch("POST " + re.escape(server.PATH) + r"\?phrase=([\w-]{8,40})&after=([\w-]{8,40})&pieces=(\d{1,2}) HTTP/1\.[01]", first, re.ASCII):
            PHRASE.set(line[1]), AFTER.set((line[2], int(line[3])))
        if "origin" not in headers and (line := re.fullmatch(r"POST /v1/orders\?(?:phrase=([\w-]{8,40})&(?:seconds=(\d{1,3}(?:\.\d)?)&ears-ms=(\d{1,7})|typed)|stop=([\w-]{8,40})) HTTP/1\.[01]", first, re.ASCII)):
            words = await body_of(reader, headers)
            raise Look(await claw.halt(line[4], words=words) if line[4] else await claw.order(line[1], b"", Said(words, float(line[2] or 0), int(line[3]) if line[3] else None)))
        if "origin" not in headers and (text := pressed(first, claw.turns)) is not None:
            raise Look(text)
        if (line := re.fullmatch(r"GET /speech\?phrase=([\w-]{8,40})(&to=home|&now)? HTTP/1\.[01]", first, re.ASCII)) and "origin" not in headers:
            raise Speech(line[1], line[2] or "")
        if re.fullmatch(r"GET /about HTTP/1\.[01]", first, re.ASCII) and "origin" not in headers:
            raise Look(claw.about())
        if claw.talk and "origin" not in headers and (text := await claw.talk.asked(first)) is not None:
            raise Look(text)
        if claw.door and "origin" not in headers and (text := await claw.door.asked(first)) is not None:
            raise Look(text)
        return first, headers

    async def answer(reader, writer):
        try:
            return await theirs(reader, writer)
        except Look as e:
            return "200 OK", "application/json; charset=utf-8", json.dumps({"text": e.args[0]}, ensure_ascii=False).encode()
        except Speech as e:
            name, how = e.args
            try:
                body = await (claw.telling(name).tell(reader, writer) if how == "&now" else claw.speech(name, bool(how)))
            except Refused as r:
                return r.status, "application/json; charset=utf-8", json.dumps({"error": {"message": r.why}}, ensure_ascii=False).encode()
            if how == "&to=home":
                return "200 OK", "text/plain", body
            return None if how else await spoken_to(writer, reader, *body)             # it has been sent already
    server.head, server.answer = ours, answer


class Claw:
    """An engine for server.py: it hears a phrase and has a text for it, but one with an answer"""
    def __init__(self, name, ears, command, folder, patience, limit, least=LEAST, short=SHORT, stream=False, model="", tools="", stop=STOP, engine="", way="", talk=None, door=None, long=LONG):
        self.name, self.ears, self.command, self.folder, self.patience, self.limit, self.least = name, ears, command, folder, patience, limit, least
        self.short, self.stop = set(short.casefold().split()), stop.casefold().split()
        self.stream, self.model, self.tools = stream, plain(model), " · ".join(plain(tools).split())
        self.engine, self.way = masked(plain(engine or ears.name)), masked(plain(way or pathlib.Path(command[0]).name))
        self.turn, self.phrases, self.last, self.turns, self.talk, self.door = asyncio.Lock(), 0, None, {}, talk, door
        self.voice = None                                      # voice.Voice
        self.long, self.talks = long, {}                       # {LONG: Long}

    async def alone(self, turn, samples, before=None, said=None):
        """An order that nobody waits for at the other end of a line. before: the Long that these samples end. said: a Said, and then there are no samples"""
        begin, seconds = time.monotonic(), said.seconds if said else len(samples) / 2 / server.sound.RATE
        async with self.turn:
            try:
                try:
                    if said:
                        turn.question, turn.own = said.words, "the keyboard" if said.ms is None else "the Pi itself"
                    else:
                        async with asyncio.timeout(self.patience):
                            words = "" if before and seconds < .2 else plain((await self.ears.hear(samples))[0])  # nothing was left behind the last piece
                            turn.question = short(words, LETTERS // 3, BYTES // 3) if not before else f"{before} {words}".strip()
                            seconds += sum(before.seconds.values()) if before else 0
                finally:
                    turn.heard_ms = said.ms if said else round((time.monotonic() - begin) * 1000)
                if halts(turn.question, self.stop):            # nothing runs, else it would have come with "stop="
                    turn.state = "stopped"
                    raise Refused("", "ไม่มีคำสั่งให้หยุด")
                if stray(turn.question, self.least, self.short) and not (said and said.ms is None and turn.question):       # who types two letters means them
                    turn.state = "nothing"
                    letters = len(turn.question.strip(" .…?!"))
                    if seconds >= 2 and letters < 3 * seconds:  # somebody speaks, about ten letters a second, but too far away or beside a fan
                        raise Refused("", "ฟังไม่ออก ลองพูดใกล้ขึ้น")
                    raise Refused("", "สั้นเกินไป ไม่ได้ส่งต่อ" if letters else "ไม่ได้ยินคำพูด")
                if self.talk and (to := await self.talk.addressed(turn.question)):
                    turn.answer = short(lines(await self.talk.say(turn, next(n for n, t in self.turns.items() if t is turn), **to)), LETTERS)
                    turn.state = "done"
                    return
                if (before or said) and seconds > self.long:
                    await press(turn, f"พูดยาว {seconds:.0f} s", "พูดยาว และไม่ได้กดส่ง")
                    turn.answer = ""
                turn.state = "works"
                turn.model = self.model
                turn.events = self.stream
                turn.stays = False                             # only what the model says may be spoken by a service outside. A reply of an agent in herdr never is
                turn.answer = short(lines(await ask(self.command, turn.question, self.folder, self.limit, Events(turn, self) if self.stream else None, turn)), LETTERS)
                turn.state = "done"
            except TimeoutError:
                turn.state, turn.answer = "failed", "ถอดเสียงนานเกินไป"
            except Refused as e:
                turn.answer = e.why if turn.state != "ears" else "ถอดเสียงไม่ได้ ตัวถอดเสียงมีปัญหา"
                turn.state = turn.state if turn.state in ("nothing", "stopped") else "failed"
            except asyncio.CancelledError:
                if not turn.halted:                            # the bridge itself ends
                    raise
                turn.task.uncancel()
                turn.state, turn.answer = "stopped", "หยุดแล้ว"
            except Exception as e:                             # else it would work for ever, for the Pi
                turn.state, turn.answer = "failed", "bridge มีข้อผิดพลาด"
                log(f"{self.name}: {type(e).__name__}")
        turn.ended = time.monotonic()
        self.phrases, self.last = self.phrases + 1, round((turn.ended - begin) * 1000)
        log(f"{self.name}: an order, {turn.state} after {self.last} ms")

    async def halt(self, name, samples=b"", words=None):
        """Somebody says something while an order runs -> is it "หยุด"? Then nothing of that order runs any more when this returns"""
        try:
            async with asyncio.timeout(self.patience):
                question = plain((await self.ears.hear(samples))[0]) if words is None else words
        except TimeoutError:
            raise Refused("504 Gateway Timeout", "ถอดเสียงนานเกินไป") from None
        turn = self.turns.get(name)
        if not halts(question, self.stop) and not refused(turn, question):
            return "no"
        if turn and not turn.task.done():
            if not turn.halted:
                turn.halted = True
                turn.task.cancel()
            await asyncio.wait({turn.task})
            if turn.state != "stopped" and "ยังไม่ยอมหยุด" in turn.answer:
                raise Refused("502 Bad Gateway", turn.answer)
        return "stopped"

    def look(self, name):
        for old in [n for n, t in self.turns.items() if t.ended and time.monotonic() - t.ended > FORGET]:
            del self.turns[old]
        t = self.turns.get(name)
        works, writes = t and t.state == "works", t and t.writes[1]
        return self.fields(*(["unknown"] + [""] * 5 if not t else ["writes" if works and writes else t.state, ends(t.question), (writes or t.thinks) if works else t.answer, t.model, t.tokens, "⏎".join("".join(x) for x in t.tools[-TOOLS:])]))

    def telling(self, name):
        t = self.turns.get(name)
        if not self.voice:
            raise Refused("501 Not Implemented", "this bridge has no voice")
        if not t:
            raise Refused("404 Not Found", "there is no such answer")
        t.telling = t.telling or voice.Telling(self.voice, t, lambda piece: masked(piece).replace(self.folder.name, " "))
        return t.telling

    async def speech(self, name, home):
        """Once for each order, however often the Pi asks: a loudspeaker of the home must not say it twice"""
        t = self.turns.get(name)
        if not self.voice:
            raise Refused("501 Not Implemented", "this bridge has no voice")
        if not t or t.state != "done":
            raise Refused("404 Not Found", "there is no such answer")
        if home not in t.speech:
            answer = masked(t.answer).replace(self.folder.name, " ")
            t.speech[home] = asyncio.ensure_future(self.voice.at_home(answer) if home else self.voice.wav(answer, t.stays))
        return await asyncio.shield(t.speech[home])

    def trace(self, name):
        self.look("")
        t = self.turns.get(name)
        if not t:
            return self.fields(*[""] * 11)
        ms = lambda n: "" if n is None else str(n)
        ran = t.ran_ms if t.ran_ms is not None or t.ran is None else round((time.monotonic() - t.ran) * 1000)
        return self.fields(t.at, t.own if t.own else short(self.engine, 80, 200), ms(t.heard_ms), short(self.way, 120, 300), t.ran_at, ms(ran), t.exit, str(t.bytes), str(len(t.answer.replace("⏎", ""))) if t.state == "done" else "", t.error, t.told())

    def about(self):
        return self.fields(self.model, self.tools, self.folder.name)

    @staticmethod
    def fields(*all_):
        return "|".join(x.replace("|", "¦") for x in all_)

    async def piece(self, name, number, samples):
        """It may come twice, if the Pi has not got the answer"""
        for old in [n for n, t in self.talks.items() if time.monotonic() - t.at > FORGET]:
            del self.talks[old]
        if number >= PIECES:
            raise Refused("413 Content Too Large", "ยาวเกินไป")
        try:
            async with asyncio.timeout(self.patience):
                words = plain((await self.ears.hear(samples))[0])
        except TimeoutError:
            raise Refused("504 Gateway Timeout", "ถอดเสียงนานเกินไป") from None
        while name not in self.talks and len(self.talks) >= KEPT:
            del self.talks[next(iter(self.talks))]
        talk = self.talks.setdefault(name, Long())
        talk.words[number], talk.seconds[number], talk.at = words, len(samples) / 2 / server.sound.RATE, time.monotonic()
        return ends(str(talk))

    async def order(self, name, samples, said=None):
        """It begins to work, and this comes back at once"""
        self.look("")
        if name in self.turns:
            return "taken"
        if self.turn.locked():
            raise Refused("503 Service Unavailable", "คำสั่งก่อนหน้ายังทำงานอยู่")
        before = None
        if after := AFTER.get():
            before = self.talks.pop(after[0], None)
            if not before or sorted(before.words) != list(range(after[1])):
                raise Refused("409 Conflict", "ส่วนหนึ่งของที่พูดหายไป ไม่ได้ส่ง")
        while len(self.turns) >= KEPT:
            del self.turns[next(iter(self.turns))]
        turn = self.turns[name] = Turn()
        turn.task = asyncio.create_task(self.alone(turn, samples, before, said))
        await asyncio.sleep(0)                             # so that it has the lock before anybody else asks
        return "taken"

    async def hear(self, samples):
        if piece := PIECE.get():
            return await self.piece(*piece, samples), 0
        if name := HALT.get():
            return await self.halt(name, samples), 0
        if SO_FAR.get():                                       # late words are worth nothing, and the end of the sentence is not to wait for them
            try:
                async with asyncio.timeout(2):
                    return short(plain((await self.ears.hear(samples))[0]), LETTERS // 3, BYTES // 3), 0
            except TimeoutError:
                raise Refused("504 Gateway Timeout", "ถอดเสียงนานเกินไป") from None
        if name := PHRASE.get():
            return await self.order(name, samples), 0
        if self.turn.locked():                                 # an order that waits for minutes would come as a surprise
            raise Refused("503 Service Unavailable", "คำสั่งก่อนหน้ายังทำงานอยู่")
        async with self.turn:
            begin = time.monotonic()
            question = ""
            try:
                async with asyncio.timeout(self.patience):
                    question = plain((await self.ears.hear(samples))[0])
                    if halts(question, self.stop):
                        raise Refused("", "ไม่มีคำสั่งให้หยุด")
                    if question:
                        heard = time.monotonic()
                        answer = plain(await ask(self.command, question, self.folder, self.patience, Events(Turn(), self) if self.stream else None))
                        log(f"{self.name}: ears {(heard - begin) * 1000:.0f} ms, command {(time.monotonic() - heard) * 1000:.0f} ms")
            except TimeoutError:
                if not question:
                    raise Refused("504 Gateway Timeout", "ถอดเสียงนานเกินไป") from None
                answer = f"(ไม่มีคำตอบใน {self.patience:g} วินาที)"
                log(f"{self.name}: no answer in {self.patience:g} s")
            except Refused as e:
                if not question:
                    raise
                answer = f"({e.why})"                          # what was heard is worth showing in any case
                log(f"{self.name}: no answer, {e.status or 'nothing to stop'}")
            self.phrases, self.last = self.phrases + 1, round((time.monotonic() - begin) * 1000)
            if not question:                                   # a door
                return "", self.last
            question = short(question, LETTERS // 3, BYTES // 3)
            return f"{question} → {short(answer, LETTERS - len(question) - 3, BYTES - len(question.encode()) - 5)}", self.last

    async def health(self):
        return {"ok": True, "phrases": self.phrases, "last_ms": self.last, "ears": await self.ears.health()}


def only(addresses):
    """Hangs up on everybody else"""
    serve = server.serve

    async def guarded(reader, writer):
        peer = writer.get_extra_info("peername")
        if isinstance(peer, tuple):
            who = ipaddress.ip_address(peer[0].split("%")[0])
            if (getattr(who, "ipv4_mapped", None) or who) not in addresses:
                log("hung up: somebody who is not the Pi")
                return writer.transport.abort()
        await serve(reader, writer)
    return guarded


def main():
    o = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    o.add_argument("--ears", required=True, metavar="NAME=ADDRESS", help="the speech model, as server.py wants it")
    o.add_argument("--command", required=True, type=shlex.split, help="gets a question, prints an answer")
    o.add_argument("--only", required=True, action="append", type=ipaddress.ip_address, metavar="ADDRESS", help="the Pi. May be there several times")
    o.add_argument("--folder", type=pathlib.Path, help="where the command runs: empty at the start (a new one in /tmp)")
    o.add_argument("--name", default="claw", help="what stands before the text on the monitor (claw)")
    o.add_argument("--listen", action="append", metavar="ADDRESS:PORT", help="if not: 127.0.0.1:6416")
    o.add_argument("--lan", action="store_true", help="listen in the network at home, port 6416")
    o.add_argument("--patience", type=float, default=PATIENCE, metavar="SECONDS", help=f"for ears and command together ({PATIENCE})")
    o.add_argument("--limit", type=float, default=LIMIT, metavar="SECONDS", help=f"for the command, if the Pi does not wait on the line ({LIMIT})")
    o.add_argument("--least", type=int, default=LEAST, metavar="LETTERS", help=f"an order has so many at least, and in English two words ({LEAST})")
    o.add_argument("--short", default=SHORT, metavar="WORDS", help=f"orders although they are shorter than that; \"\" for none ({SHORT})")
    o.add_argument("--stop", default=STOP, metavar="WORDS", help=f"they end the order that runs; \"\" for none ({STOP})")
    o.add_argument("--long", type=float, default=LONG, metavar="SECONDS", help=f"a talk that is longer goes out only with a press of the button ({LONG})")
    o.add_argument("--stream", action="store_true", help="the command writes events as JSON, and not only its answer")
    o.add_argument("--model", default="", help="which one the command asks, for the monitor. With --stream it says so itself")
    o.add_argument("--engine", default="", help="what the ears are, for the page Debug of the Pi: \"openthai i7, Intel GPU, on black\"")
    o.add_argument("--way", default="", help="the way to the model, for the same page: \"thClaws 0.9.4 → api.z.ai\". If not: the name of the command")
    o.add_argument("--tools", default="", help="which tools it may use, for the monitor: \"Ls Read Grep\"")
    o.add_argument("--voice", type=voice.parsed, action="append", default=[], metavar="off|edge|vachana|[NAME=]COMMAND", help="off: none; edge: a service of Microsoft gets the text of each answer; vachana: on this computer; or your own: text on its standard input, WAV on its standard output: the Pi says its answers. Several times: if one fails, the next one")
    o.add_argument("--voices", type=pathlib.Path, default=pathlib.Path.home() / ".local/share/claw-voices", metavar="FOLDER", help="where edge and vachana are: tools/voices.sh")
    o.add_argument("--loud", type=float, default=0, metavar="DB", help="0 to 15: speech that is louder at the same peak, for a small loudspeaker. 0: as it comes. Needs ffmpeg")
    o.add_argument("--home", type=shlex.split, metavar="COMMAND", help="lets a loudspeaker of the home say a text: tools/claw-say.py")
    o.add_argument("--herdr", type=pathlib.Path, metavar="SOCKET", help="where herdr_view.py listens: for the page herdr, and to talk to one of our agents")
    o.add_argument("--rtc", type=pathlib.Path, metavar="SOCKET", help="where rtc_door.py listens: somebody may look at the Pi from a browser")
    o = o.parse_args()
    if not o.command:
        sys.exit("--command is empty")
    listen = (o.listen or ["127.0.0.1:6416"]) + ([f"{server.lan()}:6416"] if o.lan else [])
    folder = o.folder or pathlib.Path(tempfile.mkdtemp(prefix="claw-"))
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    if o.folder and any(folder.iterdir()) and not (folder / ".claw").exists():
        sys.exit(f"{folder} is not empty. The command must not find anything there that is worth something")
    (folder / ".claw").touch()
    if "/" in o.command[0]:                                    # it does not run here, but in that folder
        o.command[0] = str(pathlib.Path(o.command[0]).resolve())
    server.options = argparse.Namespace(listen=listen, longest=30, patience=o.patience, outside=False)
    claw = Claw(o.name, server.Engine(o.ears), o.command, folder.resolve(), o.patience, o.limit, o.least, o.short, o.stream, o.model, o.tools, o.stop, o.engine, o.way, Talk(o.herdr) if o.herdr else None, Door(o.rtc) if o.rtc else None, o.long)
    server.engines, server.connections = {o.name: claw}, 0
    named(server.head, claw)
    if not 0 <= o.loud <= 15:
        raise SystemExit("--loud: 0 to 15 dB")
    o.voice = [v for what in o.voice for v in voice.known(what, o.voices.expanduser().absolute())]
    if o.voice or o.home:
        for c in (*(c for _, c, _ in o.voice), o.home):
            if c and "/" in c[0]:
                c[0] = os.path.abspath(c[0])           # and not where a link leads: a Python environment is one
        claw.voice = voice.Voice(o.voice, o.home, folder.resolve(), o.loud)
        claw.voice.ready()
    keep_orphans()
    server.serve = only(set(o.only))
    # As with Ctrl-C: else the command would live on, and nobody would know of it
    signal.signal(signal.SIGINT, signal.default_int_handler)   # a shell that starts it with "&" has it ignored, and then neither would end it
    signal.signal(signal.SIGTERM, lambda *_: os.kill(os.getpid(), signal.SIGINT))
    try:
        asyncio.run(server.main())
    except KeyboardInterrupt:
        pass
    except OSError as e:
        sys.exit(f"it cannot listen there: {e.strerror or e}")


if __name__ == "__main__":
    main()
