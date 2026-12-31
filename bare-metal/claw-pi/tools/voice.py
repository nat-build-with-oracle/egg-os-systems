"""What an answer sounds like. A part of bridge.py, for "voice = jack" and "voice = home" in flow.txt of the Pi:

  GET /speech?phrase=NAME            the answer of this order as WAV: 48000 Hz, 16 bit, one channel. The Pi plays it at its 3.5 mm socket
  GET /speech?phrase=NAME&now        the same while the answer is still being written: each sentence as soon as it is there, without a length, in the chunks of HTTP.
                                     It ends when all is said, or when the model turns to something else: the Pi asks again then. 410: nothing is left
  GET /speech?phrase=NAME&to=home    a loudspeaker of the home says it. Back comes for how many ms the Pi had better not listen

  --voice COMMAND     text on its standard input -> WAV on its standard output, of any rate: tools/vachana.py
                      "NAME=COMMAND": the monitor names it. Several times: if one fails, the next one is asked
                      "edge": Edge Niwat, a service of Microsoft: THE TEXT OF THE ANSWER LEAVES THE HOUSE. If it fails, Vachana
                      "off": nobody speaks, as without --voice
                      "vachana": the voice of tools/vachana.py, on this computer. Both live in the folder of --voices: tools/voices.sh
  --loud DB           louder at the same peak, for a small loudspeaker: 0 to 15, louder() below. 0: as it comes. Not for --home
  --home COMMAND      lets a loudspeaker say the text: tools/claw-say.py, or "my-say {}". {} is the place for the text; without it the text comes on the standard input.
                      It may print a number: so many seconds the speech still goes on, 0 if it is over. Without one we guess from the length, less the time it took

No shell sees the text, and no log. But ssh hands its words to a shell over there: so "{}" and ssh do not go together, and we refuse them. Of each
voice one always waits with its model loaded, as the first text would have to wait for that otherwise. What looks like a key or a path is never said."""
import array, asyncio, atexit, io, os, pathlib, re, shlex, shutil, signal, subprocess, sys, time, wave
from server import Refused, log

RATE, SECONDS = 48000, 60                                      # what the Pi gets, and at most so long
PATIENCE, EARLIER = 25, 10                                     # s for a command; for one that has another behind it
SPARED = set()                                                 # our processes that bridge.end() must not end with those of the agent
FIRST, NEXT, MOST = 24, 60, 240                                # letters: the first piece of an answer that still grows has at least so many; each one after it; and at most
SILENT, WAITS = 8, 20                                          # s: nobody writes any more, so the Pi may listen again; and nothing has come at all
SOON, LATER = 3, 7                                             # s for a voice that has another behind it: for the first piece somebody waits, the others are made while one plays


def words(answer):
    """What one says of an answer. The monitor shows the rest"""
    out = []
    answer = re.sub(r"(?<![\w/:])(?:~|\.{1,2}|[A-Za-z]:|[\w.@-]+)?[/\\](?!(?:h|s|min)\b)(?=[\w.@~-]*[A-Za-z_])[\w.@~/\\-]+", " ไฟล์ ", re.sub(r"https?://\S+", " ลิงก์ ", answer))
    for line in answer.split("⏎"):
        line = re.sub(r"^\s*(?:[-•]+\s+)+|[*_`#|<>~]+|…", " ", line)
        line = " ".join(line.split())
        if line := ("ลบ " if re.match(r"-\d", line) else "") + line.lstrip("- "):      # nothing that a command could take for an option
            out.append(line)
    return "\n".join(out)


def ripe(text, first, hide=lambda piece: piece):
    """So many letters of a text that still grows are a piece of their own. 0: not yet. It ends with a line, or at a space between two Thai words, which stands
    there for a comma or a full stop; rather before a word that begins a new thought, as a space may also stand between the two names of somebody. So nothing is
    ever cut that belongs together: a key and its name, an address, a number and its unit. "hide" has the last word: where it would take away what comes
    next, only because of what stands before it, there is no end"""
    least, ends = FIRST if first else NEXT, []
    for m in re.finditer(r"(?<![:=])⏎(?=.)|(?<=[\u0e01-\u0e4e]) (?=[\u0e01-\u0e2e\u0e40-\u0e44])|(?<=[a-z][.!?]) (?=[A-Z])", text):
        good = m[0] == "⏎" or not re.match("[\u0e01-\u0e4e]", text[m.end():]) or re.match("แต่|และ|เพราะ|โดย|ซึ่ง|จึง|ดังนั้น|ส่วน|เช่น|ถ้า|หาก|เมื่อ|จน|หรือ|เพื่อ|ทำให้|นอกจาก|เนื่องจาก|รวม|แล้ว|อีก", text[m.end():])
        if m.start() >= (least if good else 2 * least) and (m.end() <= MOST or not ends) and hide(text[:m.end()] + "next").endswith("next"):
            ends.append((bool(good), m.end()))
    return 0 if not ends else ends[0][1] if first else max(ends)[1]


def solid(text):
    """Without spaces, line breaks and the signs of Markdown: those go away in a text that grows, as soon as a line is complete"""
    return re.sub(r"[\s⏎*`#…]+", "", text)


def behind(text, said):
    """What comes after this much of it, which is "solid". None: it begins in another way"""
    n = 0
    for i, c in enumerate(text):
        if n == len(said):
            return text[i:]
        if solid(c):
            if c != said[n]:
                return None
            n += 1
    return "" if n == len(said) else None


def known(what, folder):
    """-> [(name, words of the command, does the text leave the house)]"""
    name, command = what
    if name == "off" and command == [name]:
        return []
    if name not in ("edge", "vachana") or command != [name]:
        return [(name, command, False)]                        # a command of somebody's own: he knows
    python, tools = folder / "env/bin/python", pathlib.Path(__file__).resolve().parent
    if not python.exists():
        raise SystemExit(f"there are no voices in {folder}: tools/voices.sh gets them, or say --voices FOLDER")
    local = ("Vachana (ในบ้าน)", [str(python), "-I", str(tools / "vachana.py"), str(folder / "model")], False)
    return [("Edge Niwat (ผ่าน Microsoft)", [str(python), "-I", str(tools / "edge.py")], True), local] if name == "edge" else [local]


def parsed(what):
    """[NAME=]COMMAND -> its name, and its words"""
    name, command = m.groups() if (m := re.fullmatch(r"([^=/\"']{1,40})=(.+)", what, re.S)) else ("", what)
    if not (command := shlex.split(command)):
        raise ValueError
    return "".join(c for c in name if c.isprintable()).strip() or pathlib.Path(command[0]).name[:40], command


def guess(text):
    return 1.5 + sum(3 if c.isdigit() else 1 for c in text) / 10                   # Thai, 10 letters a second: rather too long than too short


def to_pi(data):
    """Any WAV with 16 bits -> as the Pi wants it"""
    try:
        with wave.open(io.BytesIO(data)) as w:
            channels, width, rate = w.getparams()[:3]
            raw = w.readframes(SECONDS * rate)
        if width != 2 or not 1 <= channels <= 8 or not 4000 <= rate <= 192000:
            raise ValueError
    except (wave.Error, EOFError, ValueError):
        raise Refused("502 Bad Gateway", "the voice command has written no WAV with 16 bits") from None
    a = array.array("h", raw[:len(raw) // (2 * channels) * 2 * channels])
    if sys.byteorder == "big":
        a.byteswap()
    if channels > 1:
        a = array.array("h", (sum(a[i:i + channels]) // channels for i in range(0, len(a), channels)))
    if rate != RATE and len(a) > 1:                            # straight lines between them. A command that knows better gives 48000 Hz itself
        a.append(a[-1])
        a = array.array("h", (a[p // RATE] + (a[p // RATE + 1] - a[p // RATE]) * (p % RATE) // RATE for p in range(0, (len(a) - 1) * RATE, rate)))
    if not a:
        raise Refused("502 Bad Gateway", "the voice command has said nothing")
    if sys.byteorder == "big":
        a.byteswap()
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setparams((1, 2, RATE, len(a), "NONE", ""))
        w.writeframes(a.tobytes())
    return out.getvalue()


def louder(data, db):
    """What a small loudspeaker cannot say goes, and the rest gets db more, up to a limiter. The same for each sentence, so the level does not jump between them"""
    if not db:
        return data
    try:
        raw = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "s16le", "-ar", str(RATE), "-ac", "1", "-i", "-", "-af",
                              f"highpass=f=180,volume={db}dB,alimiter=limit=0.95:attack=1:release=20:level=0:latency=1", "-f", "s16le", "-"],
                             input=data[44:], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=5, check=True).stdout
        if len(raw) != len(data) - 44:
            raise ValueError
    except (OSError, ValueError, subprocess.SubprocessError):
        log("voice: ffmpeg has not made it louder, so it stays as it was")
        return data
    return data[:44] + raw


def kill(p):
    try:
        os.killpg(p.pid, signal.SIGKILL)
    except (ProcessLookupError, PermissionError):
        pass


class Voice:
    def __init__(self, voices, home, folder, loud=0):
        for c in (*(c for _, c, _ in voices), home):
            if c and "{}" in c and pathlib.Path(c[0]).name in ("ssh", "mosh", "sh", "bash", "zsh", "su"):
                raise SystemExit(f"{c[0]} would hand the text to a shell. Without {{}} the text comes on the standard input")
        if loud and not shutil.which("ffmpeg"):
            raise SystemExit("--loud needs ffmpeg")
        self.voices, self.home, self.folder, self.spares, self.loud = voices, home, folder, {}, loud
        atexit.register(lambda: [kill(p) for p in SPARED])

    def begin(self, command, text=""):
        # Not with asyncio: between its fork and the moment we know the number somebody could come and end it
        try:
            p = subprocess.Popen([text if w == "{}" else w for w in command], cwd=self.folder, start_new_session=True, stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        except OSError as e:
            log(f"voice: the command does not start: {e.strerror}")
            raise Refused("502 Bad Gateway", "the command does not start") from None
        SPARED.add(p)
        return p

    def ready(self):
        """The next text will not have to wait for the model"""
        for i, (_, command, _) in enumerate(self.voices):
            if "{}" not in command and (not (p := self.spares.get(i)) or p.poll() is not None):
                self.over(self.spares.pop(i, None))
                try:
                    self.spares[i] = self.begin(command)
                except Refused:
                    pass

    @staticmethod
    def over(p):
        if p:
            kill(p)
            p.wait()
            p.stdout.close()
            SPARED.discard(p)

    async def run(self, command, text, most, patience, i=None):
        p = self.spares.pop(i, None)
        if p and p.poll() is not None:
            p = self.over(p)
        p = p or self.begin(command, text)

        def talk():
            try:
                if "{}" not in command:
                    p.stdin.write(text.encode() + b"\n")
                p.stdin.close()
            except OSError:                                    # it does not want to read. That is its own business
                pass
            got = p.stdout.read(most)
            return got, p.wait() if len(got) < most else -1
        work = asyncio.ensure_future(asyncio.to_thread(talk))
        try:
            async with asyncio.timeout(patience):
                got, code = await asyncio.shield(work)
        except TimeoutError:
            raise Refused("504 Gateway Timeout", "the command takes too long") from None
        finally:
            kill(p)
            await asyncio.wait({work}, timeout=5)
            self.over(p)
        if code:
            log("voice: the command has failed" if code > 0 else "voice: the command does not end")
            raise Refused("502 Bad Gateway", "the command has failed")
        return got

    async def wav(self, answer, stays=False, begin_with=0):    # stays: it must not leave the house. begin_with: the voices before this one have failed already
        """-> the name of the voice, and what it says"""
        return (await self.which(answer, stays, begin_with))[1:]

    async def which(self, answer, stays, begin_with, patience=EARLIER):
        voices = [(i, *v) for i, v in enumerate(self.voices) if not (stays and v[2]) and i >= begin_with]
        if not voices:
            raise Refused("501 Not Implemented", "this bridge has no --voice")
        begin = asyncio.get_running_loop().time()
        if not (text := words(answer)):
            raise Refused("404 Not Found", "nothing of it can be said")
        try:
            for i, name, command, _ in voices:
                last = i == voices[-1][0]
                try:
                    sound = await asyncio.to_thread(to_pi, await self.run(command, text, SECONDS * 192000 * 2 + 65536, PATIENCE if last else patience, i))
                    sound = await asyncio.to_thread(louder, sound, self.loud)
                    break
                except Refused as e:
                    if last:
                        raise
                    log(f"voice: {name}: {e.why}. The next one")
        finally:
            self.ready()
        log(f"voice: {name}, {(len(sound) - 44) / 2 / RATE:.1f} s of speech after {(asyncio.get_running_loop().time() - begin) * 1000:.0f} ms")
        return i, name, sound

    async def at_home(self, answer):
        """-> ms"""
        if not self.home:
            raise Refused("501 Not Implemented", "this bridge has no --home")
        if not (text := words(answer)):
            raise Refused("404 Not Found", "nothing of it can be said")
        begin = asyncio.get_running_loop().time()
        said = (await self.run(self.home, text, 65536, SECONDS + PATIENCE)).decode("utf-8", "replace").split()
        known = said and re.fullmatch(r"\d{1,4}(\.\d+)?", said[-1])
        seconds = min(float(said[-1]) if known else max(0, guess(text) - (asyncio.get_running_loop().time() - begin)), SECONDS + PATIENCE)
        log(f"voice: a loudspeaker of the home has it, {seconds:.1f} s" + ("" if known else ", as we guess"))
        return b"%d" % (seconds * 1000)


class Broken(Exception):
    """The order has failed, or nobody could make a sound of the rest"""


class Telling:
    """One answer that is said while it is still being written. It knows what was said already, however often the Pi asks"""
    def __init__(self, voice, turn, hide):
        self.voice, self.turn, self.hide = voice, turn, hide   # hide: takes out what nobody may hear
        self.said, self.of, self.with_, self.over, self.busy = "", None, 0, False, False

    def piece(self):
        """-> the next one that is ready, or "". It counts as said from now on"""
        t, done = self.turn, self.turn.state == "done"
        of, text = t.writes[0], t.answer if done else t.writes[1]
        if not of and not done:                                # it looks something up. What comes after that says whether it is another answer
            return ""
        if of != self.of and not (done and self.said and behind(text, self.said) is not None):     # another request: what it said before it looked is over
            self.of, self.said = of, ""
        rest = behind(text, self.said)
        if rest is None:                                       # its end was written in another way than what we have heard of it: nobody wants to hear all of it twice
            self.over = done
            return ""
        n = ripe(rest, not self.said, self.hide) or (len(rest) if done else 0)
        self.said += solid(rest[:n])
        self.over = done and n == len(rest)
        return rest[:n]

    async def sounds(self, to):
        """Puts the name of a voice and its sound into the queue "to", again and again, and at last None; or the reason why there is no more"""
        said, quiet, id_ = False, time.monotonic(), self.turn.writes[0]
        try:
            while not self.over:
                t = self.turn
                if t.state in ("failed", "stopped", "nothing"):
                    raise Broken("the order has failed")
                if said and t.writes[0] != id_ and t.state != "done":
                    break                                      # it does something else now. That may take long, and the Pi wants to listen meanwhile
                id_ = t.writes[0]
                if piece := self.hide(self.piece()):
                    if words(piece):
                        self.with_, name, sound = await self.voice.which(piece, t.stays, self.with_, LATER if said else SOON)
                        await to.put((name, sound[44:]))
                        said = True
                    quiet = time.monotonic()
                    continue
                if time.monotonic() - quiet > (SILENT if said else WAITS):
                    break
                await asyncio.sleep(.05)
            await to.put(None)
        except (Broken, Refused) as e:
            self.over = True
            await to.put(e)

    async def tell(self, reader, writer):
        """-> None: the Pi has got it. Else Refused, and then nothing was sent yet"""
        if self.over or self.busy:
            raise Refused("410 Gone", "all of it has been said")
        self.busy, queue = True, asyncio.Queue(2)              # one piece is made while the one before plays
        makes, gone = asyncio.ensure_future(self.sounds(queue)), asyncio.ensure_future(reader.read(1))
        chunk = lambda data, more=b"": b"%x%s\r\n" % (len(data), more) + data + b"\r\n"
        try:
            begun, speaks = False, None
            while True:
                gets = asyncio.ensure_future(queue.get())
                await asyncio.wait({gets, gone}, return_when=asyncio.FIRST_COMPLETED)
                if not gets.done():                            # somebody has pressed the button, or the Pi is gone: nothing of the rest is made
                    gets.cancel()
                    self.over = True
                    return
                got = gets.result()
                if not begun:
                    if got is None:
                        raise Refused("410 Gone", "nothing is left" if self.said else "nothing of it can be said yet")
                    if isinstance(got, Exception):
                        raise got if isinstance(got, Refused) else Refused("404 Not Found", "there is no such answer")
                    begun = True
                    form = io.BytesIO()
                    with wave.open(form, "wb") as w:
                        w.setparams((1, 2, RATE, 0, "NONE", ""))
                        w.writeframes(b"")
                    head = form.getvalue()                     # nobody knows how long it gets: the largest number there is
                    writer.write(f"HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nX-Voice: {got[0]}\r\nTransfer-Encoding: chunked\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n".encode()
                                 + chunk(head[:4] + b"\xff" * 4 + head[8:40] + b"\xff" * 4))
                if not isinstance(got, tuple):                 # the end. If it is not the end of the answer, the last chunk says so
                    writer.write(b"0" + (b"" if got is None else b";broken") + b"\r\n\r\n")
                    break
                for i in range(0, len(got[1]), 1 << 15):
                    writer.write(chunk(got[1][i:i + (1 << 15)], b"" if speaks in (None, got[0]) else b";voice=" + got[0].encode()))      # another one has taken over
                    speaks = got[0]
                    if not await self.taken(writer, gone):
                        return
            writer.write_eof()
            await asyncio.wait({gone}, timeout=3 * SECONDS)    # it has got all of it when it hangs up
        except OSError:                                        # it is gone
            self.over = True
        finally:
            self.busy = False
            for job in (makes, gone):
                job.cancel()
            await asyncio.wait({makes, gone})
            gone.cancelled() or gone.exception()               # a Pi that was switched off: that is no news for the log

    async def taken(self, writer, gone):
        """It takes the sound as fast as it plays. -> False: it does not want any more"""
        drains = asyncio.ensure_future(writer.drain())
        await asyncio.wait({drains, gone}, timeout=3 * SECONDS, return_when=asyncio.FIRST_COMPLETED)
        if drains.done() and not drains.exception():
            return True
        drains.cancel()
        self.over = True
        return False
