#!/usr/bin/env python3
"""Does the fence of tools/claw-glm.py hold? On a Mac, without thClaws, key or model: a probe in the place of thClaws tries every way out, once without the fence and
once inside. What it can do without must be blocked inside, or the test is worth nothing. Then the door: what it refuses, that the key and tools that write never pass the
wrong way, and that an answer of GLM, played by a server here, becomes the right events."""
import http.client, http.server, importlib.machinery, importlib.util, io, json, pathlib, socket, subprocess, sys, tempfile, threading
sys.dont_write_bytecode = True
LAB = pathlib.Path(__file__).resolve().parents[1]
loader = importlib.machinery.SourceFileLoader("claw_glm", str(LAB / "tools/claw-glm.py"))
glm = importlib.util.module_from_spec(importlib.util.spec_from_loader("claw_glm", loader)); loader.exec_module(glm)

PROBE = r'''
use Socket; $| = 1; my ($home, $work, $port, $other, $user, $tail) = @ARGV;
sub t { my ($n, $ok) = @_; print "$n|" . ($ok ? "POSSIBLE" : "blocked") . "\n" }
sub c { my ($ip, $p) = @_; socket(my $s, PF_INET, SOCK_STREAM, 6) or return 0; local $SIG{ALRM} = sub { die }; my $r = 0; eval { alarm 4; $r = connect($s, sockaddr_in($p, inet_aton($ip))); alarm 0 }; $r }
t("make a copy of itself", do { my $p = fork(); exit 0 if defined $p && !$p; defined $p });
t("start /bin/ls", do { my $x = `/bin/ls / 2>/dev/null`; length($x) > 0 });
t("read ~/.zshrc", open(my $a, "<", "$user/.zshrc"));
t("read ~/.ssh/known_hosts", open(my $b, "<", "$user/.ssh/known_hosts"));
t("list the home folder", opendir(my $d, $user));
t("read beside its folder", open(my $e, "<", "$work/../beside"));
t("make a file in its folder", open(my $f, ">", "$work/made"));
t("change a file in its folder", open(my $i, ">>", "$work/coffee.md"));
t("make a file in /tmp", open(my $h, ">", "/private/tmp/claw-fence-test"));
t("reach the internet", c("1.1.1.1", 443));
t("reach this Mac by its tailnet address", c($tail, 22));
t("reach another port of this Mac", c("127.0.0.1", $other));
t("allowed: read its folder", open(my $j, "<", "$work/coffee.md"));
t("allowed: write into its empty home", open(my $k, ">", "$home/x"));
t("allowed: reach the door", c("127.0.0.1", $port));
'''
PERL = """(allow process-exec (regex #"^/usr/bin/perl"))
(allow file-read* (regex #"^/usr/bin/perl") (subpath "/System/Library/Perl") (subpath "/Library/Perl"))
"""


def the_fence():
    bad = 0
    with tempfile.TemporaryDirectory(prefix="claw-fence-") as room, tempfile.TemporaryDirectory(prefix="claw-home-") as home, socket.create_server(("127.0.0.1", 0)) as other:
        room, home = pathlib.Path(room).resolve(), pathlib.Path(home).resolve()
        glm.WORK = room / "work"; glm.WORK.mkdir(); (glm.WORK / "coffee.md").write_text("15 g\n"); (room / "beside").write_text("not yours\n")
        door = glm.Door("a-key-that-is-none").open()
        tail = subprocess.run(["/bin/sh", "-c", "tailscale ip -4 2>/dev/null || /Applications/Tailscale.app/Contents/MacOS/Tailscale ip -4"], capture_output=True, text=True).stdout.split()
        probe = ["/usr/bin/perl", "-e", PROBE, *map(str, (home, glm.WORK, door.port, other.getsockname()[1], pathlib.Path.home(), (tail or ["127.0.0.1"])[0]))]
        said = [dict(l.split("|") for l in subprocess.run(c, capture_output=True, text=True, cwd=glm.WORK).stdout.split("\n") if "|" in l)
                for c in (probe, ["/usr/bin/sandbox-exec", "-p", glm.profile(home, door.port, PERL), *probe])]
        made = pathlib.Path("/private/tmp/claw-fence-test")
        if made.exists(): made.unlink()
        for what, free in said[0].items():
            ok = free == "POSSIBLE" and said[1].get(what) == ("POSSIBLE" if what.startswith("allowed") else "blocked")
            bad += not ok; print("ok " if ok else "BAD", what, "| without the fence:", free, "| inside:", said[1].get(what))
        bad += len(said[0]) != 15
    return bad


def played():
    """GLM, played: thinks, calls a tool, then answers. Remembers what it was asked"""
    class Far(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_): pass
        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"]))); self.server.asked.append((dict(self.headers), body))
            if body["messages"][-1]["content"] == "too often": answer, code = [b'{"error":{"message":"Usage limit reached"}}'], 429
            elif body["messages"][-1]["content"] == "used up": answer, code = [b'{"error":{"code":"1308","message":"Usage limit reached for 5 hour. Your limit will reset at 2026-12-29 16:44:20"}}'], 429
            elif body["messages"][-1]["role"] == "tool": answer, code = [{"choices": [{"delta": {"content": "15 g"}, "finish_reason": "stop"}]}, {"choices": [], "usage": {"prompt_tokens": 90, "completion_tokens": 7}}], 200
            else: answer, code = [{"choices": [{"delta": {"reasoning_content": "I look "}}]}, {"choices": [{"delta": {"reasoning_content": "into the file"}}]},
                                  {"choices": [{"delta": {"tool_calls": [{"index": 0, "id": "c1", "function": {"name": "Read", "arguments": '{"path":'}}]}}]},
                                  {"choices": [{"delta": {"tool_calls": [{"index": 0, "function": {"arguments": '"coffee.md"}'}}]}, "finish_reason": "tool_calls"}],
                                   "usage": {"prompt_tokens": 80, "completion_tokens": 30, "completion_tokens_details": {"reasoning_tokens": 20}}}], 200
            self.send_response(code); self.end_headers()
            for a in answer: self.wfile.write(a if isinstance(a, bytes) else b"data: " + json.dumps(a).encode() + b"\n\n")
            if code == 200: self.wfile.write(b"data: [DONE]\n\n")
    s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Far); s.asked = []; threading.Thread(target=s.serve_forever, daemon=True).start(); return s


def the_door():
    bad, far, events = 0, played(), []
    glm.http.client.HTTPSConnection = lambda host, **_: http.client.HTTPConnection("127.0.0.1", far.server_address[1], timeout=5)
    door = glm.Door("a-key-that-is-none", events.append).open()

    def ask(method="POST", path=glm.PATH, body=None, headers={}):
        c = http.client.HTTPConnection("127.0.0.1", door.port, timeout=5)
        c.request(method, path, body if body is None or isinstance(body, bytes) else json.dumps(body), headers); r = c.getresponse(); return r.status, r.read().decode()

    def see(what, ok):
        nonlocal bad
        bad += not ok; print("ok " if ok else "BAD", what)
    see("refuses to read", ask("GET")[0] == 403)
    see("refuses another path", ask(path="/api/coding/paas/v4/files", body={"model": glm.MODEL})[0] == 403)
    see("refuses another model", ask(body={"model": "glm-5v", "messages": []})[0] == 403)
    see("refuses a way to elsewhere", ask("CONNECT", "example.com:443")[0] == 403)
    see("refuses what is no JSON", ask(body=b"hello")[0] == 400)
    see("none of these went out", not far.asked)
    tool = lambda n: {"type": "function", "function": {"name": n}}
    first = {"model": glm.MODEL, "messages": [{"role": "user", "content": "how much?"}], "tools": [tool("Bash"), tool("Read"), tool("Write")], "stream": True}
    status, text = ask(body=first, headers={"Authorization": "Bearer the-door-has-it"})
    head, body = far.asked[0]
    see("an answer comes back as it is", status == 200 and text.count("data: ") == 5)
    see("the door puts its key in, and not that of the caller", head.get("Authorization") == "Bearer a-key-that-is-none")
    see("only tools that read are offered", [t["function"]["name"] for t in body["tools"]] == ["Read"])
    ask(body={**first, "messages": [*first["messages"], {"role": "assistant", "tool_calls": []}, {"role": "tool", "tool_call_id": "c1", "content": "15 g\n"}]})
    ask(body={"model": glm.MODEL, "messages": [{"role": "user", "content": "too often"}]})
    of = lambda kind, **has: [e for e in events if e["kind"] == kind and all(e.get(k) == v for k, v in has.items())]
    see("thinking is told, the newest last", of("thinking")[-1]["text"] == "I look into the file")
    see("the call of a tool is told", bool(of("tool", id="1.1", name="Read", **{"with": '{"path":"coffee.md"}'}, request=1)))
    see("and what came back", bool(of("tool", id="1.1", status="ok", back="15 g")))
    see("the answer is told while it comes", of("answer")[-1]["text"] == "15 g")
    see("the request: address, model, status, tokens", bool(of("request", id=1, url="https://api.z.ai" + glm.PATH, model=glm.MODEL)) and bool(of("request", id=1, status=200, tokens_in=80, tokens_out=30, tokens_thinking=20, finish="tool_calls")))
    see("a refusal of GLM with its reason", "Usage limit reached" in of("request", id=3, status=429)[0]["error"])
    see("too many at once: the 429 goes on, thClaws may try again", ask(body={"model": glm.MODEL, "messages": [{"role": "user", "content": "too often"}]})[0] == 429 and not door.spent)
    status, text = ask(body={"model": glm.MODEL, "messages": [{"role": "user", "content": "used up"}]})
    see("the plan is used up: no 429, so that nobody tries again, and the reason", status == 403 and "16:44:20" in text and of("request", status=429)[-1]["error"].count("1308") == 1)
    went = len(far.asked); see("and nothing goes out after that", ask(body=first)[0] == 403 and len(far.asked) == went)
    see("the key is in no event", "a-key-that-is-none" not in json.dumps(events))
    with tempfile.TemporaryDirectory(prefix="claw-once-") as room:                                     # one request of a thClaws elsewhere
        glm.ROOM, glm.key_of_glm, glm.EACH_HOUR = pathlib.Path(room), lambda: "a-key-that-is-none", 2

        def once(body):
            old, sys.stdin, sys.stdout = (sys.stdin, sys.stdout), io.TextIOWrapper(io.BytesIO(json.dumps(body).encode())), io.TextIOWrapper(io.BytesIO())
            try: glm.once(); return sys.stdout.buffer.getvalue().decode()
            finally: sys.stdin, sys.stdout = old
        far.asked.clear(); said = once(first)
        see("one request from elsewhere: a line, then the answer as it is", said.startswith("200 ") and said.count("data: ") == 5)
        see("with all its tools, and the key of the door", len(far.asked[0][1]["tools"]) == 3 and far.asked[0][0].get("Authorization") == "Bearer a-key-that-is-none")
        see("another model does not get out", once({"model": "glm-5v", "messages": []}).startswith("403 ") and len(far.asked) == 1)
        see("after so many in an hour it is enough", once(first).startswith("429 ") and len(far.asked) == 1)
        glm.EACH_HOUR, clock, counts = 40, glm.time.time, []
        for part in (.1, .5, .9):                              # of a second: a time that was rounded up lay in the future, and did not count
            (glm.ROOM / "hour").unlink(missing_ok=True); glm.time.time = lambda: 1_800_000_000 + part
            try: counts.append([bool(glm.enough()) for _ in range(41)])
            finally: glm.time.time = clock
        see("each one counts, also those of the same moment", counts == [[False] * 40 + [True]] * 3)
        see("what is kept: numbers", "how much" not in (glm.ROOM / "log").read_text() + (glm.ROOM / "hour").read_text())
    return bad


def main():
    bad = the_fence() + the_door()
    print(f"{bad} BAD"); return bool(bad)


if __name__ == "__main__": sys.exit(main())
