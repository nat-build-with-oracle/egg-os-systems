#!/usr/bin/env python3
"""tools/rtc_door.py on this computer, alone and through the bridge: no Pi and no browser. Both together: prove browser"""
import http.client, json, pathlib, re, subprocess, sys, tempfile, threading, time, unittest
LAB = pathlib.Path(__file__).resolve().parents[1]
OFFER = dict(name="ab+/", password="p+/" + "x" * 21, fingerprint="ab" * 32, picture=102, sound=0)


class Test(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory(prefix="door-", dir="/tmp"); self.d = d = pathlib.Path(self.dir.name); self.all = []
        for name, *more in (("door", "rtc_door.py", "--socket", d / "s/r", "--port", "0"), ("bridge", "bridge.py", "--ears", f"ears=unix:{d}/none", "--command", "true", "--only", "127.0.0.1", "--listen", "127.0.0.1:0", "--rtc", d / "s/r")):
            with open(d / name, "w") as log: self.all.append(subprocess.Popen([sys.executable, "-Bu", LAB / "tools" / more[0], *more[1:]], stdout=log, stderr=log))
        end = time.time() + 10
        while not all("Ready" in (d / n).read_text() for n in ("door", "bridge")):
            if time.time() > end: raise AssertionError((d / "door").read_text() + (d / "bridge").read_text())
            time.sleep(.02)
        self.page = int(re.search(r"page on port (\d+)", (d / "door").read_text())[1]); self.port = int(re.search(r"Ready\..* http://127\.0\.0\.1:(\d+)/", (d / "bridge").read_text())[1])

    def tearDown(self):
        for p in self.all: p.terminate(), p.wait()
        self.dir.cleanup()

    def get(self, port, path, method="GET", body=None, **head):
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=30); c.request(method, path, body, head); r = c.getresponse(); return r.status, r.read()

    def pi(self, path): return json.loads(self.get(self.port, path)[1])["text"]
    def browser(self, offer=OFFER, origin=None): return self.get(self.page, "/rtc", "POST", json.dumps(offer), Origin=origin or f"http://127.0.0.1:{self.page}")

    def test_the_two_find_each_other(self):
        got = []
        def pi():
            got.append(self.pi("/rtc?state=waits")); got.append(self.pi(f"/rtc?answer={got[0].split()[1]},n-_m,pw-_{'y' * 20},{'cd' * 32},192.0.2.9,8905,123,456"))
        t = threading.Thread(target=pi); t.start(); time.sleep(.3); status, said = self.browser(); t.join()
        self.assertRegex(got[0], r"^offer [0-9a-f]{8} ab-_ p-_x{21} (ab){32} 102 0$"); self.assertEqual(got[1], "ok")
        self.assertEqual((status, json.loads(said)), (200, dict(name="n+/m", password="pw+/" + "y" * 20, fingerprint=":".join(["CD"] * 32), address="192.0.2.9", port=8905, picture=123, sound=456)))
        log = (self.d / "door").read_text(); self.assertIn("somebody looks", log); self.assertNotIn("pw", log); self.assertNotIn("n+/m", log)

    def test_the_pi_says_no(self):
        def pi(): self.pi(f"/rtc?answer={self.pi('/rtc?state=waits').split()[1]},no")
        t = threading.Thread(target=pi); t.start(); time.sleep(.2); self.assertIn("error", json.loads(self.browser()[1])); t.join()

    def test_no_pi(self): begin = time.time(); self.assertIn("error", json.loads(self.browser()[1])); self.assertLess(time.time() - begin, 8)
    def test_nobody_wants_to(self): begin = time.time(); self.assertEqual(self.pi("/rtc?state=waits"), ""); self.assertGreater(time.time() - begin, 6)

    def test_only_the_page_may_ask(self):
        self.assertEqual(self.browser(origin="https://elsewhere.example")[0], 403)
        for wrong in ({}, {**OFFER, "name": "a b c d"}, {**OFFER, "fingerprint": "zz" * 32}, {**OFFER, "password": "x"}, {**OFFER, "picture": "1; rm"}, []): self.assertEqual(self.browser(wrong)[0], 400, wrong)

    def test_the_page_and_nothing_else(self):
        self.assertIn(b"</html>", self.get(self.page, "/")[1]); self.assertEqual(self.get(self.page, "/pi.js")[0], 200)
        for path in ("/../README.md", "/index.html/../../README.md", "/%2e%2e/README.md", "/pi.js/", "/rtc", "//etc/passwd"): self.assertEqual(self.get(self.page, path)[0], 404, path)

    def test_the_door_is_gone(self): self.all[0].terminate(); self.all[0].wait(); self.assertEqual(self.pi("/rtc?state=waits"), "")


if __name__ == "__main__":
    unittest.main()
