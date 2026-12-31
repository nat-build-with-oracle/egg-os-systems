#!/usr/bin/env python3
"""tools/bridge.py on this computer: false ears, real commands, no Pi and no model. Each test is a bridge of its own."""
import array, asyncio, datetime, http.client, io, json, math, pathlib, re, shlex, shutil, socket, struct, subprocess, sys, tempfile, time, unittest, unittest.mock, wave
sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(LAB / "tools"))
sys.path.insert(0, str(LAB.parent / "flow-os-pi/tools/speech"))
import sound

HEARD = "สวัสดีครับ วันนี้วันอะไร"
FALSE_EARS = """
import asyncio, json, sys
async def one(r, w):
    head = await r.readuntil(b"\\r\\n\\r\\n")
    n = next(int(l.split(b":")[1]) for l in head.split(b"\\r\\n") if l.lower().startswith(b"content-length"))
    await r.readexactly(n)
    await asyncio.sleep(float(sys.argv[3]))
    body = json.dumps({"text": sys.argv[2]}).encode()
    w.write(b"HTTP/1.1 200 OK\\r\\nContent-Length: %d\\r\\n\\r\\n" % len(body) + body); await w.drain(); w.close()
async def main():
    s = await asyncio.start_unix_server(one, sys.argv[1])
    await s.serve_forever()
asyncio.run(main())
"""


class Bridge:
    def __init__(self, command, heard=HEARD, slow=0, patience=5, only="127.0.0.1", ears=True, limit=5, more=()):
        self.dir = tempfile.TemporaryDirectory(prefix="claw-test-")
        d = pathlib.Path(self.dir.name)
        self.folder, self.log, self.all = d / "work", d / "log", []
        if ears:
            self.all.append(subprocess.Popen([sys.executable, "-c", FALSE_EARS, d / "ears", heard, str(slow)]))
        with open(self.log, "w") as log:
            self.all.append(subprocess.Popen([sys.executable, "-u", LAB / "tools/bridge.py", "--ears", f"ears=unix:{d / 'ears'}", "--command", command, "--only", only,
                                              "--folder", self.folder, "--listen", "127.0.0.1:0", "--patience", str(patience), "--limit", str(limit), *more], stdout=log, stderr=log))
        try: self.port = self.ready(d / "ears" if ears else None)
        except BaseException: self.__exit__(); raise         # nobody else would end them

    def ready(self, ears):
        end = time.time() + 10
        while "Ready" not in self.log.read_text() or (ears and not ears.exists()):
            if time.time() > end or self.all[-1].poll() is not None:
                raise AssertionError(self.log.read_text())
            time.sleep(.02)
        return int(re.search(r"Ready\..* http://127\.0\.0\.1:(\d+)/", self.log.read_text())[1])       # port 0: the system has chosen one

    path = None                                                # another one than that of a phrase
    def look(self, name):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20); c.request("GET", f"/turn?phrase={name}")
        self.all_of_it = json.loads(c.getresponse().read())["text"].split("|"); assert len(self.all_of_it) == 6
        return self.all_of_it[:3]

    def trace(self, name):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20); c.request("GET", f"/trace?phrase={name}"); t = json.loads(c.getresponse().read())["text"].split("|")
        assert len(t) == 11; return dict(zip("at engine heard way ran_at ran exit bytes letters error calls".split(), t))

    def about(self, headers={}):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20); c.request("GET", "/about", headers=headers); r = c.getresponse()
        return r.status, json.loads(r.read()).get("text")

    def until(self, name, *states, seconds=8):
        end = time.time() + seconds
        while (t := self.look(name))[0] not in states and time.time() < end: time.sleep(.05)
        return t

    def say(self, seconds=1, wait=True, name=None, stop=None, so_far=None):
        edge = "x" * 20
        body = f'--{edge}\r\nContent-Disposition: form-data; name="model"\r\n\r\nclaw\r\n--{edge}\r\nContent-Disposition: form-data; name="file"\r\n\r\n'.encode()
        body += sound.wav(b"\1\0" * int(16000 * seconds)) + f"\r\n--{edge}--\r\n".encode()
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        c.request("POST", self.path or "/v1/audio/transcriptions" + (f"?phrase={name}" if name else f"?stop={stop}" if stop else f"?so-far={so_far}" if so_far else ""), body, {"Content-Type": f"multipart/form-data; boundary={edge}"})
        if not wait:
            return c
        r = c.getresponse()
        return r.status, json.loads(r.read())

    def __enter__(self): return self

    def __exit__(self, *_):
        for p in self.all: p.terminate(), p.wait()
        self.dir.cleanup()


def pieces(b, of, *numbers, seconds=20):
    out = []
    for k in numbers:
        with_ = b.path; b.path = f"/v1/audio/pieces?of={of}&number={k}"; out.append(b.say(seconds)); b.path = with_
    return out


def running(what): return subprocess.run(["pgrep", "-f", what], capture_output=True, text=True).stdout.split()


def python(code): return shlex.join([sys.executable, "-c", code])


def false_voices(d):
    """A folder as tools/voices.sh makes it, but its voices only write down what they get -> where. FOLDER/edge.bad: this one fails"""
    python_, log = pathlib.Path(d, "env/bin/python"), pathlib.Path(d, "asked"); python_.parent.mkdir(parents=True)
    wav = "import os, sys, wave; t = sys.stdin.read(); t or sys.exit(); open(%r, 'a').write(sys.argv[1] + ':' + t); os.path.exists(%r + sys.argv[1] + '.bad') and sys.exit(1); " \
          "w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(960))" % (str(log), f"{d}/")
    python_.write_text(f"#!/bin/sh\nexec {sys.executable} -c {shlex.quote(wav)} $(basename $2 .py)\n"); python_.chmod(0o755)
    return log


class Test(unittest.TestCase):
    def test_question_and_answer(self):
        with Bridge(f"{sys.executable} {LAB}/tools/stand-in.py") as b:
            status, said = b.say()
            self.assertEqual((status, said["text"]), (200, f"{HEARD} → ได้ยินแล้ว {len(HEARD)} ตัวอักษร นี่คือคำตอบทดสอบ"))
            self.assertNotIn("ได้ยิน", b.log.read_text())       # neither question nor answer
            self.assertNotIn(HEARD[:6], b.log.read_text())

    def test_question_as_a_word_never_a_shell(self):
        with Bridge(shlex.join([sys.executable, "-c", "import sys; print(sys.argv[1:])", "{}"]), heard="$(touch bad); `id` '; ls") as b:
            self.assertIn("$(touch bad); `id`", b.say()[1]["text"])
            self.assertEqual([f.name for f in b.folder.iterdir()], [".claw"])

    def test_runs_in_its_folder(self):
        with Bridge(python("import os; print(os.getcwd())")) as b:
            self.assertTrue(b.say()[1]["text"].endswith(str(b.folder)))

    def test_colours_and_length(self):
        with Bridge(python(r"print('\x1b[1;31mred\x1b[0m\x07 \x1b]0;title\x07' + 'ก' * 5000)")) as b:
            text = b.say()[1]["text"]
            self.assertIn("→ red กกก", text); self.assertTrue(text.endswith("…")); self.assertLessEqual(len(text), 480)

    def test_never_more_than_the_pi_keeps(self):
        for one in ("😀", "กี้", "น้ำแข็ง ", "a"):
            with self.subTest(one), Bridge(python(f"print({one!r} * 3000)")) as b:
                text = b.say()[1]["text"]
                self.assertTrue(text.endswith("…")); self.assertLessEqual(len(text), 480); self.assertLess(len(text.encode()), 1600); self.assertGreater(len(text), 250)
                if one == "กี้": self.assertTrue(text.endswith("กี้…"))
                if one == "น้ำแข็ง ": self.assertTrue(text.endswith("น้ำแข็ง…"))

    def test_too_slow_ends_with_its_children(self):
        with Bridge("sh -c 'sleep 4321 & sleep 4321'", patience=1) as b:
            begin = time.time(); status, said = b.say()
            self.assertEqual((status, said["text"]), (200, f"{HEARD} → (ไม่มีคำตอบใน 1 วินาที)")); self.assertLess(time.time() - begin, 3)
            self.assertEqual(subprocess.run(["pgrep", "-f", "^sleep 4321"], capture_output=True).stdout, b"")

    def test_pi_hangs_up(self):
        with Bridge("sleep 4322") as b:
            c = b.say(wait=False); time.sleep(1)
            self.assertNotEqual(subprocess.run(["pgrep", "-f", "^sleep 4322"], capture_output=True).stdout, b"")
            c.close(); time.sleep(1)
            self.assertEqual(subprocess.run(["pgrep", "-f", "^sleep 4322"], capture_output=True).stdout, b"")

    def test_failures_say_so(self):
        for command, why in (("false", "ล้มเหลว (รหัส 1)"), ("true", "ไม่ได้ตอบอะไร"), ("/no/such/thing", "เริ่มคำสั่งไม่ได้")):
            with self.subTest(command), Bridge(command) as b: self.assertIn(why, b.say()[1]["text"])

    def test_one_at_a_time(self):
        with Bridge("sleep 2") as b:
            c = b.say(wait=False); time.sleep(.7)
            self.assertEqual(b.say()[0], 503); c.close()

    def test_a_door_is_no_order(self):
        with Bridge(python("open('ran', 'w'); print(1)"), heard="") as b:
            self.assertEqual(b.say()[1]["text"], ""); self.assertFalse((b.folder / "ran").exists())

    def test_ears_gone_or_slow(self):
        with Bridge("true", ears=False) as b: self.assertEqual(b.say()[0], 502)
        with Bridge("true", slow=5, patience=1) as b: self.assertEqual(b.say()[0], 504)

    def test_alone(self):
        with Bridge(python("import time; time.sleep(1.5); print('a|b')")) as b:
            begin = time.time(); self.assertEqual(b.say(name="order-01")[1]["text"], "taken"); self.assertLess(time.time() - begin, 1)
            self.assertEqual(b.until("order-01", "works"), ["works", HEARD, ""])
            self.assertEqual(b.say(name="order-02")[0], 503); self.assertEqual(b.look("order-02")[0], "unknown")
            self.assertEqual(b.until("order-01", "done"), ["done", HEARD, "a¦b"])
            self.assertNotIn(HEARD[:6], b.log.read_text())

    def test_a_name_runs_once(self):
        with Bridge(python("open('ran', 'a').write('x'); import time; time.sleep(.5); print(1)")) as b:
            for _ in range(3): self.assertEqual(b.say(name="order-01")[1]["text"], "taken")
            b.until("order-01", "done"); self.assertEqual(b.say(name="order-01")[1]["text"], "taken"); time.sleep(1)
            self.assertEqual((b.folder / "ran").read_text(), "x")

    def test_alone_goes_on_when_the_pi_hangs_up(self):
        with Bridge(python("import time; time.sleep(1); print('there')")) as b:
            b.say(name="order-01", wait=False).close()         # all of it was sent
            time.sleep(.3); self.assertEqual(b.until("order-01", "done")[2], "there")

    def test_alone_never_ends(self):
        with Bridge("sleep 4323", limit=1) as b:
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "failed"), ["failed", HEARD, "ไม่มีคำตอบใน 1 วินาที"])
            self.assertEqual(subprocess.run(["pgrep", "-f", "^sleep 4323"], capture_output=True).stdout, b"")
            self.assertEqual(b.say(name="order-02")[0], 200)

    def test_alone_without_words(self):
        with Bridge("true", heard="") as b: b.say(name="order-01"); self.assertEqual(b.until("order-01", "nothing"), ["nothing", "", "ไม่ได้ยินคำพูด"])

    def test_a_long_sound_with_hardly_a_word(self):
        for heard, seconds, says in (("", 3, "ฟังไม่ออก ลองพูดใกล้ขึ้น"), ("ครับ", 3, "ฟังไม่ออก ลองพูดใกล้ขึ้น"), ("ครับ", 1, "สั้นเกินไป ไม่ได้ส่งต่อ"), ("", 1, "ไม่ได้ยินคำพูด")):
            with self.subTest((heard, seconds)), Bridge("true", heard=heard) as b: b.say(seconds, name="order-01"); self.assertEqual(b.until("order-01", "nothing"), ["nothing", heard, says])

    def test_the_command_ends_with_the_bridge(self):
        with Bridge("sleep 4324", limit=60) as b:
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "works")[0], "works"); time.sleep(.3)
            left = lambda: subprocess.run(["pgrep", "-f", "^sleep 4324"], capture_output=True).stdout
            self.assertNotEqual(left(), b""); b.all[-1].terminate(); b.all[-1].wait(10); self.assertEqual(left(), b"")

    def test_stray_words(self):
        for heard, state in (("ครับ", "nothing"), ("Yeah.", "nothing"), ("...", "nothing"), ("เปิดไฟล์ล่าสุด", "done"), ("list files", "done")):
            with self.subTest(heard), Bridge("echo 1", heard=heard) as b: b.say(name="order-01"); self.assertEqual(b.until("order-01", "nothing", "done")[0], state)

    def test_short_orders(self):
        for heard, state in (("พอแล้ว", "done"), ("ทำต่อค่ะ", "done"), ("ต่อไปนะคะ", "done"), ("Continue.", "done"), ("Again, please", "done"), ("อีกครั้ง", "done"),
                             ("หยุ", "nothing"), ("ใช่", "nothing"), ("ค่ะ", "nothing"), ("Okay.", "nothing"), ("Stopped.", "nothing")):
            with self.subTest(heard), Bridge("cat", heard=heard) as b:
                b.say(name="order-01"); self.assertEqual(b.until("order-01", "nothing", "done"), [state, heard, heard] if state == "done" else [state, heard, "สั้นเกินไป ไม่ได้ส่งต่อ"])

    def test_no_short_orders(self):
        with Bridge("cat", heard="ทำต่อ", more=["--short", ""]) as b: b.say(name="order-01"); self.assertEqual(b.until("order-01", "nothing", "done")[0], "nothing")

    def by_length(self, command, **more):
        """Ears that hear "หยุดครับ" in less than two seconds of sound"""
        global FALSE_EARS; before = FALSE_EARS
        FALSE_EARS = before.replace('{"text": sys.argv[2]}', '{"text": sys.argv[2] if n > 64000 else "หยุดครับ"}')
        try: return Bridge(command, **more)
        finally: FALSE_EARS = before

    def test_stop(self):
        """With children: in the group of the command, out of it, and without a parent"""
        lost = "import os, time\nif os.fork(): os._exit(0)\nos.setsid()\nif os.fork(): os._exit(0)\ntime.sleep(4333)"
        code = (f"import subprocess, sys, time\nsubprocess.Popen(['sleep', '4331'])\nsubprocess.Popen(['sleep', '4332'], start_new_session=True)\n"
                + (f"subprocess.run([sys.executable, '-c', {lost!r}])\n" if sys.platform == "linux" else "") + "open('ready', 'w')\ntime.sleep(4334)")
        with self.by_length(python(code), limit=60) as b:
            b.say(3, name="order-01"); end = time.time() + 8
            while not (b.folder / "ready").exists() and time.time() < end: time.sleep(.05)
            time.sleep(.2); self.assertGreaterEqual(len(running(r"^sleep 433[12]$|sleep\(433[34]\)$")), 4 if sys.platform == "linux" else 3)
            self.assertEqual(b.say(3, stop="order-01")[1]["text"], "no"); self.assertEqual(b.look("order-01")[0], "works")
            self.assertEqual(b.say(1, stop="order-00")[1]["text"], "stopped"); self.assertEqual(b.look("order-01")[0], "works")     # not that one
            begin = time.time(); self.assertEqual(b.say(1, stop="order-01")[1]["text"], "stopped"); self.assertLess(time.time() - begin, 2)
            self.assertEqual(running(r"^sleep 433[12]$|sleep\(433[34]\)$"), []); self.assertEqual(b.look("order-01"), ["stopped", HEARD, "หยุดแล้ว"])
            self.assertEqual(b.say(1, stop="order-01")[1]["text"], "stopped")                     # again, and nothing happens
            self.assertEqual(b.say(3, name="order-02")[0], 200); self.assertEqual(b.until("order-02", "works")[0], "works")        # and it goes on
            self.assertNotIn("หยุด", b.log.read_text()); self.assertIn("an order, stopped", b.log.read_text())

    def test_stop_while_it_listens(self):
        with self.by_length(python("open('ran', 'w'); print(1)"), slow=.5) as b:
            b.say(3, name="order-01"); self.assertEqual(b.say(1, stop="order-01")[1]["text"], "stopped"); self.assertIn(b.look("order-01")[0], ("stopped", "done"))

    def test_stop_at_any_moment(self):
        for wait in (0, .01, .03, .06, .1, .2):
            with self.subTest(wait), self.by_length("sh -c 'sleep 4336 & setsid sleep 4336 & sleep 4336'" if sys.platform == "linux" else "sh -c 'sleep 4336 & sleep 4336'") as b:
                b.say(3, name="order-01"); time.sleep(wait); self.assertEqual(b.say(1, stop="order-01")[1]["text"], "stopped")
                self.assertEqual(b.look("order-01")[0], "stopped"); self.assertEqual(running("^sleep 4336"), [])

    def test_a_long_talk(self):
        """The pieces come out of order, one of them twice. The command gets all of it, once; the monitor how it begins and ends"""
        with Bridge(python("q = input(); open('asked', 'a').write(q + chr(10)); print(len(q))")) as b:
            for status, said in pieces(b, "talk-0001", 1, 0, 0): self.assertEqual(status, 200)
            self.assertEqual(said["text"], f"{HEARD} {HEARD}"); self.assertFalse((b.folder / "asked").exists())
            for _ in range(2): self.assertEqual(b.say(5, name="order-01&after=talk-0001&pieces=2")[1]["text"], "taken")
            state, question, answer = b.until("order-01", "done"); whole = " ".join([HEARD] * 3)
            self.assertEqual((state, question, answer, (b.folder / "asked").read_text()), ("done", whole, str(len(whole)), whole + "\n"))

    def test_a_long_talk_on_the_monitor(self):
        with Bridge(python("print(len(input()))"), heard="เริ่ม " + "กขคง " * 30 + "จบ") as b:
            *_, (_, said) = pieces(b, "talk-0001", 0, 1); self.assertLess(len(said["text"]), 170); self.assertRegex(said["text"], "^เริ่ม .*….*จบ$")
            b.say(5, name="order-01&after=talk-0001&pieces=2"); state, question, answer = b.until("order-01", "done"); self.assertLess(len(question), 170); self.assertEqual(int(answer), 3 * (6 + 150 + 2) + 2)

    def test_a_piece_is_missing(self):
        with Bridge(python("open('ran', 'w')")) as b:
            pieces(b, "talk-0001", 0, 2)
            self.assertEqual(b.say(5, name="order-01&after=talk-0001&pieces=3")[0], 409); self.assertEqual(b.say(5, name="order-02&after=talk-0009&pieces=1")[0], 409)
            self.assertEqual(b.look("order-01")[0], "unknown"); self.assertFalse((b.folder / "ran").exists()); self.assertEqual(pieces(b, "talk-0001", 19, 20)[1][0], 413)

    def test_nothing_behind_the_last_piece(self):
        with Bridge(python("print(input())")) as b:
            pieces(b, "talk-0001", 0); b.say(.1, name="order-01&after=talk-0001&pieces=1"); self.assertEqual(b.until("order-01", "done"), ["done", HEARD, HEARD])

    def test_longer_than_a_minute(self):
        """It waits for the button. "ไม่ส่ง" and no press: nothing runs"""
        def send(b, name):
            c = http.client.HTTPConnection("127.0.0.1", b.port, timeout=20); c.request("POST", f"/send?phrase={name}"); return json.loads(c.getresponse().read())["text"]
        with Bridge(python("open('ran', 'w'); print(1)")) as b:
            pieces(b, "talk-0001", 0, 1); b.say(19, name="order-01&after=talk-0001&pieces=2"); self.assertEqual(b.until("order-01", "done", "asks")[0], "done"); (b.folder / "ran").unlink()
            pieces(b, "talk-0002", 0, 1, 2); b.say(5, name="order-02&after=talk-0002&pieces=3"); state, question, answer = b.until("order-02", "done", "asks")
            self.assertEqual(state, "asks"); self.assertRegex(answer, r"^พูดยาว 65 s · กดปุ่มเพื่อส่ง · 1\d s$"); time.sleep(.5); self.assertFalse((b.folder / "ran").exists())
            self.assertEqual(send(b, "order-02"), "sent"); self.assertEqual(b.until("order-02", "done")[0], "done"); self.assertTrue((b.folder / "ran").exists()); (b.folder / "ran").unlink(); self.assertEqual(send(b, "order-02"), "late")
            pieces(b, "talk-0003", 0, 1, 2); b.say(5, name="order-03&after=talk-0003&pieces=3"); self.assertEqual(b.until("order-03", "nothing", seconds=20)[::2], ["nothing", "พูดยาว และไม่ได้กดส่ง"]); self.assertFalse((b.folder / "ran").exists())
            self.assertNotRegex(b.log.read_text(), "[ก-๛]")

    def test_words_so_far(self):
        with Bridge("sleep 2") as b:
            b.say(name="order-01"); b.until("order-01", "works")
            for _ in range(3): status, said = b.say(so_far="begin-01"); self.assertEqual((status, said["text"]), (200, HEARD))                    # also while an order runs
            self.assertEqual(b.look("begin-01")[0], "unknown"); self.assertNotIn(HEARD, b.log.read_text())
            self.assertEqual(b.until("order-01", "done", "failed")[0], "failed")                                 # sleep says nothing
        with Bridge("cat", heard="หยุด") as b: self.assertEqual(b.say(so_far="begin-01")[1]["text"], "หยุด")      # it only says what it hears
        with Bridge("cat", ears=False) as b: self.assertGreaterEqual(b.say(so_far="begin-01")[0], 500)

    def test_calls(self):
        with Bridge(f"{LAB}/tools/stand-in.py --trace 3") as b:
            b.say(name="order-01"); thought, grown = set(), []
            while (t := b.look("order-01"))[0] in ("ears", "works", "writes"): grown.append(t[2]) if t[0] == "writes" else thought.add(t[2]); time.sleep(.03)
            self.assertGreater(len(set(grown)), 3); self.assertTrue(all(t[2].startswith(x) for x in grown), grown); self.assertEqual(grown, sorted(grown, key=len))
            self.assertEqual(t[0], "done"); self.assertTrue(any("ฉันควรดู" in x for x in thought), thought); self.assertIn("15 กรัม", t[2])
            self.assertEqual(b.all_of_it[3:], ["stand-in", "6000in/120out", "+Ls (.)⏎+Read (กาแฟ.md)"])
            lines = b.trace("order-01")["calls"].split("⏎"); self.assertEqual([x[0] for x in lines], list("QATRQATRQA")); self.assertIn("POST https://nowhere.example/v1/chat/completions · stand-in · 5.3 KB out", lines[0])
            self.assertIn("HTTP 200 · 2.2 KB in", lines[1]); self.assertIn("1000in/40out · 30 thinking · tool_calls", lines[1]); self.assertIn("15 g", lines[7]); self.assertEqual(b.trace("order-01")["error"], "")
            self.assertNotRegex(b.log.read_text().split("Ready")[1], "[฀-๿]|nowhere")

    def test_what_it_says_before_a_tool_is_no_answer(self):
        script = """import json, sys, time
def tell(**x): print("claw-trace " + json.dumps(x), file=sys.stderr, flush=True)
tell(kind="answer", id=1, text="**Let me** look|"); time.sleep(.6); tell(kind="tool", id="1.1", name="Ls"); time.sleep(.6); tell(kind="answer", id=2, text="Two"); time.sleep(.6); tell(kind="answer", id=2, text=5); print("Two files")"""
        with Bridge(shlex.join([sys.executable, "-c", script])) as b:
            b.say(name="order-01"); seen = []
            while (t := b.look("order-01"))[0] not in ("done", "failed"): seen += [t[0::2]] if t[0] != "ears" and t[0::2] not in seen[-1:] else []; time.sleep(.03)
            self.assertEqual([x for x in seen if x != ["works", ""]], [["writes", "Let me look¦"], ["writes", "Two"]]); self.assertEqual(seen.count(["works", ""]), 2); self.assertEqual(t[2], "Two files")

    def test_calls_that_are_wrong(self):
        script = """import json, sys
def tell(x): print("claw-trace " + x, file=sys.stderr, flush=True)
for x in ("no json", "[1]", "{}", '{"kind":"tool"}', '{"kind":"thinking","text":7}', '{"kind":"request","id":[1],"url":{"a":1},"ms":"x","at":"y","out":null}'): tell(x)
for n in range(60): tell(json.dumps({"kind": "request", "id": n, "url": "https://a.example/?key=abc", "status": 401, "error": "api_key=sk-a1b2c3d4e5f6a7b8c9d0e1f2 " + "ก" * 300}))
sys.stderr.write("claw-trace " + "x" * 700000 + "\\nthe last line"); sys.stderr.flush(); print("good"); sys.exit(3)"""
        with Bridge(shlex.join([sys.executable, "-c", script.replace("\\\\n", "\\n")])) as b:
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "failed")[0], "failed"); t = b.trace("order-01")
            self.assertEqual(t["error"], "the last line"); self.assertNotIn("sk-a1", t["calls"]); self.assertNotIn("key=abc", t["calls"]); self.assertLess(len(t["calls"].encode()), 1600); self.assertIn("***", t["calls"])

    def test_a_plan_that_is_used_up(self):
        why = lambda code, at="2026-12-29 16:44:20": json.dumps({"error": {"code": code, "message": f"Usage limit reached for 5 hour. Your limit will reset at {at}"}})
        script = """import json, sys
for n, (status, error) in enumerate(json.loads(sys.argv[1])): print("claw-trace " + json.dumps({"kind": "request", "id": n, "status": status, "error": error}), file=sys.stderr, flush=True)
sys.exit(1)"""
        over, other = [429, why("1308")], "คำสั่งล้มเหลว (รหัส 1)"
        for calls, says in ([over] * 4, "โควตาของโมเดลหมดชั่วคราว"), ([[429, why("1310")]], "โควตาของโมเดลหมดชั่วคราว"), ([[429, why("1302")]], other), ([[500, why("1308")]], other), ([over, [200, None]], other):
            with self.subTest(calls), Bridge(shlex.join([sys.executable, "-c", script, json.dumps(calls)])) as b:
                b.say(name="order-01"); self.assertTrue(b.until("order-01", "failed")[2].startswith(says))

    def test_when_a_plan_works_again(self):
        import bridge
        now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
        def says(at, hours):
            turn = bridge.Turn(); turn.event({"kind": "request", "id": 1, "status": 429, "error": '{"error":{"code":"1308","message":"Your limit will reset at ' + at + '"}}'})
            with unittest.mock.patch.object(bridge, "RESETS", hours): return turn.used_up()
        for hours in 7, 8:
            for ends in now, now + datetime.timedelta(days=2):
                there, here = ends.astimezone(datetime.timezone(datetime.timedelta(hours=hours))), ends.astimezone()
                day = "" if ends == now else f"วันที่ {here.day}/{here.month} "
                self.assertEqual(says(f"{there:%Y-%m-%d %H:%M:%S}", hours), f"โควตาของโมเดลหมดชั่วคราว ใช้ได้อีกครั้ง {day}{here:%H:%M} น.")
        for at, hours in ("2026-12-29 16:44:20", None), ("2026-13-45 16:44:20", 8), ("soon", 8): self.assertEqual(says(at, hours), "โควตาของโมเดลหมดชั่วคราว")

    def test_nothing_to_stop(self):
        for heard in "หยุด", "หยุด หยุด ครับ", "ยกเลิกนะคะ", "Stop.", "Cancel, please":
            with self.subTest(heard), Bridge(python("open('ran', 'w'); print(1)"), heard=heard) as b:
                b.say(name="order-01"); self.assertEqual(b.until("order-01", "stopped", "done"), ["stopped", heard, "ไม่มีคำสั่งให้หยุด"]); self.assertIn("ไม่มีคำสั่งให้หยุด", b.say()[1]["text"])
                self.assertFalse((b.folder / "ran").exists())

    def test_what_does_not_stop(self):
        for heard in "หยุดเพลงนี้", "อย่าหยุด", "ไม่ต้องหยุด", "Do not stop", "พอแล้ว":
            with self.subTest(heard), Bridge("sleep 4337", heard=heard) as b:
                b.say(name="order-01"); self.assertEqual(b.until("order-01", "works")[0], "works"); self.assertEqual(b.say(stop="order-01")[1]["text"], "no"); self.assertEqual(b.look("order-01")[0], "works")

    def test_an_answer_leaves_nobody(self):
        with Bridge("sh -c 'setsid sleep 4338 >/dev/null 2>&1 & sleep .3; echo there'" if sys.platform == "linux" else "sh -c 'sleep 4338 >/dev/null 2>&1 & echo there'") as b:
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "done")[2], "there"); self.assertEqual(running("^sleep 4338"), [])

    def test_a_bridge_that_does_not_start_leaves_nobody(self):
        there = lambda: subprocess.run(["pgrep", "-f", "never-ready-4325"], capture_output=True).stdout
        with self.assertRaises(AssertionError): Bridge("true", heard="never-ready-4325", more=["--limit", "no number"])
        self.assertEqual(there(), b"")

    def test_line_breaks(self):
        with Bridge(python(r"print('a  b\n\n- c\r\n- d|\n' + 'x\n' * 20)")) as b:
            b.say(name="order-01"); answer = b.until("order-01", "done")[2]
            self.assertTrue(answer.startswith("a b⏎- c⏎- d¦⏎x⏎x")); self.assertEqual(answer.count("⏎"), 11); self.assertEqual(answer.count("x"), 20)
            self.assertNotIn("⏎", b.say()[1]["text"])          # Flow OS as it is does not know the sign

    def test_stream(self):
        with Bridge(f"{sys.executable} {LAB}/tools/stand-in.py --stream 2", more=["--stream"]) as b:
            self.assertEqual(b.about(), (200, "||work")); b.say(name="order-01"); seen = []
            while b.look("order-01")[0] != "done":
                if b.all_of_it[5] not in seen: seen.append(b.all_of_it[5])
                time.sleep(.05)
            state, question, answer, model, tokens, tools = b.all_of_it
            self.assertEqual([t for t in seen if t], [".Ls", "+Ls", "+Ls⏎.Read (กาแฟ.md)", "+Ls⏎+Read (กาแฟ.md)"][:len([t for t in seen if t])]); self.assertGreater(len(seen), 2)
            self.assertEqual((question, model, tools), (HEARD, "stand-in/none", "+Ls⏎+Read (กาแฟ.md)")); self.assertRegex(tokens, r"^\d+in/\d+out$"); self.assertEqual(answer.count("⏎"), 3)
            self.assertEqual(b.about(), (200, "stand-in/none|Ls · Read · Grep|work")); self.assertNotIn("กาแฟ", b.log.read_text())

    def test_stream_with_all_kinds_of_things_in_it(self):
        say = lambda *lines: Bridge(python("print(" + repr("\n".join(l if isinstance(l, str) else json.dumps(l) for l in lines)) + ")"), more=["--stream"])
        tool = {"type": "assistant", "message": {"content": [{"type": "tool_use", "id": "1", "name": "Ls\x1b[31m|x"}]}}
        text = lambda t: {"type": "assistant", "message": {"content": [{"type": "text", "text": t}]}}
        for lines, state, answer, tools in (
            (["no json", "[1]", "null", {"type": "assistant"}, {"type": "assistant", "message": {"content": [{"type": "text"}, 5]}}, text("fine")], "done", "fine", ""),
            ([text("let me look"), tool, {"type": "user", "message": {"content": [{"type": "tool_result", "tool_use_id": "1", "is_error": True}]}}, text("no")], "done", "no", "!Ls¦x"),
            ([tool, {"type": "result", "is_error": True, "result": "secret"}], "failed", "ตัวแทนบอกว่าทำไม่สำเร็จ", ".Ls¦x"),
            ([{"type": "result", "result": "ok", "usage": {"input_tokens": "many"}}], "done", "ok", ""), ([tool] * 9 + [text("x")], "done", "x", "⏎".join([".Ls¦x"] * 6)), ([], "failed", "คำสั่งไม่ได้ตอบอะไร", "")):
            with self.subTest(lines), say(*lines) as b:
                b.say(name="order-01"); self.assertEqual(b.until("order-01", "done", "failed"), [state, HEARD, answer]); self.assertEqual(b.all_of_it[5], tools); self.assertEqual(b.all_of_it[4], "")

    def test_what_it_thinks_stays_here(self):
        for more in [], ["--stream"]:
            with self.subTest(more), Bridge(f"{sys.executable} {LAB}/tools/stand-in.py --thinks .5", more=more) as b:
                b.say(name="order-01"); self.assertEqual(b.until("order-01", "done"), ["done", HEARD, "นี่คือคำตอบทดสอบ มี 2 ไฟล์⏎- กาแฟ.md สูตรกาแฟดริป⏎- notes.md โน้ตประชุม"])
                self.assertEqual(b.all_of_it[3:], ["", "", ""]); self.assertNotIn("THOUGHT", b.say()[1]["text"]); self.assertNotIn("THOUGHT", b.log.read_text())

    def test_dim_letters(self):
        for words, answer in ((r"\x1b[2mno\x1b[22myes", "yes"), (r"\x1b[38;2;9;9;9mred\x1b[0m", "red"), (r"\x1b[38;5;2mgreen\x1b[m", "green"), (r"\x1b[1;2mno\x1b[3mno\x1b[mfine", "fine"),
                              (r"\x1b[2mno\x1b[0;1mbold", "bold"), (r"\x1b[2m' + 'x' * 200000 + r'\x1b[0mlate".replace("r'", "'"), "late")):
            with self.subTest(answer), Bridge(python(f"print('{words}')")) as b: b.say(name="order-01"); self.assertEqual(b.until("order-01", "done", "failed")[2], answer)
        with Bridge(python(r"print('\x1b[2;3mall of it')")) as b: b.say(name="order-01"); self.assertEqual(b.until("order-01", "done", "failed")[:3:2], ["failed", "คำสั่งไม่ได้ตอบอะไร"])

    def test_markdown(self):
        with Bridge(python(r"print('# Head\n* one\n**a** b**c**\n```py\n2**3**4 * 5\n```\n---\n**open')")) as b:
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "done")[2], "Head⏎- one⏎a b**c**⏎2**3**4 * 5⏎**open")

    def test_about(self):
        with Bridge("true", more=["--model", "zai/glm-5.4", "--tools", "Ls Read"]) as b:
            self.assertEqual(b.about(), (200, "zai/glm-5.4|Ls · Read|work")); self.assertEqual(b.about({"Origin": "http://a.page"})[1], None)

    def test_trace(self):
        with Bridge(python("import sys; sys.stdin.read(); print('one'); print('XYZZY', file=sys.stderr)"), slow=.2, more=["--engine", "false ears", "--way", "a → b"]) as b:
            b.say(name="trace-001"); b.until("trace-001", "done"); t = b.trace("trace-001")
            self.assertRegex(t["at"] + t["ran_at"], r"^(\d\d:\d\d:\d\d){2}$"); self.assertGreaterEqual(int(t["heard"]), 200); self.assertLess(int(t["ran"]), 5000)
            self.assertEqual((t["engine"], t["way"], t["exit"], t["bytes"], t["letters"], t["error"]), ("false ears", "a → b", "exit 0", "4", "3", ""))
            self.assertEqual(set(b.trace("nobody-000").values()), {""}); self.assertNotIn("XYZZY", b.log.read_text())

    def test_trace_of_what_fails(self):
        key = "sk-" + "a1b2c3d4" * 4
        with Bridge(python(f"import sys; print('first', file=sys.stderr); print('api_key={key} refused', file=sys.stderr); sys.exit(3)")) as b:
            b.say(name="trace-002"); b.until("trace-002", "failed"); t = b.trace("trace-002")
            self.assertEqual((t["exit"], t["error"]), ("exit 3", "api_key=*** refused")); self.assertNotIn("refused", b.log.read_text())
        with Bridge(python("import sys, time; print('slow', file=sys.stderr, flush=True); time.sleep(60)"), limit=1) as b:
            b.say(name="trace-003"); time.sleep(.6); t = b.trace("trace-003"); self.assertEqual(t["exit"], ""); self.assertGreater(int(t["ran"]), 0)
            b.until("trace-003", "failed"); t = b.trace("trace-003"); self.assertEqual((t["exit"], t["error"]), ("time over", "slow"))
        with Bridge("/no/such/command") as b:
            b.say(name="trace-004"); b.until("trace-004", "failed"); self.assertEqual(b.trace("trace-004")["exit"], "does not start")

    def test_much_error_output_holds_up_nobody(self):
        with Bridge(python("import sys; sys.stderr.write('x ' * 2000000 + '\\nlast\\n'); print('fine'); sys.exit(1)")) as b:
            b.say(name="trace-005"); self.assertEqual(b.until("trace-005", "failed", "done")[0], "failed"); self.assertEqual(b.trace("trace-005")["error"], "last")

    def test_keys_are_masked(self):
        import importlib.util, os
        spec = importlib.util.spec_from_file_location("bridge", LAB / "tools/bridge.py"); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        os.environ["SOME_API_KEY"] = "short-one"
        for given, wanted in (("401 for Authorization: Bearer abc.def", "401 for Authorization: Bearer ***"), ("bearer abc", "bearer ***"), ('{"apiKey": "abc"}', '{"apiKey": ***}'), ("https://me:pw@host/x?key=1&b=2 no", "https://***@host/x?*** no"),
                              ("is short-one good", "is *** good"), ("GLM_API_KEY=x", "GLM_API_KEY=***"), ("0123456789abcdef0123456789abcdef.AbCdEf", "***"), ("no route to host, error 1113", "no route to host, error 1113"), ("token is abc", "token is ***")):
            got = m.masked(given); self.assertEqual(got.replace("***\"", "***"), wanted)

    def speech(self, b, name, more="", take=True):
        c = http.client.HTTPConnection("127.0.0.1", b.port, timeout=20); c.request("GET", f"/speech?phrase={name}{more}"); r = c.getresponse()
        return (r.status, r.read()) if take else (c, r)

    def test_speech(self):
        said = python("import sys, wave, array; n = len(sys.stdin.read().strip()); w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((2, 2, 24000, 0, 'NONE', '')); "
                      "w.writeframes(array.array('h', [3000, 1000] * 240 * n).tobytes())")
        with Bridge(python("print('- **abc** https://x.y/z')"), more=("--voice", said)) as b:
            self.assertEqual(self.speech(b, "order-01")[0], 404)
            b.say(name="order-01"); b.until("order-01", "done")
            for again in range(2):                             # the second one from memory
                status, got = self.speech(b, "order-01"); self.assertEqual(status, 200)
                with wave.open(io.BytesIO(got)) as w: self.assertEqual(w.getparams()[:4], (1, 2, 48000, len("abc ลิงก์") * 480)); self.assertEqual(w.readframes(480), (2000).to_bytes(2, "little") * 480)
            self.assertEqual(len(got) - 44, w.getnframes() * 2)
            self.assertEqual(b.log.read_text().count("s of speech"), 1); self.assertNotIn("abc", b.log.read_text()); self.assertNotIn("xception", b.log.read_text())
            self.assertEqual(self.speech(b, "order-01", "&to=home")[0], 501)
            c = http.client.HTTPConnection("127.0.0.1", b.port); c.request("GET", "/speech?phrase=order-01", headers={"Origin": "http://x"}); self.assertNotEqual(c.getresponse().status, 200)

    def test_the_waiting_voice_lives_on(self):                 # bridge.end() ends all that comes from the agent, and nothing else
        voice = python("import sys, wave; mark = 'spare 9371'; sys.stdin.read(); w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(960))")
        with Bridge("sh -c 'sleep 9372 > /dev/null & echo fine'", more=("--voice", voice)) as b:
            def spares(): return [p for p in running("spare 9371") if p != str(b.all[-1].pid)]
            time.sleep(1); one = spares(); self.assertEqual(len(one), 1)
            b.say(name="order-01"); self.assertEqual(b.until("order-01", "done", "failed")[:3:2], ["done", "fine"])
            self.assertEqual(running("^sleep 9372"), []); self.assertEqual(spares(), one)
            self.assertEqual(self.speech(b, "order-01")[0], 200); time.sleep(1); self.assertEqual(len(spares()), 1); self.assertNotEqual(spares(), one)
        time.sleep(.3); self.assertEqual(running("spare 9371"), [])

    def test_the_pi_takes_it_as_fast_as_it_speaks(self):       # and server.py hangs up after 3 s
        voice = python("import sys, wave; sys.stdin.read(); w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(96000 * 80))")
        with Bridge(python("print('abc')"), more=("--voice", voice)) as b:
            b.say(name="order-01"); b.until("order-01", "done"); c, r = self.speech(b, "order-01", take=False); time.sleep(4.5)
            self.assertEqual(len(r.read()), 44 + 96000 * 60)   # a minute, and not more

    def test_voices_that_fail(self):
        for voice in ("false", "echo no sound", "/no/such/command", python("import sys; sys.stdin.read()")):
            with self.subTest(voice), Bridge(python("print('abc')"), more=("--voice", voice)) as b:
                b.say(name="order-01"); b.until("order-01", "done"); self.assertEqual(self.speech(b, "order-01")[0], 502); self.assertEqual(b.say(name="order-02")[0], 200)

    def test_the_next_voice(self):
        good = python("import sys, wave; sys.stdin.read(); w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(bytes(960))")
        with Bridge(python("print('abc')"), more=("--voice", "Broken=false", "--voice", "เสียงที่สอง=" + good)) as b:
            b.say(name="order-01"); b.until("order-01", "done"); c, r = self.speech(b, "order-01", take=False)
            self.assertEqual((r.status, r.getheader("X-Voice").encode("latin-1").decode()), (200, "เสียงที่สอง")); self.assertEqual(len(r.read()), 44 + 960)
            self.assertIn("Broken: the command has failed. The next one", b.log.read_text())

    def test_what_leaves_the_house(self):
        import voice
        self.assertEqual(voice.words("ดู /opt/a/b.py กับ src/x.py 29/12/2026 90 km/h https://a.b/c?d"), "ดู ไฟล์ กับ ไฟล์ 29/12/2026 90 km/h ลิงก์")
        with tempfile.TemporaryDirectory() as d:
            log = false_voices(d)
            for way, bad, asked, says in (("edge", "", "edge", "Edge Niwat (ผ่าน Microsoft)"), ("edge", "edge", "edge vachana", "Vachana (ในบ้าน)"), ("vachana", "", "vachana", "Vachana (ในบ้าน)")):
                with self.subTest(way + bad):
                    if bad: pathlib.Path(d, bad + ".bad").touch()
                    with Bridge(python("print('password: abcdef /etc/x fine')"), more=("--voice", way, "--voices", d)) as b:
                        b.say(name="order-01"); b.until("order-01", "done"); time.sleep(.5); self.assertFalse(log.exists())       # nobody has asked for the sound yet
                        c, r = self.speech(b, "order-01", take=False); r.read(); self.assertEqual(r.getheader("X-Voice").encode("latin-1").decode(), says)
                    self.assertEqual(log.read_text(), "".join(a + ":password: ไฟล์ fine\n" for a in asked.split())); log.unlink()
                    pathlib.Path(d, "edge.bad").unlink(missing_ok=True)

            with Bridge(python("print('abc')"), more=("--voice", "off", "--voices", d)) as b:
                b.say(name="order-01"); b.until("order-01", "done"); self.assertEqual(self.speech(b, "order-01")[0], 501); self.assertFalse(log.exists())

        class Never(voice.Voice):
            async def run(self, command, text, most, patience, i=None): asked.append(command); return good.getvalue()
        asked, good = [], io.BytesIO()
        with wave.open(good, "wb") as w: w.setparams((1, 2, 48000, 0, "NONE", "")); w.writeframes(bytes(960))
        v = Never([("Edge", ["/no/edge"], True), ("Here", ["/no/here"], False)], None, None)
        self.assertEqual(asyncio.run(v.wav("abc", True))[0], "Here"); self.assertEqual(asked, [["/no/here"]]); self.assertEqual(asyncio.run(v.wav("abc"))[0], "Edge")

    # ---- it is said while it is still being written: tools/voice.py, Telling
    # A voice that writes down what it gets, and says 0.1 s for each of these texts. FOLDER/bad: it fails
    VOICE = "import os, sys, time, wave; t = sys.stdin.read(); t.strip() or sys.exit(); open(%r, 'a').write(%r + t.strip() + chr(10)); time.sleep(%s); os.path.exists(%r) and sys.exit(1); " \
            "w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(b'%s' * 4800)"

    def written(self, d, name="", slow=0, sample=r"\1\0"): return python(self.VOICE % (f"{d}/asked", name, slow, f"{d}/{name}bad", sample))
    def slow(self, *how): return shlex.join([sys.executable, f"{LAB}/tools/stand-in.py", "--slow", *how])

    def early(self, b, name="order-01"):
        """As the Pi does it: it asks as soon as there are letters -> the raw answer, and what the order was when the first sound came"""
        b.say(name=name); b.until(name, "writes", "done", "failed"); c = http.client.HTTPConnection("127.0.0.1", b.port, timeout=20); c.request("GET", f"/speech?phrase={name}&now"); r = c.getresponse()
        first = r.read(44 + 960) if r.status == 200 else b""; return c, r, first, b.look(name)[0]

    def test_it_is_said_while_it_is_written(self):
        import voice
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow("1"), limit=20, more=("--voice", self.written(d))) as b:
            c, r, first, state = self.early(b); self.assertEqual((r.status, state), (200, "writes")); self.assertEqual(r.getheader("Transfer-Encoding"), "chunked"); self.assertIsNone(r.getheader("Content-Length"))
            self.assertEqual((first[:4], first[8:16], first[44:46]), (b"RIFF", b"WAVEfmt ", b"\1\0")); rest = r.read(); answer = b.until("order-01", "done")[2]
            asked = pathlib.Path(d, "asked").read_text().splitlines(); self.assertEqual(len(asked), 4, asked); self.assertEqual(voice.solid("".join(asked)), voice.solid(answer))       # all of it, and nothing twice
            self.assertEqual(len(first) + len(rest), 44 + 4 * 9600); self.assertEqual(self.speech(b, "order-01", "&now")[0], 410); self.assertEqual(len(pathlib.Path(d, "asked").read_text().splitlines()), 4)
            self.assertNotIn("ประโยค", b.log.read_text()); self.assertNotIn("xception", b.log.read_text())

    def test_an_answer_that_is_there_already(self):            # a command that tells nothing meanwhile. Its first sentence does not wait for the others
        with tempfile.TemporaryDirectory() as d, Bridge(python("print('ท้องฟ้าเป็นสีฟ้าเพราะแสงแดดกระเจิงในอากาศ โดยแสงสีฟ้ากระเจิงมากกว่าสีอื่น')"), more=("--voice", self.written(d))) as b:
            c, r, first, state = self.early(b); r.read(); self.assertEqual(pathlib.Path(d, "asked").read_text().splitlines(), ["ท้องฟ้าเป็นสีฟ้าเพราะแสงแดดกระเจิงในอากาศ", "โดยแสงสีฟ้ากระเจิงมากกว่าสีอื่น"])

    def test_a_long_silence_ends_it_for_a_while(self):         # so that the Pi can listen again. The rest is said when it is there
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".3", "16"), limit=40, more=("--voice", self.written(d))) as b:
            c, r, first, state = self.early(b); begin = time.time(); r.read(); self.assertEqual(b.look("order-01")[0], "writes"); self.assertLess(time.time() - begin, 13)
            b.until("order-01", "done", seconds=30); status, sound_ = self.speech(b, "order-01", "&now"); self.assertEqual((status, len(sound_)), (200, 44 + 9600)); self.assertEqual(len(pathlib.Path(d, "asked").read_text().splitlines()), 4)

    def test_an_answer_that_breaks_off(self):
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".6", "breaks"), limit=20, more=("--voice", self.written(d))) as b:
            b.say(name="order-01"); b.until("order-01", "writes"); s = socket.create_connection(("127.0.0.1", b.port), 20); s.sendall(b"GET /speech?phrase=order-01&now HTTP/1.1\r\nHost: x\r\n\r\n"); got = b""
            while data := s.recv(1 << 16): got += data
            s.close(); self.assertTrue(got.endswith(b"\r\n0;broken\r\n\r\n"), got[-40:]); self.assertEqual(b.look("order-01")[0], "failed"); self.assertEqual(self.speech(b, "order-01", "&now")[0], 410)

    def test_the_pi_does_not_want_more(self):                  # a press of the button: nothing of the rest is made, and what is just being made ends
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".8"), limit=20, more=("--voice", self.written(d, slow=1.5))) as b:
            c, r, first, state = self.early(b); time.sleep(.5); c.close(); r.close(); time.sleep(.5); n = len(pathlib.Path(d, "asked").read_text().splitlines()); b.until("order-01", "done"); time.sleep(1)
            self.assertLessEqual(n, 2); self.assertEqual(len(pathlib.Path(d, "asked").read_text().splitlines()), n); self.assertEqual(self.speech(b, "order-01", "&now")[0], 410); self.assertEqual(self.early(b, "order-02")[1].status, 200)

    def test_a_pi_that_is_switched_off(self):                  # its connection ends with a reset. Nothing goes on, and nobody complains
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".5"), limit=20, more=("--voice", self.written(d))) as b:
            b.say(name="order-01"); b.until("order-01", "writes"); s = socket.create_connection(("127.0.0.1", b.port), 20); s.sendall(b"GET /speech?phrase=order-01&now HTTP/1.1\r\nHost: x\r\n\r\n"); s.recv(100)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0)); s.close(); b.until("order-01", "done"); time.sleep(1); self.assertLess(len(pathlib.Path(d, "asked").read_text().splitlines()), 4)
            self.assertNotIn("exception", b.log.read_text().lower()); self.assertNotIn("Error", b.log.read_text()); self.assertEqual(b.say(name="order-02")[0], 200)

    def test_the_next_voice_takes_over_in_the_middle(self):
        import voice
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".8"), limit=20, more=("--voice", "One=" + self.written(d, "1:"), "--voice", "Two=" + self.written(d, "2:", sample=r"\2\0"))) as b:
            c, r, first, state = self.early(b); pathlib.Path(d, "1:bad").touch(); rest = r.read(); answer = b.until("order-01", "done")[2]; asked = pathlib.Path(d, "asked").read_text().splitlines()
            self.assertEqual([a[0] for a in asked], ["1", "1", "2", "2", "2"], asked); self.assertEqual(asked[1][2:], asked[2][2:])           # the one that failed is said by the other, and so is all after it
            heard = [a[2:] for k, a in enumerate(asked) if k != 1]; self.assertEqual(voice.solid("".join(heard)), voice.solid(answer)); self.assertEqual(len(rest) + len(first), 44 + 4 * 9600); self.assertEqual(rest[-2:], b"\2\0")
            pathlib.Path(d, "1:bad").unlink(); b.say(name="order-02"); b.until("order-02", "writes"); s = socket.create_connection(("127.0.0.1", b.port), 20); s.sendall(b"GET /speech?phrase=order-02&now HTTP/1.1\r\nHost: x\r\n\r\n"); got = s.recv(1 << 16); pathlib.Path(d, "1:bad").touch()
            while data := s.recv(1 << 16): got += data
            s.close(); self.assertIn(b"X-Voice: One", got); self.assertEqual(got.count(b";voice=Two\r\n"), 1)                # the monitor names the one that speaks

    def test_only_the_answer_goes_out(self):                   # never what it thinks, and never a tool
        with tempfile.TemporaryDirectory() as d, Bridge(shlex.join([sys.executable, f"{LAB}/tools/stand-in.py", "--trace", "3"]), limit=20, more=("--voice", self.written(d))) as b:
            c, r, first, state = self.early(b); r.read(); self.assertEqual("".join(pathlib.Path(d, "asked").read_text().split()), "นี่คือคำตอบทดสอบกาแฟหนึ่งแก้วใช้ผงกาแฟ15กรัม")
        with Bridge(self.slow(".2"), limit=20) as b: self.assertEqual(self.early(b)[1].status, 501)
        with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".2"), limit=20, more=("--voice", "off", "--voices", d)) as b: self.assertEqual(self.early(b)[1].status, 501)

    @unittest.skipUnless(shutil.which("ffmpeg"), "no ffmpeg")
    def test_louder(self):                                     # --loud: the same for each sentence, as long as before, and never cut off
        import voice
        level = lambda raw: 10 * math.log10(sum(v * v for v in array.array("h", raw)) / (len(raw) / 2) / 32768 ** 2 + 1e-12); most = lambda raw: max(map(abs, array.array("h", raw)))
        sine = "import math, sys, wave, array; sys.stdin.read().strip() or sys.exit(); w = wave.open(sys.stdout.buffer, 'wb'); w.setparams((1, 2, 48000, 0, 'NONE', '')); w.writeframes(array.array('h', [int(%d * math.sin(k / 48000 * 6.2832 * 1000)) for k in range(4800)]).tobytes())"
        got = {}
        for loud in "0", "9":
            with tempfile.TemporaryDirectory() as d, Bridge(self.slow(".5"), limit=20, more=("--voice", python(sine % 3000), "--loud", loud)) as b:
                c, r, first, state = self.early(b); got[loud] = (first + r.read())[44:]; self.assertEqual(len(got[loud]), 4 * 9600)
        parts = [level(got["9"][i:i + 9600]) for i in range(0, 4 * 9600, 9600)]; self.assertLess(max(parts) - min(parts), .01, parts); self.assertAlmostEqual(parts[0] - level(got["0"]), 9, delta=.3)
        full = array.array("h", [int(30000 * math.sin(k / 7)) for k in range(48000)]).tobytes(); head = bytes(44)
        self.assertEqual(voice.louder(head + full, 0), head + full); raw = voice.louder(head + full, 15)[44:]; self.assertEqual(len(raw), len(full)); self.assertLessEqual(most(raw), 32768 * .96)
        deep = array.array("h", [int(10000 * math.sin(k / 48000 * 6.2832 * 50)) for k in range(48000)]).tobytes(); self.assertLess(level(voice.louder(head + deep, 9)[44:]), level(deep) - 8)
        for wrong in "-1", "16", "nan":
            with self.assertRaises(AssertionError): Bridge(self.slow(".2"), more=("--voice", python("0"), "--loud", wrong))

    def test_where_a_piece_ends(self):
        import voice
        def cut(text):
            out = []
            while n := voice.ripe(text, not out): out.append(text[:n]); text = text[n:]
            return [*out, text]
        self.assertEqual(cut("หลอดไฟมักถูกจัดให้เป็นผลงานของทอมัส เอดิสัน ซึ่งทำหลอดไส้ได้จริง"), ["หลอดไฟมักถูกจัดให้เป็นผลงานของทอมัส เอดิสัน ", "ซึ่งทำหลอดไส้ได้จริง"])      # not between two names
        for whole in ("รหัสผ่านของเครื่องที่บ้านคือ sk-abc123 เก็บไว้ดี ๆ", "น้ำเดือดที่อุณหภูมิประมาณ 100 องศาเซลเซียสที่ระดับน้ำทะเล", "ไฟล์อยู่ที่ /home/someone/ของฉัน/a b.txt ครับ", "ตอบสั้น ๆ ครับ แต่จบแล้ว", "password:⏎abcdef และอื่น ๆ"):
            self.assertEqual(cut(whole), [whole])
        said = voice.solid("**หนึ่ง** สอง"); self.assertEqual(voice.behind("หนึ่ง สอง สาม", said), " สาม"); self.assertEqual(voice.behind("หนึ่ง สอง", said), ""); self.assertIsNone(voice.behind("หนึ่ง สี่", said)); self.assertIsNone(voice.behind("หนึ่ง", said))

    def test_nothing_slips_through_between_two_pieces(self):   # what would be hidden in the whole text is hidden in its pieces, too
        import bridge, types, voice
        def pieces(*steps):
            turn = types.SimpleNamespace(state="works", writes=("", ""), answer=""); telling, out = voice.Telling(None, turn, bridge.masked), []
            for turn.state, turn.writes, turn.answer in steps:
                while piece := telling.piece(): out.append(bridge.masked(piece))
            return out
        for text in ("This machine has a new password is⏎abcdef and more", "The machine in the house has this token: ⏎abcdef", "รหัสของเครื่องที่อยู่ในบ้าน password=⏎abcdef ครับ"):
            grows = [("works", ("1", text[:n]), "") for n in range(1, len(text) + 1)]
            self.assertIn("abcdef", text); self.assertNotIn("abcdef", bridge.masked(text)); self.assertNotIn("abcdef", "".join(pieces(*grows, ("done", ("1", text), text))), text)
        text = "ท้องฟ้าเป็นสีฟ้าเพราะแสงแดดกระเจิงในอากาศ โดยแสงสีฟ้ากระเจิงมากกว่าสีอื่น"                 # and nothing comes twice if the command tells something else before its end
        self.assertEqual(voice.solid("".join(pieces(("works", ("1", text), ""), ("works", ("", ""), ""), ("done", ("", ""), text)))), voice.solid(text))
        self.assertEqual(len(pieces(("works", ("1", text), ""), ("works", ("2", ""), ""), ("done", ("2", text[::-1]), "คนละคำตอบ"))), 2)       # another answer is said

    def test_at_home(self):
        with tempfile.TemporaryDirectory() as d:
            home = python(f"import sys; open({d + '/said'!r}, 'a').write(repr(sys.argv[1:]) + chr(10)); print('2.5')")
            with Bridge(python("print('--x $(id) `id`')"), more=("--home", home + " {}")) as b:
                b.say(name="order-01"); b.until("order-01", "done")
                for again in range(2): self.assertEqual(self.speech(b, "order-01", "&to=home"), (200, b"2500"))
                self.assertEqual(pathlib.Path(d, "said").read_text(), "['x $(id) id']\n")       # once, not as an option, and no shell
            with Bridge(python("print('กขคง' * 5)"), more=("--home", python("import sys; sys.stdin.read()"))) as b:
                b.say(name="order-01"); b.until("order-01", "done"); status, ms = self.speech(b, "order-01", "&to=home"); self.assertEqual(status, 200); self.assertTrue(2500 < int(ms) <= 3500, ms)

    def test_home_and_ssh(self):
        r = subprocess.run([sys.executable, LAB / "tools/bridge.py", "--ears", "a=unix:/x", "--command", "true", "--only", "127.0.0.1", "--home", "ssh there claw-say {}"], capture_output=True, text=True, timeout=10)
        self.assertIn("to a shell", r.stderr); self.assertNotEqual(r.returncode, 0)

    def test_strangers(self):
        with Bridge("true", only="192.0.2.7") as b:
            with self.assertRaises(OSError): b.say()
            with self.assertRaises(OSError): b.look("order-01")

    def test_folder_with_something_in_it(self):
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "mine").touch()
            r = subprocess.run([sys.executable, LAB / "tools/bridge.py", "--ears", "a=unix:/x", "--command", "true", "--only", "127.0.0.1", "--folder", d], capture_output=True, text=True, timeout=10)
            self.assertIn("not empty", r.stderr)


def words(b, ask, text, headers={}):
    """As a Pi with ears of its own sends them -> status, the answer"""
    c = http.client.HTTPConnection("127.0.0.1", b.port, timeout=20); c.request("POST", f"/v1/orders?{ask}", text.encode() if isinstance(text, str) else text, headers); r = c.getresponse()
    said = json.loads(r.read()); return r.status, said.get("text") or said["error"]["message"]


class InWords(unittest.TestCase):
    """ears = own: the words come instead of the sound (#155)"""
    def test_an_order(self):
        """The false ears of the bridge would have heard something else. Nothing of it is in the log"""
        with Bridge("cat") as b:
            self.assertEqual(words(b, "phrase=order-01&seconds=2.5&ears-ms=1234", "พรุ่งนี้ฝนตกไหม"), (200, "taken")); self.assertEqual(b.until("order-01", "done")[:2], ["done", "พรุ่งนี้ฝนตกไหม"])
            self.assertIn("พรุ่งนี้ฝนตกไหม", b.all_of_it[2]); t = b.trace("order-01"); self.assertEqual((t["engine"], t["heard"]), ("the Pi itself", "1234"))
            self.assertNotIn("พรุ่งนี้", b.log.read_text())

    def test_it_runs_once(self):
        with Bridge(f"sh -c 'cat >> ran; echo ok'") as b:
            for _ in range(3): self.assertEqual(words(b, "phrase=order-01&seconds=2&ears-ms=1", "วันนี้วันอะไร"), (200, "taken"))
            b.until("order-01", "done"); self.assertEqual((b.folder / "ran").read_text().count("วันนี้"), 1)

    def test_stop(self):
        with Bridge("sleep 30", limit=30) as b:
            words(b, "phrase=order-01&seconds=2&ears-ms=1", "วันนี้วันอะไร"); b.until("order-01", "works")
            self.assertEqual(words(b, "stop=order-01", "ฝนตกไหม"), (200, "no")); self.assertEqual(words(b, "stop=order-01", "หยุด"), (200, "stopped")); self.assertEqual(b.look("order-01")[0], "stopped")

    def test_no_words(self):
        with Bridge("cat") as b:
            words(b, "phrase=order-01&seconds=3&ears-ms=1", ""); self.assertEqual(b.until("order-01", "nothing")[0], "nothing")

    def test_three_minutes(self):
        """All of it arrives, and it waits for the button"""
        text = "คำที่ยาวมาก " * 150
        with Bridge("cat", limit=20) as b:
            self.assertEqual(words(b, "phrase=order-01&seconds=170.5&ears-ms=1", text)[1], "taken"); b.until("order-01", "asks")
            c = http.client.HTTPConnection("127.0.0.1", b.port, timeout=20); c.request("POST", "/send?phrase=order-01"); c.getresponse().read(); self.assertEqual(b.until("order-01", "done")[0], "done")
            self.assertEqual(int(b.trace("order-01")["bytes"]) >= len(text.strip().encode()), True)

    def test_typed(self):
        """Two letters are an order if somebody typed them, and nothing if they were heard"""
        with Bridge("cat") as b:
            words(b, "phrase=order-01&typed", "ok"); self.assertEqual(b.until("order-01", "done", "nothing")[:2], ["done", "ok"]); self.assertEqual(b.trace("order-01")["engine"], "the keyboard")
            words(b, "phrase=order-02&seconds=1&ears-ms=5", "ok"); self.assertEqual(b.until("order-02", "done", "nothing")[0], "nothing")
            words(b, "phrase=order-03&typed", ""); self.assertEqual(b.until("order-03", "done", "nothing")[0], "nothing")

    def test_what_it_refuses(self):
        with Bridge("cat") as b:
            self.assertEqual(words(b, "phrase=order-01&seconds=2&ears-ms=1", b"x" * 40000)[0], 413); self.assertNotEqual(words(b, "phrase=order-01&seconds=2&ears-ms=1", "x", {"Origin": "http://a"})[0], 200)
            self.assertNotEqual(words(b, "phrase=a&seconds=2&ears-ms=1", "x")[0], 200); self.assertEqual(b.look("order-01")[0], "unknown")


if __name__ == "__main__":
    unittest.main()
