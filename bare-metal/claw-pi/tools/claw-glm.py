#!/opt/homebrew/bin/python3 -I
"""thClaws OS: one question on standard input -> the answer of the real thClaws through GLM (hatcher, #79, #93).

--allowed-tools of thClaws 0.9.4 does not hold (tried 29 Dec 2026: it ran Bash and wrote files). So macOS holds it, whatever the model wants:
  - it can start no other program and no copy of itself,
  - it reads its own program, the system's libraries and the folder "work", nothing else of this Mac,
  - it writes only into an empty folder that is gone afterwards,
  - it reaches one place, a door in this process, which lets one kind of request through to one address: POST, chat completions of one model, at api.z.ai.
The key stays in pass and in the door. thClaws never has it.

The door sees each request in the clear, and tells the caller at once, a line for each event on standard error: claw-trace {json}. Kinds: request, thinking, tool, answer (as far as it is written by now).
They have words in them, so they belong onto a monitor and nowhere else. "log" has times, exit codes and the last line of an error: never a question, an answer or the key.

    claw-glm.py --once    for a thClaws on another computer (#91): one request, its JSON on standard input, through the same door. Out comes a line "200 text/event-stream" and
                          then the answer as it arrives. By ssh, as the questions: nothing listens on this Mac. All tools pass, they run over there. EACH_HOUR at most"""
import fcntl, http.client, http.server, json, os, pathlib, re, shutil, ssl, subprocess, sys, tempfile, threading, time

ROOM = pathlib.Path.home() / ".local/share/claw-room"
PROGRAM = pathlib.Path.home() / ".cargo/bin/thclaws"
HOST, PATH, MODEL, LIMIT, WORK = "api.z.ai", "/api/coding/paas/v4/chat/completions", "glm-5.4", 60, (ROOM / "work").resolve()
SPENT = ("1308", "1310")                                       # Z.ai: the share of five hours, or of the week, is used up
TOOLS = ("Ls", "Read", "Grep")                                 # thClaws offers the model all it has, whatever its flags say: the door takes the others out
MOST, SHORT, EACH, EACH_HOUR, ANSWER = 4 << 20, 200, 0.25, 240, 600    # bytes of a request; letters of a text for the monitor; s between two looks at the thinking; requests; letters of an answer
SYSTEM = ("คุณคือผู้ช่วยเสียงของ thClaws OS บน Raspberry Pi ข้อความที่ได้รับถอดมาจากเสียงพูด จึงอาจมีคำผิด ตอบเป็นภาษาไทย ไม่ใช้ Markdown "
          "คำถามความรู้ทั่วไปตอบจากที่รู้ได้เลย ไม่ต้องเปิดไฟล์และไม่ต้องถามกลับ ให้สาระที่คนถามอยากรู้ภายในสามประโยค เรื่องอื่นตอบไม่เกินสองประโยคสั้น ๆ ถ้าไม่แน่ใจให้บอกว่าไม่แน่ใจ "
          "ตอนนี้คือ{now} โมเดลของคุณคือ GLM-5.4 ของ Z.ai ไม่ใช่ Claude คุณอ่านไฟล์ในโฟลเดอร์ปัจจุบันได้ด้วย Ls, Read, Grep เท่านั้น รันคำสั่ง เขียนไฟล์ หรือเปิดอินเทอร์เน็ตไม่ได้ "
          "ถ้าถามสิ่งที่ต้องดูสด เช่น อากาศหรือข่าว ให้บอกตรง ๆ ว่าดูสดไม่ได้ แล้วบอกเท่าที่รู้โดยทั่วไป อย่าอ้างว่าได้ทำสิ่งที่ไม่ได้ทำ")
DAYS = "จันทร์ อังคาร พุธ พฤหัสบดี ศุกร์ เสาร์ อาทิตย์".split()
MONTHS = "มกราคม กุมภาพันธ์ มีนาคม เมษายน พฤษภาคม มิถุนายน กรกฎาคม สิงหาคม กันยายน ตุลาคม พฤศจิกายน ธันวาคม".split()


def system():
    """With the day and the hour: people ask that, and a model cannot know it"""
    t = time.localtime()
    return SYSTEM.replace("{now}", f"วัน{DAYS[t.tm_wday]}ที่ {t.tm_mday} {MONTHS[t.tm_mon - 1]} พ.ศ. {t.tm_year + 543} (ค.ศ. {t.tm_year}) เวลา {t.tm_hour}:{t.tm_min:02} น.")


def profile(home, port, more=""):
    up = " ".join(f'(literal "{p}")' for p in {*WORK.parents, *PROGRAM.parents, *home.parents})
    return f"""(version 1)
(deny default)
(import "system.sb")
(deny process-fork)
(deny process-exec*)
(allow process-exec (literal "{PROGRAM}"))
(allow file-read* (literal "{PROGRAM}") (subpath "{WORK}") (subpath "{home}"))
(allow file-read-metadata {up})
(allow file-write* (subpath "{home}"))
(deny network*)
(allow network-outbound (remote ip "localhost:{port}"))
{more}"""


def text_of(content):                                          # a string, or a list of parts
    return content if isinstance(content, str) else "".join(p.get("text", "") for p in content if isinstance(p, dict)) if isinstance(content, list) else ""


def newest(s): return " ".join(s.split())[-SHORT:]
def first(s): return " ".join(s.split())[:SHORT]


class Watch:
    """What goes through the door, as events. tell(event) gets each one at once"""
    def __init__(self, tell):
        self.tell, self.lock, self.n, self.tools, self.asked = tell, threading.Lock(), 0, {}, {}

    def request(self, body, size):
        with self.lock: self.n += 1; n = self.n
        for m in body.get("messages", []):                     # what came back from the tools that the answer before had asked for
            t = self.tools.pop(m.get("tool_call_id"), None) if m.get("role") == "tool" else None
            if t:
                back = text_of(m.get("content"))
                self.tell({"kind": "tool", "id": t[0], "status": "ok", "in": len(back.encode()), "ms": round((time.monotonic() - t[1]) * 1000), "back": first(back)})
        self.tell({"kind": "request", "id": n, "at": round(time.time(), 1), "method": "POST", "url": f"https://{HOST}{PATH}", "model": body.get("model"), "out": size,
                   "messages": len(body.get("messages", [])), "tools": [t.get("function", {}).get("name", "?") for t in body.get("tools", [])]})
        return n


class Answer:
    """Reads an answer while it goes by, streamed or whole"""
    def __init__(self, watch, n):
        self.watch, self.n, self.begin, self.rest, self.size, self.first = watch, n, time.monotonic(), b"", 0, None
        self.says, self.wrote = "", 0
        self.thinks, self.told, self.calls, self.usage, self.finish, self.whole = "", 0, {}, {}, None, b""

    def feed(self, data):
        if self.first is None: self.first = round((time.monotonic() - self.begin) * 1000)
        self.size += len(data); self.rest += data
        if len(self.whole) < MOST: self.whole += data
        while b"\n" in self.rest:
            line, self.rest = self.rest.split(b"\n", 1)
            if line.startswith(b"data:") and line[5:].strip() not in (b"", b"[DONE]"):
                try: self.piece(json.loads(line[5:]), "delta")
                except ValueError: pass

    def piece(self, d, where):
        self.usage = d.get("usage") or self.usage
        for c in d.get("choices") or []:
            m = c.get(where) or {}
            self.finish = c.get("finish_reason") or self.finish
            self.thinks += m.get("reasoning_content") or ""
            self.says += m.get("content") or ""
            for t in m.get("tool_calls") or []:
                have = self.calls.setdefault(t.get("index", len(self.calls)), {"id": None, "name": "", "with": ""})
                f = t.get("function") or {}
                have["id"] = t.get("id") or have["id"]; have["name"] += f.get("name") or ""; have["with"] += f.get("arguments") or ""
        if self.thinks and not self.says and time.monotonic() - self.told > EACH: self.think()
        if self.says and time.monotonic() - self.wrote > EACH: self.write()

    def write(self):
        self.wrote = time.monotonic()
        self.watch.tell({"kind": "answer", "id": self.n, "text": self.says[:ANSWER], "letters": len(self.says)})

    def think(self):
        self.told = time.monotonic()
        self.watch.tell({"kind": "thinking", "id": self.n, "text": newest(self.thinks), "letters": len(self.thinks)})

    def end(self, status, error=None):
        if not self.usage and self.whole.lstrip()[:1] == b"{":
            try: self.piece(json.loads(self.whole), "message")
            except ValueError: pass
        if self.thinks: self.think()
        if self.says: self.write()
        for i, c in enumerate(self.calls.values(), 1):
            name = f"{self.n}.{i}"
            self.watch.tools[c["id"]] = (name, time.monotonic())
            self.watch.tell({"kind": "tool", "id": name, "at": round(time.time(), 1), "name": c["name"], "with": first(c["with"]), "request": self.n})
        if status != 200 and not error: error = first(re.sub(rb"[\x00-\x1f]", b" ", self.whole).decode("utf-8", "replace"))
        u = self.usage
        e = {"kind": "request", "id": self.n, "status": status, "in": self.size, "ms": round((time.monotonic() - self.begin) * 1000), "first": self.first, "tokens_in": u.get("prompt_tokens"),
             "tokens_out": u.get("completion_tokens"), "tokens_thinking": (u.get("completion_tokens_details") or {}).get("reasoning_tokens"), "finish": self.finish, "error": error}
        self.watch.tell({k: v for k, v in e.items() if v is not None})


class Door(http.server.ThreadingHTTPServer):
    """HTTP on this Mac alone, HTTPS from here to one address, with the key that only the door knows"""
    daemon_threads, block_on_close = True, False

    def __init__(self, key, tell=lambda e: None, port=0, tools=TOOLS):
        self.key, self.watch, self.tools, self.refused, self.spent, self.tls = key, Watch(tell), tools, [], None, ssl.create_default_context()
        super().__init__(("127.0.0.1", port), Visitor)
        self.port = self.server_address[1]

    def open(self): threading.Thread(target=self.serve_forever, daemon=True).start(); return self


class Visitor(http.server.BaseHTTPRequestHandler):
    protocol_version, timeout = "HTTP/1.1", 120
    def log_message(self, *_): pass

    def no(self, code, why):
        self.server.refused = [*self.server.refused[-20:], f"{self.command} {self.path}"[:80]]
        body = json.dumps({"error": {"message": why}}).encode()
        self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(body))); self.send_header("Connection", "close")
        self.end_headers(); self.wfile.write(body); self.close_connection = True

    def refuse(self): self.no(403, "this door knows only chat completions")
    do_GET = do_PUT = do_DELETE = do_HEAD = do_OPTIONS = do_PATCH = do_CONNECT = refuse

    def do_POST(self):
        if self.path != PATH: return self.refuse()
        try: size = int(self.headers.get("Content-Length", ""))
        except ValueError: return self.no(411, "how long is it?")
        if not 0 < size <= MOST: return self.no(413, "too long")
        raw = self.rfile.read(size)
        try: body = json.loads(raw)
        except ValueError: return self.no(400, "no JSON")
        if not isinstance(body, dict) or body.get("model") != MODEL: return self.no(403, f"only {MODEL}")
        if "tools" in body and self.server.tools:
            body.setdefault("reasoning_effort", "low")          # somebody stands there and waits. Measured 29 Dec: 5 to 6 s in place of 7 to 10 s
            body["tools"] = [t for t in body["tools"] if isinstance(t, dict) and (t.get("function") or {}).get("name") in self.server.tools]
            if not body["tools"]: body.pop("tools"); body.pop("tool_choice", None)
        raw = json.dumps(body, ensure_ascii=False, separators=(",", ":")).encode()
        if self.server.spent: return self.no(403, self.server.spent)
        n = self.server.watch.request(body, len(raw))
        a, far, status, begun = Answer(self.server.watch, n), None, 502, False
        try:
            far = http.client.HTTPSConnection(HOST, timeout=60, context=self.server.tls)
            far.request("POST", PATH, raw, {"Content-Type": "application/json", "Authorization": f"Bearer {self.server.key}", "Accept": self.headers.get("Accept", "*/*")})
            r = far.getresponse(); status = r.status
            said = r.read(65536) if status == 429 else b""
            if why := spent(said):                             # until then nobody gets an answer. thClaws would try four times, whatever it is told: main() ends it
                a.feed(said); a.end(status); self.server.spent = why; return self.no(403, why)
            self.send_response(status); self.send_header("Content-Type", r.getheader("Content-Type", "application/json")); self.send_header("Connection", "close"); self.end_headers()
            begun = self.close_connection = True
            while data := said or r.read1(65536):
                said = b""; a.feed(data); self.wfile.write(data); self.wfile.flush()
            a.end(status)
        except (OSError, http.client.HTTPException) as e:
            a.end(status if begun else 502, type(e).__name__)
            if not begun: self.no(502, f"{HOST}: {type(e).__name__}")
        finally:
            if far: far.close()


def spent(body):                                               # the words of Z.ai, if the plan is used up. A 429 for too many at once is something else: that one is worth another try
    try: e = json.loads(body)["error"]; return str(e.get("message") or "limit reached") if str(e.get("code")) in SPENT else None
    except (ValueError, KeyError, TypeError, AttributeError): return None


def key_of_glm():
    return subprocess.run(["/bin/sh", "-c", os.environ.get("GLM_KEY_COMMAND", "pass show glm | head -1")],          # your own command that prints the key
                          capture_output=True, text=True).stdout.strip()


def note(line):                                                # the error output goes to whoever called: the debug page shows it
    with open(ROOM / "log", "a") as f: f.write(time.strftime("%H:%M:%S ") + line + "\n")
    print("claw-glm: " + line, file=sys.stderr, flush=True)


def enough():                                                  # true: this hour has had its share. "hour" has the times of the requests and nothing else
    with open(ROOM / "hour", "a+") as f:
        fcntl.flock(f, fcntl.LOCK_EX); f.seek(0)
        came = [t for t in map(float, f.read().split()) if abs(time.time() - t) < 3600]
        if len(came) >= EACH_HOUR: return True
        f.seek(0); f.truncate(); f.write("\n".join(f"{t:.3f}" for t in [*came, time.time()]) + "\n")


def once():
    def say(status, kind, body=b""): sys.stdout.buffer.write(f"{status} {kind}\n".encode() + body); sys.stdout.buffer.flush()
    raw = sys.stdin.buffer.read(MOST + 1)
    if enough(): return say(429, "application/json", b'{"error":{"message":"enough for this hour"}}') or 1
    key = key_of_glm()
    if not key: return note("once: no key") or say(502, "application/json", b'{"error":{"message":"no key"}}') or 3

    def tell(e):                                               # numbers only
        if e["kind"] == "request" and "status" in e: note(f"once: status {e['status']}, {e['ms']} ms, tokens {e.get('tokens_in')} in, {e.get('tokens_out')} out")
    c = http.client.HTTPConnection("127.0.0.1", Door(key, tell, tools=None).open().port, timeout=90)
    c.request("POST", PATH, raw, {"Content-Type": "application/json"}); r = c.getresponse()
    say(r.status, r.getheader("Content-Type", "application/json"))
    while data := r.read1(65536): sys.stdout.buffer.write(data); sys.stdout.buffer.flush()
    return r.status != 200


def main():
    if sys.argv[1:] == ["--once"]: return once()
    begin, out = time.monotonic(), threading.Lock()
    question = sys.stdin.buffer.read(2000).decode("utf-8", "ignore").strip()
    if not question: return 2
    key = key_of_glm()
    if not key:
        note("no key"); print("ไม่มีกุญแจ GLM"); return 3

    each = []

    def tell(event):
        if event["kind"] == "request" and "status" in event: each.append(f"{event['status']} {event['ms']} ms {event.get('tokens_in', '?')}/{event.get('tokens_out', '?')}/{event.get('tokens_thinking', '?')}")
        with out: print("claw-trace " + json.dumps(event, ensure_ascii=False, separators=(",", ":")).replace(key, "KEY"), file=sys.stderr, flush=True)
    home, door = pathlib.Path(tempfile.mkdtemp(prefix="claw-home-")).resolve(), Door(key, tell).open()
    env = {"HOME": str(home), "TMPDIR": str(home), "PATH": "/nowhere", "TERM": "dumb", "LANG": "en_US.UTF-8", "NO_PROXY": "*", "no_proxy": "*",
           "ZAI_API_KEY": "the-door-has-it", "ZAI_BASE_URL": f"http://127.0.0.1:{door.port}{PATH.removesuffix('/chat/completions')}"}
    got, code, errors = time.monotonic(), None, b""
    try:
        p = subprocess.Popen(["/usr/bin/sandbox-exec", "-p", profile(home, door.port), str(PROGRAM), "-p", question, "--model", f"zai/{MODEL}", "--system-prompt", system(),
                            "--allowed-tools", "Ls,Read,Grep", "--disallowed-tools", "Bash,Write,Edit,WebFetch,WebSearch,Task", "--max-iterations", "5", "--no-scheduler"],
                           cwd=WORK, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        said, end = b"", got + LIMIT
        while True:
            try: said, errors = p.communicate(timeout=0.1); break
            except subprocess.TimeoutExpired as e:
                if door.spent: p.kill(); said, errors = p.communicate(); break
                if time.monotonic() > end: p.kill(); p.communicate(); raise subprocess.TimeoutExpired(e.cmd, LIMIT, e.output, e.stderr) from None
        code = p.returncode
        if door.spent: code = 4; print("โควตา GLM หมดแล้ว ต้องรอให้ Z.ai เปิดใหม่")       # its reason, with an hour of no known zone, is in the trace
        else: sys.stdout.buffer.write(said)
    except subprocess.TimeoutExpired as e:
        code, errors = 124, e.stderr or b""
        print(f"GLM ไม่ตอบใน {LIMIT} วินาที")
    finally:
        shutil.rmtree(home, ignore_errors=True)
        last = [l for l in re.sub(r"\x1b\[[0-9;]*m", "", errors.decode("utf-8", "replace")).split("\n") if l.strip()][-1:]
        last = last[0].replace(key, "KEY").replace(question, "QUESTION")[:240] if last else ""
        note(f"key {round((got - begin) * 1000)} ms, thclaws {round((time.monotonic() - got) * 1000)} ms, {door.watch.n} requests (ms, tokens in/out/thinking: {'; '.join(each)}), exit {code}"
             + (f", refused: {', '.join(sorted(set(door.refused)))}" if door.refused else "") + (f", says: {last}" if last else ""))
    return code


if __name__ == "__main__": sys.exit(main())
