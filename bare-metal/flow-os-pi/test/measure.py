#!/usr/bin/env python3
"""measure.py: does tools/measure.py give the right advice? Its table of issue #127, with numbers as a Pi could have them"""
import http.server, importlib.util, json, pathlib, subprocess, sys, threading

there = pathlib.Path(__file__).resolve().parent.parent / "tools/measure.py"
spec = importlib.util.spec_from_file_location("tool", there)
tool = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(tool)
failed = 0


def says(what, wants, hz, fps, wanted=60, held=None, first=None, log="", **look):
    global failed
    looks = [{"weak": 0, "hot": 0, "turn": 1000 / hz if hz else None, "wanted": wanted, **look}]
    said = tool.advice([{"quiet": first or fps}, {"quiet": fps, "held": held}], looks, log)
    good = len(said) == len(wants) and all(w in s for w, s in zip(wants, said))
    failed |= not good
    print("ok" if good else "FAILED", what + ("" if good else f": {said}"))


FAST, LESS, TREMBLES = "as fast as wanted", "too much work", "it trembles"
for hz, fps, turns in (60, 60, 1), (59.94, 59.9, 1), (50, 50, 1), (30, 30, 1), (72, 36, 2), (75, 37.5, 2), (85, 42.5, 2), (100, 50, 2), (120, 60, 2), (144, 48, 3):
    says(f"{hz} Hz: {fps} pictures a second are all that it can get", [FAST], hz, fps, held={turns: 100.0})
says("fps = 30 in flow.txt, and it gets them", [FAST], 60, 30, 30, {2: 100.0})
says("nobody knows how fast the monitor is", [FAST], None, 60)
says("60 Hz, 45 a second: one turn, two turns", [TREMBLES], 60, 45, held={1: 66.7, 2: 33.3})
says("the same from an older version, which does not count the turns", [TREMBLES], 60, 45)
says("120 Hz, 40 a second, each for three turns: slow, but steady", [LESS], 120, 40, held={3: 99.2, 4: 0.8})
says("60 Hz, 30 a second", [LESS], 60, 30, held={2: 100.0})
says("75 Hz, 25 a second", [LESS], 75, 25, held={3: 100.0})
says("nobody was quiet", ["No picture was counted"], 60, None)
says("a weak power supply", ["Too little voltage", FAST], 60, 60, held={1: 100.0}, weak=3)
says("slower after ten minutes, and hot", ["and it is too hot", LESS], 60, 30, held={2: 100.0}, first=60, hot=2)

says("a card whose config.txt slows down the way to the memory", ["enable_uart=1", LESS], 60, 30, held={2: 100.0}, core=250, board="Raspberry Pi 3 Model A+")
says("the usual clock", [FAST], 60, 60, held={1: 100.0}, core=400, board="Raspberry Pi 3 Model A+")


class Cut(http.server.BaseHTTPRequestHandler):
    """A played Pi. Its second answer and its log end too early, as when somebody goes out of the reach of the Wi-Fi"""
    asked = 0

    def do_GET(self):
        Cut.asked += 1
        spent = 100 + 2 * Cut.asked
        text = json.dumps({"version": "v1", "board": "Raspberry Pi 3 Model A+", "up": spent, "temperature": 48, "sound": {"speaking": False}, "speech": {"by": []},
                           "screen": {"width": 1280, "height": 720, "fps": 60, "ms": 11, "cell": 8}}).encode()
        self.send_response(200)
        self.send_header("Content-Length", len(text))
        self.end_headers()
        self.wfile.write(text[:50] if Cut.asked == 2 or self.path == "/log" else text)

    def log_message(self, *_): pass


played = http.server.HTTPServer(("127.0.0.1", 0), Cut)
threading.Thread(target=played.serve_forever, daemon=True).start()
r = subprocess.run([sys.executable, "-B", there, f"127.0.0.1:{played.server_port}", "0.1"], capture_output=True, text=True)
good = r.returncode == 0 and "1 lost" in r.stdout and "| after the start | 60.0 |" in r.stdout
failed |= not good
print("ok" if good else "FAILED", "an answer that is cut off is lost, and the table comes all the same" + ("" if good else f": {r.stdout[-300:]}{r.stderr[-300:]}"))
sys.exit(failed)
