#!/usr/bin/env python3
"""tools/pass-on.py against a door of its own: what goes through, what does not, and that nothing of it stands in the log."""
import http.client, os, pathlib, shlex, subprocess, sys, tempfile, time
TOOL = pathlib.Path(__file__).resolve().parent.parent / "tools/pass-on.py"
TOKEN, bad = "t" * 40, 0


def check(what, right):
    global bad
    print("ok " if right else "BAD", what); bad += not right


DOOR = """import sys, time
body = sys.stdin.buffer.read(); open(sys.argv[1], "ab").write(body + b"|")
if b"broken" in body: sys.exit("secret-error")
if b"slow" in body: time.sleep(9)
print("200 text/event-stream"); print("data: one\\n", flush=True); time.sleep(.6); print("data: secret-answer\\n")"""


def ask(port, body=b'{"secret":"question"}', path="/api/coding/paas/v4/chat/completions", token=TOKEN, method="POST"):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=5); c.request(method, path, body, {"Authorization": "Bearer " + token}); r = c.getresponse()
    begin = time.monotonic(); first = r.read1(100); early = time.monotonic() - begin; return r.status, first + r.read(), early


def start(folder, *more, only="127.0.0.1"):
    f = pathlib.Path(folder) / "token"; f.write_text(TOKEN); f.chmod(0o600)
    p = subprocess.Popen([sys.executable, TOOL, "--door", shlex.join([sys.executable, "-c", DOOR, folder + "/seen"]), "--token", f, "--only", only, "--listen", "127.0.0.1:0", *more], stdout=subprocess.PIPE, text=True)
    return p, int(p.stdout.readline().split("port ")[1].split(",")[0])


with tempfile.TemporaryDirectory() as t:
    p, port = start(t, "--hour", "5", "--limit", "2"); seen = lambda: (pathlib.Path(t) / "seen").read_bytes()
    status, text, early = ask(port)
    check("a question goes to the door, and the answer comes back", status == 200 and text == b"data: one\n\ndata: secret-answer\n\n" and seen() == b'{"secret":"question"}|')
    check("the answer comes piece by piece", early < .4)
    n = seen()
    check("a wrong token", ask(port, token="x" * 40)[0] == 401); check("another path", ask(port, path="/v1/models")[0] == 404)
    check("a way out of the path", ask(port, path="/api/coding/paas/v4/chat/completions/../../x")[0] == 404); check("GET", ask(port, None, method="GET")[0] == 405)
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=5); c.putrequest("POST", "/api/coding/paas/v4/chat/completions"); c.putheader("Authorization", "Bearer " + TOKEN); c.putheader("Content-Length", "9999999"); c.endheaders()
    check("longer than 1 MB", c.getresponse().status == 413)
    check("none of these reached the door", seen() == n)
    check("a door that fails", ask(port, b"broken")[0] == 502); check("a door that hangs", ask(port, b"slow")[0] == 502)
    big = b"x" * 900000; ask(port, big); check("a long question arrives whole", big + b"|" in seen())
    ask(port); check("more than the hour allows", ask(port)[0] == 429)
    p.terminate(); log = p.stdout.read(); check("no word and no token in the log", "secret" not in log and "ttt" not in log and "200" in log)
    p, port = start(t, only="192.0.2.1")
    try: ask(port); other = False
    except (OSError, http.client.HTTPException): other = True
    check("another computer is hung up on", other); p.terminate()
    os.chmod(t + "/token", 0o644)
    r = subprocess.run([sys.executable, TOOL, "--door", "true", "--token", t + "/token", "--only", "a", "--listen", "127.0.0.1:0"], capture_output=True, text=True); check("a token that others can read", r.returncode and "chmod" in r.stderr)
sys.exit(bad > 0)
