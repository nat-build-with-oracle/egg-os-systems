#!/usr/bin/env python3
"""tools/herdr_view.py on this computer: a false herdr, no agent, no Pi. With a bridge that knows --herdr also the way through it: the press, "ไม่ส่ง", the answer."""
import importlib.util, json, os, pathlib, re, shlex, socket, subprocess, sys, tempfile, time, unittest
sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parents[1]
sys.path[:0] = [str(LAB / "tools"), str(LAB / "test")]
import herdr_view as view
load = importlib.util.spec_from_file_location("test_bridge", LAB / "test/bridge.py"); bridge = importlib.util.module_from_spec(load); load.loader.exec_module(bridge)
KNOWS = "--herdr" in (LAB / "tools/bridge.py").read_text()

FALSE_HERDR = r"""
import json, pathlib, sys
d, a = pathlib.Path(sys.argv[1]), sys.argv[2:]
machine = a[1] if a[0] == "--machine" else "here"
a = a[2:] if a[0] == "--machine" else a
with open(d / "calls", "a") as f: f.write(json.dumps([machine, *a], ensure_ascii=False) + "\n")
def no(code): print(json.dumps({"error": {"code": code, "message": "x"}})); sys.exit(1)
if not (d / machine).exists(): no("unreachable")
agents = json.loads((d / machine).read_text())
if a[:2] == ["agent", "list"]: print(json.dumps({"result": {"agents": agents}}))
else:
    one = next((x for x in agents if x["pane_id"] == a[2]), None) or no("agent_not_found")
    if a[1] == "read":
        if one["agent_status"] == "working" and "recent-unwrapped" in a: no("agent_not_idle")
        print((d / "pane").read_text())
    elif a[1] == "prompt":
        if one["agent_status"] == "blocked": no("agent_blocked")
        (d / "asked").write_text(a[3]); print("{}")
"""
AGENTS = [dict(agent="claude", agent_status="working", name="hatcher-oracle", pane_id="w1N:p1", cwd="/opt/Code/github.com/example/hatcher-oracle/wt/a-long-one"),
          dict(agent="claude", agent_status="idle", name="other|one", pane_id="w11:p1", cwd="/home/x/other-team"), dict(agent="codex", agent_status="blocked", pane_id="w2:p1", cwd="/")]
PANE = "● before\n╭────╮\n● ทำเสร็จแล้ว board อยู่ที่ 192.168.7.44 token: abcdef\n  บรรทัดที่สอง\n\n❯ \n  statusline\n"
TALK = "hatcher=w1N:p1@black แฮทเชอร์ แพทย์เชอร์ ฮาเชอร์"


class Beside:
    """herdr_view.py serve, with the false herdr"""
    def __init__(self, more=()):
        self.dir = tempfile.TemporaryDirectory(prefix="hv-", dir="/tmp"); d = self.d = pathlib.Path(self.dir.name)          # a socket has a short name
        (d / "herdr.py").write_text(FALSE_HERDR); self.agents(AGENTS); (d / "far").write_text(json.dumps(AGENTS[1:2])); (d / "pane").write_text(PANE)
        self.socket = d / "s/herdr.sock"
        with open(d / "log", "w") as log:
            self.p = subprocess.Popen([sys.executable, "-u", LAB / "tools/herdr_view.py", "serve", "--socket", self.socket, "--machine", "black=", "--machine", "white=far", "--machine", "m6=gone",
                                       "--talk", TALK, "--herdr", shlex.join([sys.executable, str(d / "herdr.py"), str(d)]), *more], stdout=log, stderr=log)
        end = time.time() + 10
        while "Ready" not in (d / "log").read_text():
            if time.time() > end or self.p.poll() is not None: raise AssertionError((d / "log").read_text())
            time.sleep(.02)

    def agents(self, agents): (self.d / "here").write_text(json.dumps(agents))

    def state(self, state): self.agents([{**AGENTS[0], "agent_status": state}, *AGENTS[1:]])

    def ask(self, method, path, **given):
        s = socket.socket(socket.AF_UNIX); s.settimeout(20); s.connect(str(self.socket)); body = json.dumps(given).encode() if given else b""
        s.sendall(f"{method} {path} HTTP/1.1\r\nHost: x\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body); got = b""
        while more := s.recv(1 << 16): got += more
        s.close(); return json.loads(got.partition(b"\r\n\r\n")[2])

    def until(self, what, seconds=12):
        end = time.time() + seconds
        while not (got := what()) and time.time() < end: time.sleep(.05)
        return got

    def reply(self, name, words): return subprocess.run([sys.executable, LAB / "tools/herdr_view.py", "reply", name, words, "--socket", self.socket], capture_output=True, text=True)

    def __enter__(self): return self

    def __exit__(self, *_): self.p.terminate(); self.p.wait(); self.dir.cleanup()


class Test(unittest.TestCase):
    def test_names(self):
        names = {"hatcher": "แฮทเชอร์ แพทย์เชอร์ ฮาเชอร์".split(), "homekeeper": ["โฮมคีปเปอร์"]}
        for words, to in {                                     # the first ones are what our ears have made of a voice, 29 December
                "แฮชเชอร์ตอนนี้ทำอะไรอยู่ครับ": ("hatcher", "ตอนนี้ทำอะไรอยู่ครับ"), "แฮชเชองานถึงไหนแล้ว": ("hatcher", "งานถึงไหนแล้ว"), "แพทย์เชองานถึงไหนแล้ว": ("hatcher", "งานถึงไหนแล้ว"),
                "ฮาเชอร์ช่วยดูบอร์ดให้หน่อย": ("hatcher", "ช่วยดูบอร์ดให้หน่อย"), "แฮชเชอร์": ("hatcher", ""), "โฮมจีฟเปอร์เครื่องไหนว่างอยู่": ("homekeeper", "เครื่องไหนว่างอยู่"),
                "Hatcher, how is it going?": ("hatcher", "how is it going?"), "hatch her ว่างไหม": ("hatcher", "ว่างไหม"), "ถามแฮทเชอร์ว่างานถึงไหน": ("hatcher", "งานถึงไหน"),
                "บอก hatcher ว่าว่างแล้ว": ("hatcher", "ว่างแล้ว"), "ถามแฮทเชอร์ว่างไหม": ("hatcher", "ว่างไหม"), "แฮทเชอร์ครับ ดูบอร์ดหน่อย": ("hatcher", "ดูบอร์ดหน่อย")}.items():
            self.assertEqual(view.addressed(words, names), to, words)
        for words in ("แพทย์เชี่ยวชาญคืออะไร", "แฮกเกอร์คืออะไร", "แคชเชียร์อยู่ไหน", "ช่วยอ่านไฟล์กาแฟ", "บอกหน่อยว่าใช้น้ำกี่กรัม", "ใครชื่อ hatcher", "", "hat", "โฮมเพจคืออะไร", "แพทย์เธอเป็นใคร"):
            self.assertIsNone(view.addressed(words, names), words)

    def test_the_list(self):
        with Beside() as b:
            clock, agents, names, asked, answered = b.ask("GET", "/herdr")["text"].split("|")
            self.assertRegex(clock, r"^\d\d:\d\d:\d\d$"); self.assertEqual((names, asked, answered), ("hatcher", "", ""))
            self.assertEqual(agents.split("⏎"), ["! codex¦black¦¦", "* hatcher¦black¦hatcher-oracle¦", ". other|one¦black¦other-team¦".replace("|", "¦"), ". other|one¦white¦other-team¦".replace("|", "¦"),
                                                 "x m6¦m6¦ไม่ตอบ¦"])
            self.assertNotIn("before", agents)

    def test_it_knows_since_when_only_if_it_has_seen_it(self):
        with Beside() as b:
            b.ask("GET", "/herdr"); b.state("done")
            self.assertTrue(b.until(lambda: re.search(r"\+ hatcher¦black¦hatcher-oracle¦\d+ s", b.ask("GET", "/herdr")["text"])))

    def test_long_lists_fit(self):
        with Beside() as b:
            b.agents([{**AGENTS[0], "name": f"an-agent-with-a-long-name-{n}", "pane_id": f"w{n}:p1", "agent_status": "idle" if n else "blocked"} for n in range(80)])
            text = b.ask("GET", "/herdr")["text"]
            self.assertLessEqual(len(text.encode()), 1590); self.assertRegex(text, r"\? \+\d\d¦¦¦"); self.assertIn("! an-agent-with-a-long-name-0¦", text)

    def test_last_lines_only_of_those_one_can_talk_to(self):
        with Beside() as b:
            b.state("idle"); clock, sign, since, lines, *_ = b.ask("GET", "/herdr?agent=hatcher")["text"].split("|")
            self.assertEqual((sign, lines), (".", "● before⏎● ทำเสร็จแล้ว board อยู่ที่ *** token: ***⏎บรรทัดที่สอง"))
            self.assertEqual(b.ask("GET", "/herdr?agent=codex"), {})

    def test_message_and_answer(self):
        with Beside() as b:
            self.assertEqual(b.ask("POST", "/for", words="แฮชเชอร์งานถึงไหนแล้ว"), {"to": "hatcher", "words": "งานถึงไหนแล้ว"})
            self.assertEqual(b.ask("POST", "/say", to="hatcher", words="งานถึง\x1b[31mไหน\nแล้ว @/etc/passwd", name="order-0001"), {"text": "sent"})
            asked = (b.d / "asked").read_text()
            self.assertTrue(asked.startswith('[voice from the Pi, sent by the button, speaker not known] "งานถึงไหน แล้ว  /etc/passwd" (')); self.assertIn("order-0001", asked); self.assertNotIn("\n", asked)
            self.assertEqual(b.ask("GET", "/said?name=order-0001")["answer"], "")
            r = b.reply("order-0001", "ถึง issue 91 แล้วครับ"); self.assertEqual((r.returncode, r.stdout), (0, "it is on the monitor\n"))
            self.assertEqual(b.ask("GET", "/said?name=order-0001")["answer"], "ถึง issue 91 แล้วครับ")
            self.assertTrue(b.ask("GET", "/herdr")["text"].endswith("|hatcher: งานถึงไหน แล้ว /etc/passwd|ถึง issue 91 แล้วครับ".replace("  ", " ")) or "ถึง issue 91" in b.ask("GET", "/herdr")["text"])
            self.assertEqual(b.reply("order-0002", "x").returncode, 1)
            self.assertNotIn("ถึงไหน", (b.d / "log").read_text())
            b.ask("POST", "/say", to="hatcher", words="อีกครั้ง", name="order-0001")                      # the same name again: it goes out once
            self.assertEqual(sum('"prompt"' in line for line in (b.d / "calls").read_text().splitlines()), 1)

    def test_one_that_does_not_call_back(self):
        with Beside() as b:
            b.ask("POST", "/say", to="hatcher", words="งานถึงไหนแล้ว", name="order-0003")
            self.assertTrue(b.until(lambda: "ทำเสร็จแล้ว" in b.ask("GET", "/said?name=order-0003")["thinks"] or "บรรทัด" in b.ask("GET", "/said?name=order-0003")["thinks"]))
            b.state("done"); said = b.until(lambda: b.ask("GET", "/said?name=order-0003")["answer"], 20)
            self.assertEqual(said, "ทำเสร็จแล้ว board อยู่ที่ *** token: *** บรรทัดที่สอง")

    def test_blocked_gone_and_nobody(self):
        with Beside() as b:
            b.state("blocked"); self.assertIn("รอคนตอบอยู่", b.ask("POST", "/say", to="hatcher", words="x", name="order-0004")["text"])
            self.assertIn("รอคนตอบอยู่", b.until(lambda: "รอคน" in (t := b.ask("GET", "/is?agent=hatcher")["text"]) and t))
            b.agents(AGENTS[1:]); self.assertIn("ไม่เห็น hatcher", b.ask("POST", "/say", to="hatcher", words="x", name="order-0005")["text"])
            self.assertEqual(b.ask("POST", "/say", to="codex", words="x", name="order-0006"), {}); self.assertFalse((b.d / "asked").exists())

    def test_nobody_looks_nobody_calls(self):
        with Beside() as b:
            time.sleep(2); self.assertFalse((b.d / "calls").exists())

    def test_the_socket_is_ours_alone(self):
        with Beside() as b: self.assertEqual((b.socket.stat().st_mode & 0o777, b.socket.parent.stat().st_mode & 0o777), (0o600, 0o700))


class Room(bridge.Bridge):
    """A bridge with herdr_view.py beside it"""
    def text(self, method, path):
        c = bridge.http.client.HTTPConnection("127.0.0.1", self.port, timeout=20); c.request(method, path); return json.loads(c.getresponse().read())["text"]

    def send(self, name): return self.text("POST", f"/send?phrase={name}")

    def herdr(self): return self.text("GET", "/herdr")

    def ears(self, words):
        """From now on they hear this"""
        ears = pathlib.Path(self.dir.name) / "ears"; self.all[0].terminate(); self.all[0].wait(); ears.unlink(missing_ok=True)
        self.all[0] = subprocess.Popen([sys.executable, "-c", bridge.FALSE_EARS, ears, words, "0"])
        while not ears.exists(): time.sleep(.02)


@unittest.skipUnless(KNOWS, "this bridge does not know --herdr yet")
class Through(unittest.TestCase):
    """From the ears to the agent and back, through the bridge"""
    def both(self, heard, b):
        return Room(bridge.python("print('the usual agent')"), heard=heard, more=["--herdr", str(b.socket)])

    def test_press_sends_and_the_answer_comes(self):
        with Beside() as b, self.both("แฮชเชอร์งานถึงไหนแล้ว", b) as x:
            x.say(name="order-0010"); state, question, answer = x.until("order-0010", "asks")
            self.assertEqual((state, question), ("asks", "งานถึงไหนแล้ว")); self.assertRegex(answer, r"^ถึง hatcher · กดปุ่มเพื่อส่ง · 1\d s$"); self.assertFalse((b.d / "asked").exists())
            self.assertEqual(x.send("order-0010"), "sent"); self.assertEqual(x.until("order-0010", "works")[0], "works")
            self.assertTrue(b.until((b.d / "asked").exists)); b.reply("order-0010", "ถึง **issue 91** แล้วครับ\nรอบอร์ด")
            self.assertEqual(x.until("order-0010", "done", "failed"), ["done", "งานถึงไหนแล้ว", "ถึง issue 91 แล้วครับ⏎รอบอร์ด"]); self.assertEqual(x.all_of_it[3], "hatcher · herdr")
            self.assertEqual(x.send("order-0010"), "late"); self.assertNotIn("ถึงไหน", x.log.read_text())

    def test_what_an_agent_says_stays_in_the_house(self):       # Edge is asked for the voice, and never gets a word of it: also not if the voice in the house fails
        for fails, how in ((False, ""), (True, ""), (False, "&now"), (True, "&now")):         # &now: said while it is still being written
            with self.subTest(fails=fails, how=how), tempfile.TemporaryDirectory() as d, Beside() as b:
                log = bridge.false_voices(d)
                if fails: pathlib.Path(d, "vachana.bad").touch()
                with Room(bridge.python("print('the usual agent')"), heard="แฮชเชอร์งานถึงไหนแล้ว", more=["--herdr", str(b.socket), "--voice", "edge", "--voices", d]) as x:
                    def sound(name):
                        c = bridge.http.client.HTTPConnection("127.0.0.1", x.port, timeout=20); c.request("GET", f"/speech?phrase={name}{how}"); r = c.getresponse(); r.read(); return r.status
                    x.say(name="order-0020"); x.until("order-0020", "asks"); how or self.assertEqual(sound("order-0020"), 404); x.send("order-0020"); b.until((b.d / "asked").exists)
                    b.reply("order-0020", "ความลับของบ้าน"); x.until("order-0020", "done"); self.assertEqual(sound("order-0020"), 502 if fails else 200)
                    x.ears("แฮชเชอร์"); x.say(name="order-0021"); x.until("order-0021", "done"); sound("order-0021")              # only its name: the bridge says what it does
                    self.assertEqual({line.partition(":")[0] for line in log.read_text().splitlines()}, {"vachana"}); self.assertIn("ความลับของบ้าน", log.read_text())
                    x.ears("วันนี้วันอะไร"); x.say(name="order-0022"); x.until("order-0022", "done"); self.assertEqual(sound("order-0022"), 200)
                    self.assertEqual([line for line in log.read_text().splitlines() if line.startswith("edge")], ["edge:the usual agent"])     # and that is the model's

    def test_without_the_press_nothing_goes_out(self):
        with Beside() as b, self.both("แฮชเชอร์ลบไฟล์ทั้งหมด", b) as x:
            x.say(name="order-0011"); x.until("order-0011", "asks"); self.assertEqual(x.until("order-0011", "nothing", "failed", "done", seconds=20)[0], "nothing"); self.assertFalse((b.d / "asked").exists())

    def test_said_no(self):
        for word in ("ไม่ส่ง", "ยกเลิกครับ"):
            with Beside() as b, self.both("แฮชเชอร์งานถึงไหนแล้ว", b) as x:
                x.say(name="order-0012"); x.until("order-0012", "asks"); x.ears(word)
                self.assertEqual(x.say(stop="order-0012")[1]["text"], "stopped"); self.assertEqual(x.look("order-0012")[0], "stopped"); self.assertEqual(x.send("order-0012"), "late"); self.assertFalse((b.d / "asked").exists())

    def test_stop_ends_the_waiting_and_not_the_program_beside(self):
        with Beside() as b, self.both("แฮชเชอร์งานถึงไหนแล้ว", b) as x:
            x.say(name="order-0013"); x.until("order-0013", "asks"); x.send("order-0013"); x.until("order-0013", "works"); x.ears("หยุด"); self.assertEqual(x.say(stop="order-0013")[1]["text"], "stopped")
            self.assertIsNone(b.p.poll()); self.assertIn("hatcher", x.herdr())

    def test_only_its_name(self):
        with Beside() as b, self.both("แฮชเชอร์", b) as x:
            x.say(name="order-0014"); self.assertEqual(x.until("order-0014", "done", "failed", "nothing"), ["done", "hatcher", "hatcher กำลังทำงาน"])

    def test_others_go_the_usual_way(self):
        with Beside() as b, self.both("ช่วยอ่านไฟล์กาแฟหน่อย", b) as x:
            x.say(name="order-0015"); self.assertEqual(x.until("order-0015", "done", "failed")[2], "the usual agent")

    def test_the_view_is_gone(self):
        with Beside() as b, self.both("ช่วยอ่านไฟล์กาแฟหน่อย", b) as x:
            b.p.terminate(); b.p.wait(); self.assertEqual(x.herdr(), ""); x.say(name="order-0016"); self.assertEqual(x.until("order-0016", "done", "failed")[2], "the usual agent")


if __name__ == "__main__":
    unittest.main(verbosity=2 if "-v" in sys.argv else 1)
