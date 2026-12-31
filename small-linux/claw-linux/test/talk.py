#!/usr/bin/env python3
"""Speak to the Pi, and it answers: talk, with the emulated HAT, a false model and a false voice. After ./build root and ./run up:   test/talk.py"""
import array, base64, importlib.util, json, pathlib, subprocess, sys, threading, time
s = importlib.util.spec_from_file_location("hat", pathlib.Path(__file__).with_name("hat.py")); h = importlib.util.module_from_spec(s); s.loader.exec_module(h)
r, until, feed, get = h.r, h.until, h.feed, h.get
bad = 0
# Like a real one: 12 s of sound for each line, longer than the sentence that somebody says meanwhile, as fast as the pipe takes it. SIGTERM ends it
FALSE = r"""#!/bin/sh
while read -r l; do n=$((n + 1)); echo "$l" >> /tmp/voice-got; i=0; while [ $i -lt 1200 ]; do cat /tmp/ten; i=$((i + 1)); done; done
"""


def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", f"talk: {what}", flush=True)


def put(path, data):                                           # in pieces: the serial port loses the end of a long line
    b = base64.b64encode(data).decode(); r.shell(f"rm -f {path} /tmp/b; true")
    for i in range(0, len(b), 120): r.shell(f"echo {b[i:i + 120]} >> /tmp/b")
    r.shell(f"base64 -d /tmp/b > {path}")


def main():
    sh = r.shell; log = lambda: sh("dmesg | grep TALK"); page = lambda: sh("cat /run/talk/page"); raw = r.RUN / "said.raw"; size = lambda: raw.stat().st_size if raw.exists() else 0
    questions = lambda: [a["body"] for a in r.asked() if a["line"].startswith("POST")]
    tell(until(lambda: "HAT are through" in h.awake(), 240) and until(lambda: "TALK: listening" in log() and "hat: listening" in sh("dmesg | grep hat:"), 60), "it starts by itself, and listens")
    who = {l.split()[1].split("/")[-1] + (" -" if l.endswith(" -") else ""): l.split()[0] for l in sh("ps -o user,args | grep -E '[/]usr/bin/(hat|listen|orb|talk)|[t]alk -|[e]xe -'").splitlines() if len(l.split()) > 1}
    tell((who.get("hat"), who.get("listen"), who.get("orb")) == ("hat", "listen", "screen") and "pi" in who.values(), f"each with a user of its own: {who}")
    tell("the HAT is there" in sh("dmesg | grep HAT") and sh("cat /run/state/hat").strip() == "1", "the start has asked the chip whether there is a HAT")
    # the sentence, once for the answer in words only: there is no voice. The real one, if this root has it, waits for the end
    real = "yes" in sh("[ -f /usr/bin/voice ] && mv /usr/bin/voice /usr/bin/voice.real && echo yes")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", h.SENTENCE, "-af", "volume=-22dB,adelay=700,apad=pad_dur=2", "-ar", "48000", "-f", "s16le", "-ac", "1", r.RUN / "one.raw"], check=True, stdin=subprocess.DEVNULL)
    one = array.array("h", (r.RUN / "one.raw").read_bytes()); (r.RUN / "said-to-it.raw").write_bytes(array.array("h", (v for x in one for v in (x, x))).tobytes())
    r.keyboard(); until(lambda: "state running" in r.serial() or sh("cat /run/address"), 20); before = len(questions())
    ways = []; playing = threading.Thread(target=feed, args=("said-to-it.raw",)); playing.start(); so_far = until(lambda: (ways.append(sh("cat /run/talk/show.is").strip()) or (p := page()).rstrip().endswith("…")) and p, 20) or ""; ordered = "order 1" in log(); playing.join()    # feed ends only with the sentence: whoever looks after it is too late
    tell("ด" in so_far and not ordered, f"while somebody still speaks, the words so far stand there: {len(so_far.strip()) - 4} letters")
    tell(until(lambda: "order 1: an answer" in log(), 60), f"a sentence: {log().splitlines()[-1][-60:]}")
    q = questions()[before:]; tell(len(q) >= 1 and "ดวงจันทร์" in q[0] and "ตอบสั้น" in q[0], f"the model has got what was said, {len(q)} question(s)")
    names = [t["function"]["name"] for t in json.loads(q[0]).get("tools", [])] if q else ["?"]; tell(sorted(names) == ["Glob", "Grep", "Ls", "Read"], f"and tools that only read: {names}")
    p = page(); tell("ดวงจันทร์" in p and "สวัสดีครับ" in p and "ไม่มีเสียงพูด" in p, "without a voice question and answer stand there to be read, and why nobody speaks")
    view = lambda: sh("cat /run/talk/view").strip(); words_ = lambda: sh("cat /run/talk/words")
    tell(view() == "F", "the page after the start is Flow"); r.press("f1"); tell(until(lambda: view() == "T", 10), "F1: the terminal"); time.sleep(4)
    r.shell("true"); raw_ = subprocess.run(["ffmpeg", "-v", "error", "-i", r.picture(), "-vf", "crop=248:20:0:260,format=gray", "-f", "rawvideo", "-"], check=True, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE).stdout
    tell("H" in ways and "W" not in ways[:ways.index("H")] and set(ways) <= {"L", "H", "W"} and len(raw_) == 4960 and max(raw_) > 100 and sum(v > 100 for v in raw_) < 1500, f"below the orb stands how things are ({sum(v > 100 for v in raw_)} bright pixels), and while somebody speaks it knows that: {ways}")
    # now with a voice
    put("/tmp/w", h.tone(500, .01, 20000).tobytes()[:192]); sh("cat /tmp/w /tmp/w /tmp/w /tmp/w /tmp/w > /tmp/ten"); put("/usr/bin/voice", FALSE.encode()); tell("rc 0" in sh("chmod 755 /usr/bin/voice; [ $(wc -c < /tmp/ten) = 960 ]; echo rc $?"), "a false voice is in its place")
    start = size(); feed("said-to-it.raw"); tell(until(lambda: size() > start + 9600, 60), "with a voice it speaks the answer"); tell("สวัสดีครับ" in sh("cat /tmp/voice-got"), "the voice has got the text of the answer")
    state = lambda: sh("cat /run/talk/show.is").strip(); asked = len(questions()); began = time.time(); feed("said-to-it.raw"); time.sleep(max(0, 8.5 - (time.time() - began)))
    tell(state() == "S", f"it still speaks {time.time() - began:.1f} s later, when the next sentence of 6 s is over"); until(lambda: state() == "L", 90)
    time.sleep(5); tell(len(questions()) == asked, "what it hears while it speaks is no order"); possible = get("possible"); loud = "claw.limit=-6.5" in sh("cat /proc/cmdline"); tell(1800 < possible <= 1900 if loud else 900 < possible <= 1000, f"the loudspeaker: {possible} mV possible at most, as the plan says ({'-6.5' if loud else 'nothing, so -12.5'} dB)")
    # held up for 2 s, three times: it begins again, and nobody has to start anew. What follows shows that it still hears and speaks
    who_ = sh("pidof hat").split()
    for _ in range(3): sh("killall -STOP hat; sleep 2; killall -CONT hat; sleep 1")
    tell(until(lambda: "it begins again" in sh("dmesg | grep hat: | tail -n 3"), 10) and sh("pidof hat").split() == who_ and len(who_) == 1, "the sound is held up for 2 s, three times: the same hat goes on")
    # the button: quiet, and it goes on listening
    sh("sed -i 's/-lt 1200/-lt 3000/' /usr/bin/voice"); start = size(); feed("said-to-it.raw"); until(lambda: size() > start + 9600, 60); press = lambda down: r.qmp("qom-set", path="/machine/peripheral/hat", property="button", value=down); press(True); time.sleep(.15); press(False)
    until(lambda: "TALK: quiet" in log(), 5); one_, _ = size(), time.sleep(1.5); tell("TALK: quiet" in log() and size() == one_ and state() == "L", f"the button: quiet, and it listens again (pressed at the HAT)")
    sh("sed -i 's/-lt 3000/-lt 50/' /usr/bin/voice"); time.sleep(1); asked = len(questions()); feed("said-to-it.raw"); tell(until(lambda: len(questions()) > asked, 40), "and the next sentence is an order again")
    until(lambda: state() == "L", 40)
    # the pages Flow and Debug: the button held for a second, or F2 and F3. All of the monitor is the orb, with large words over it
    def grey(name):                                            # the monitor, 1280x720, a byte each
        p = r.picture(); subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", p, f"/tmp/page-{name}.png"], check=True, stdin=subprocess.DEVNULL)
        return subprocess.run(["ffmpeg", "-v", "error", "-i", p, "-vf", "format=gray", "-f", "rawvideo", "-"], check=True, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE).stdout
    bright = lambda g, x, y, w, h_: sum(v > 150 for row in range(y, y + h_) for v in g[row * 1280 + x:row * 1280 + x + w])
    rows = lambda: sh("cat /run/talk/debug")
    def hold(seconds): press(True); time.sleep(seconds); press(False); time.sleep(.5)
    time.sleep(2); first = grey("terminal"); ways_ = [view()]; hold(1.8); ways_.append(view()); time.sleep(3); g = grey("debug"); d = rows(); hold(1.8); ways_.append(view())
    tell(ways_ == ["T", "D", "F"] and state() == "L", f"the button held for more than a second, twice: the next page each time, and nothing is muted ({' '.join(ways_)} {state()})")
    tell("ดวงจันทร์" in d and "microphones, 6." in d and "answer\t1first words after" in d and "สวัสดีครับ" in d and "end\t2exit 0" in d and "voice\t1gets the text after" in d and " MB free" in d, "the page Debug has the newest order step by step: " + " | ".join(l.replace("\t", " ")[:60] for l in d.splitlines() if "\t1" in l and not any("\u0e00" < c < "\u0e7f" for c in l)))
    tell(bright(g, 260, 0, 740, 500) > 1500 and bright(g, 0, 700, 1280, 20) == 0, f"it stands on the monitor in rows, and nothing of the terminal is left: {bright(g, 260, 0, 740, 500)} bright pixels")
    time.sleep(4); g = grey("flow"); w_ = words_(); tell("ดวงจันทร์" in w_ and "สวัสดีครับ" in w_ and w_.rstrip().endswith("."), "question and answer are on the page Flow")
    tell(bright(g, 76, 560, 1128, 110) > 1500 and bright(g, 0, 0, 200, 200) == 0, f"large letters below, and nothing of the terminal is left: {bright(g, 76, 560, 1128, 110)} and {bright(g, 0, 0, 200, 200)} bright pixels")
    hold(.2); tell(until(lambda: state() == "M", 5) and "ปิดเสียงอยู่" in words_(), "a short press when nobody speaks: muted, and the page says so")
    time.sleep(3); g = grey("muted"); asked = len(questions()); feed("said-to-it.raw"); time.sleep(6); tell(len(questions()) == asked and state() == "M", "muted, a sentence is no order")
    hold(.2); tell(until(lambda: state() == "L", 5) and "ฟังอยู่" in words_(), "once more, and it listens")
    r.press("f1"); tell(until(lambda: view() == "T", 10), "F1: the terminal"); time.sleep(6); again = grey("terminal-again"); a_, b_ = bright(first, 260, 0, 1020, 720), bright(again, 260, 0, 1020, 720)
    tell(a_ > 300 and abs(a_ - b_) < a_ / 5, f"it stands there as before: {a_} and {b_} bright pixels")
    r.press("f3"); tell(until(lambda: view() == "D", 10), "F3: the page Debug"); one_ = rows(); time.sleep(2.5); tell(rows() != one_, "its times go on")
    r.press("f2"); tell(until(lambda: view() == "F", 10), "F2: the page Flow")
    # a mouse behind the hub: an arrow on every page, the menu, the right button
    r.qmp("device_add", driver="usb-mouse", id="mouse", bus="usb-bus.0", port="1.3"); time.sleep(4); spot = lambda: sh("cat /run/talk/pointer").split()
    def step(*e): r.qmp("input-send-event", events=[{"type": "rel", "data": {"axis": a, "value": v}} for a, v in e]); time.sleep(.04)
    def to(x, y):                                              # first into the corner: a mouse knows only steps
        for _ in range(16): step(("x", -100), ("y", -100))
        while x or y: a, b_ = min(x, 90), min(y, 90); step(("x", a), ("y", b_)); x, y = x - a, y - b_
        time.sleep(.3)
    def click(which="left"):
        for down in (True, False): r.qmp("input-send-event", events=[{"type": "btn", "data": {"button": which, "down": down}}]); time.sleep(.15)
        time.sleep(.5)
    box = lambda g, x, y: [v for row in range(y, y + 20) for v in g[row * 1280 + x:row * 1280 + x + 13]]; white = lambda g, x, y: sum(v > 250 for v in box(g, x, y))
    to(200, 100); at_ = spot(); g = grey("mouse-flow"); tell(at_ == ["200", "100", "1"] and white(g, 200, 100) > 60, f"the mouse: an arrow on Flow, where it should be: {' '.join(at_)}, {white(g, 200, 100)} white pixels")
    time.sleep(3.5); g = grey("mouse-gone"); tell(spot()[-1] == "0" and white(g, 200, 100) == 0, "3 s later it is gone"); click(); tell(view() == "T", "left on Flow: back to the terminal")
    time.sleep(5); g0 = grey("mouse-before"); to(400, 508); g = grey("mouse-terminal"); time.sleep(3.6); g1 = grey("mouse-after"); tell(white(g, 400, 508) > 60 and box(g0, 400, 508) == box(g1, 400, 508), f"an arrow on the terminal, and what was under it comes back: {white(g, 400, 508)} white pixels")
    to(60, 330); g = grey("mouse-menu"); time.sleep(3.6); g1 = grey("mouse-menu-after"); tell(white(g, 60, 330) > 60 and box(g0, 60, 330) == box(g1, 60, 330) and bright(g1, 0, 310, 248, 120) > 100, f"an arrow on the menu, and the menu is whole again: {bright(g1, 0, 310, 248, 120)} bright pixels")
    to(60, 410); click(); time.sleep(1.5); g = grey("mouse-debug"); tell(view() == "D" and white(g, 60, 410) > 60 and bright(g, 1032, 310, 248, 120) > 100, f"left on Debug: that page, with the arrow and the menu ({view()})")
    to(1100, 330); click(); tell(view() == "F", "left on Flow in the menu of Debug: that page"); click("right"); one_ = until(lambda: state() == "M", 5); click("right"); tell(one_ and until(lambda: state() == "L", 5) and view() == "F", "right, twice: the microphones off and on, as with the button")
    # typed on the page Flow: an order, just as if somebody had said it
    r.type_("hellp"); r.press("backspace"); r.type_("o pi"); tell(until(lambda: "L2hello pi_" in words_(), 10) and "EN" in words_(), "what is typed stands there")
    r.press("esc"); tell(until(lambda: "hello pi" not in words_(), 10), "Esc when nothing is going on: the line is empty")
    asked = len(questions()); r.type_("hello flow ENTER"); tell(until(lambda: len(questions()) > asked, 40) and "hello flow" in questions()[-1], "Enter: the model gets it")
    until(lambda: state() == "L", 60); sh("sed -i 's/-lt 50/-lt 3000/' /usr/bin/voice"); n_ = log().count("TALK: quiet"); r.type_("again ENTER"); until(lambda: state() == "S", 40); r.press("esc"); tell(until(lambda: log().count("TALK: quiet") > n_ and state() == "L", 10), "Esc while it speaks: quiet, like the button")
    sh("sed -i 's/-lt 3000/-lt 50/' /usr/bin/voice"); r.press("f1"); until(lambda: view() == "T", 10)
    asked = len(questions()); feed("said-to-it.raw"); tell(until(lambda: len(questions()) > asked, 40), "and a sentence is an order again"); until(lambda: state() == "L", 40)
    # every sentence leaves a line that says why it is no order, never what it was. And a long one waits for the button
    n_ = lambda s: log().count(s); all_ = (r.RUN / "said-to-it.raw").read_bytes(); rate = 192000; none = bytes(3 * rate); r.press("f2"); until(lambda: view() == "F", 10)
    # Half a word: whether the ears make 3 letters of it or 9 depends on a hint of noise (tried on this computer). So several, until one is too short; the limit itself is in a unit test
    from_ = float(sh("cut -d' ' -f1 /proc/uptime")); since = lambda: [l for l in sh("dmesg | grep -E 'TALK|hat:'").splitlines() if float(l[1:l.index("]")]) > from_]      # by the clock, not by counting: the log drops its oldest lines
    asked = len(questions()); short_ = lambda: [l for l in since() if "too short" in l]
    for a_, b_ in ((3.5, 4.1), (2.6, 3.1), (2.5, 2.8), (3.5, 4.1), (2.6, 3.1), (2.5, 2.8)):
        (r.RUN / "bit.raw").write_bytes(bytes(rate) + all_[int(a_ * rate) & ~3:int(b_ * rate) & ~3] + none); feed("bit.raw"); time.sleep(3)
        if short_(): break
    until(lambda: state() == "L", 40); orders_ = [l for l in since() if "TALK: order " in l and ": an" not in l and ": no" not in l]
    tell(short_() and until(lambda: len(questions()) - asked == len(orders_), 10), f"a bit of a sentence is no order, and the log says why: {[l.split('TALK: ')[-1] for l in since() if 'TALK' in l]}")
    sh("sed -i 's/-lt 50/-lt 3000/' /usr/bin/voice"); r.type_("speak ENTER"); until(lambda: state() == "S", 40); feed("said-to-it.raw"); tell(until(lambda: n_("it spoke itself") > 0, 20), "what it hears while it speaks: the log says so"); r.press("esc"); sh("sed -i 's/-lt 3000/-lt 50/' /usr/bin/voice"); until(lambda: state() == "L", 20); time.sleep(1)
    # 67 s without a pause, as in claw-pi: only the pieces of 20 ms that are loud. The ears can keep 20 s, so they cut it four times
    bits = [all_[i:i + 3840] for i in range(0, len(all_) - 3840, 3840)]; high = [max(map(abs, array.array("h", p))) for p in bits]; said_ = b"".join(p for p, v in zip(bits, high) if v > max(high) / 30)
    (r.RUN / "long.raw").write_bytes(bytes(rate) + (said_ * (67 * rate // len(said_) + 1))[:67 * rate] + none); asked = len(questions()); feed("long.raw"); held_ = until(lambda: "it waits for the button" in log(), 60); g = grey("long"); tell(held_ and "กดปุ่มเพื่อส่ง" in words_() and len(questions()) == asked, f"67 s of speech wait for the button: {words_().splitlines()[0]}")
    r.button(True); time.sleep(.2); r.button(False); tell(until(lambda: len(questions()) > asked, 40) and n_("TALK: muted") % 2 == 0 and state() != "M", "the button sends it, and does not mute"); until(lambda: state() == "L", 60)
    (r.RUN / "long.raw").write_bytes(bytes(rate) + (said_ * (185 * rate // len(said_) + 1))[:185 * rate] + none); asked = len(questions()); feed("long.raw"); tell(until(lambda: "too long, nothing of it goes out" in log(), 40) and len(questions()) == asked, "more than three minutes: nothing of it goes out, and the log says so")
    # the hour is used up: the line of the terminal and the page Flow say so, and until when
    r.inside("pkill", "-f", "tools/pass-on.py"); time.sleep(1); r.pass_on(1); r.press("f2"); until(lambda: view() == "F", 10); line_ = lambda: sh("cat /run/state/line")
    asked = len(questions()); r.type_("one ENTER"); until(lambda: len(questions()) > asked, 40); until(lambda: state() == "L", 60); r.type_("two ENTER"); full_ = until(lambda: "ชั่วโมงนี้แล้ว" in words_(), 40); g = grey("hour-is-full")
    due = [time.strftime("%H:%M", time.gmtime(time.time() + 7 * 3600 + 3600 + s)) for s in (-60, 0, 60)]; tell(full_ and any(d in words_() for d in due) and any("door: enough for this hour, until " + d in line_() for d in due) and len(questions()) == asked + 1, f"the hour is used up: Flow and the line say it, and until when: {line_().strip()}")
    r.inside("pkill", "-f", "tools/pass-on.py"); time.sleep(1); r.pass_on(); tell(until(lambda: "door: there" in line_(), 45), "and when there is room again, the line says that, too"); asked = len(questions()); r.type_("three ENTER"); tell(until(lambda: len(questions()) > asked, 40) and until(lambda: "ชั่วโมงนี้แล้ว" not in words_(), 10), "and the next order is answered"); until(lambda: state() == "L", 60); r.press("f1"); until(lambda: view() == "T", 10)
    print("     " + "\n     ".join(sh("dmesg | grep 'orb:'").splitlines()[-4:]), flush=True)
    # the real voice. How quick it is, this emulator cannot say
    if real:
        speaks = lambda: sh("ps -o args | grep -c '^[/]usr/bin/voice'").strip()
        sh("mv /usr/bin/voice.real /usr/bin/voice"); start = size(); feed("said-to-it.raw"); tell(until(lambda: state() == "S", 60) and until(lambda: state() == "L", 120), "the real voice says the answer, to its end")
        time.sleep(1); rest = raw.read_bytes()[start & ~3:]; got = array.array("h", rest[:len(rest) & ~3])        # in mV at the loudspeaker
        parts = [max(map(abs, got[i:i + 9600:2])) for i in range(0, len(got) - 9600, 9600)]; heard = sum(p > 50 for p in parts) / 10
        tell(3 < heard < 10 and max(parts) <= possible, f"all of it: {heard:.1f} s of voice (about 4 are right), the loudest {max(parts)} of {possible} mV"); tell(speaks() == "0" and "voice has failed" not in log(), "and no voice is left behind")
        print("     " + sh("free -m | head -2 | tail -1").strip(), flush=True)
    else: print("     this root has no voice of its own: ./build voice", flush=True)
    words = sh("dmesg; cat /proc/[0-9]*/cmdline | tr '\\0' ' '"); tell("ดวง" not in words and "สวัสดี" not in words, "no word of question or answer in the log, nor in a program that still runs")
    ended = [l for l in log().splitlines() if "has ended" in l]; stops = sh("dmesg | grep -c 'has stopped'").strip()
    tell(not ended, f"until here no part has ended, the sound has stopped {stops} times: {ended or ''}")
    sh("killall listen"); tell(until(lambda: log().count("TALK: listening") == 2 + len(ended), 20) and "listen has ended" in log(), "a part that ends: all of it begins again")
    mem = {l.split()[1].split("/")[-1]: l.split()[0] for l in sh("ps -o rss,args | grep -E '[/]usr/bin/(hat|listen|orb)'").splitlines() if len(l.split()) > 1}; print(f"     memory: {mem}; {sh('free -m | head -2 | tail -1')}", flush=True)
    if bad: print("     what hat says:\n" + sh("dmesg | grep -E 'hat:|HAT|TALK: hat'"), flush=True)
    print(f"{bad} BAD", flush=True); return bad > 0


if __name__ == "__main__": sys.exit(main())
