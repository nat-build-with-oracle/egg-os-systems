#!/usr/bin/env python3
"""tools/claw-say.py against a false Home Assistant on this computer. No sound, no token of anybody"""
import http.server, json, os, pathlib, subprocess, sys, tempfile, threading, unittest
LAB = pathlib.Path(__file__).resolve().parents[1]; TOKEN = "false.token-1234567890"


class House(http.server.BaseHTTPRequestHandler):
    def do(self, body=b""):
        s = self.server; s.asked.append((self.command, self.path, self.headers.get("Authorization"), json.loads(body) if body else None)); status, said = 200, []
        if s.moved: self.send_response(302); self.send_header("Location", f"http://127.0.0.1:{s.server_port}/elsewhere"); self.end_headers(); return
        if self.headers.get("Authorization") != f"Bearer {TOKEN}": status, said = 401, {"message": "Unauthorized"}
        elif self.path == "/api/states": said = [{"entity_id": e, "state": "idle", "attributes": {"friendly_name": "x"}} for e in ["light.kitchen", *s.satellites]]
        elif self.path != "/api/services/assist_satellite/announce": status, said = 404, {}
        elif json.loads(body)["entity_id"] not in s.satellites: status, said = 400, {}
        out = json.dumps(said).encode(); self.send_response(status); self.send_header("Content-Length", str(len(out))); self.end_headers(); self.wfile.write(out)
    def do_GET(self): self.do()
    def do_POST(self): self.do(self.rfile.read(int(self.headers["Content-Length"])))
    def log_message(self, *_): pass


class Test(unittest.TestCase):
    def setUp(self):
        self.house = http.server.ThreadingHTTPServer(("127.0.0.1", 0), House); self.house.asked, self.house.satellites, self.house.moved = [], ["assist_satellite.lite"], False
        threading.Thread(target=self.house.serve_forever, daemon=True).start(); self.dir = tempfile.TemporaryDirectory(); self.file = pathlib.Path(self.dir.name) / "ha-token"; self.file.write_text(TOKEN + "\n"); self.file.chmod(0o600)
    def tearDown(self): self.house.shutdown(); self.house.server_close(); self.dir.cleanup()
    def say(self, words="", *more, url=None):
        r = subprocess.run([sys.executable, "-B", LAB / "tools/claw-say.py", "--token-file", self.file, "--url", url or f"http://127.0.0.1:{self.house.server_port}", *more], input=words, capture_output=True, text=True); self.assertNotIn(TOKEN, r.stdout + r.stderr); return r
    def said(self): return [a[3] for a in self.house.asked if a[0] == "POST"]

    def test_it_says_it(self): r = self.say("พร้อมแล้วครับ\n"); self.assertEqual((r.returncode, self.said()), (0, [{"entity_id": "assist_satellite.lite", "message": "พร้อมแล้วครับ", "preannounce": False}]), r.stderr)
    def test_find_and_check_make_no_sound(self): self.assertIn("assist_satellite.lite", self.say("", "--find").stdout); self.assertNotIn("light.", self.say("", "--find").stdout); self.assertEqual(self.say("", "--check").stdout, "ready: assist_satellite.lite\n"); self.assertEqual(self.said(), [])
    def test_two_satellites(self): self.house.satellites.append("assist_satellite.other"); self.assertIn("which satellite?", self.say("x y").stderr); self.assertEqual(self.said(), []); self.assertEqual(self.say("ครับ", "--satellite", "assist_satellite.other").returncode, 0)
    def test_no_token(self): self.file.unlink(); r = self.say("ครับ"); self.assertEqual((r.returncode, self.house.asked), (1, [])); self.assertIn("there is no token yet", r.stderr)
    def test_others_can_read_it(self): self.file.chmod(0o644); self.assertIn("chmod 600", self.say("ครับ").stderr); self.assertEqual(self.house.asked, [])
    def test_wrong_token(self): self.file.write_text("another"); self.assertIn("does not take this token", self.say("ครับ").stderr)
    def test_not_through_the_open_network(self): self.assertIn("only with https", self.say("ครับ", url="http://house.example:8123").stderr); self.assertEqual(self.house.asked, [])
    def test_no_redirect(self): self.house.moved = True; self.assertEqual(self.say("ครับ", "--satellite", "assist_satellite.lite").returncode, 1); self.assertNotIn("/elsewhere", [a[1] for a in self.house.asked])
    def test_nothing_and_too_much(self): self.assertEqual(self.say(" …\n").returncode, 1); self.assertEqual(self.said(), []); self.say("ก ข\x1b[31m" * 300); self.assertLessEqual(len(self.said()[0]["message"]), 400); self.assertNotIn("\x1b", self.said()[0]["message"])
    def test_sixty_an_hour(self): (self.file.parent / "ha-said").write_text("\n".join([str(__import__("time").time() - 60)] * 60)); self.assertIn("60 times", self.say("ครับ").stderr); self.assertEqual(self.said(), [])


if __name__ == "__main__": unittest.main()
