#!/usr/bin/env python3
"""A false model for tests: speaks as an OpenAI-style door does, knows nothing, and writes down every question exactly as it came.

  model.py ADDRESS:PORT TOKEN FILE        FILE gets one line of JSON for each question: its first line, its head, its body
  model.py --once FILE                    one question on standard input, as "claw-glm --once" on m5 takes it from tools/pass-on.py

What it answers: "RUN command" in the question of the user becomes a call of the tool Bash, also when thClaws has not offered that tool. The answer to what a tool brought
says it back. To all else: a sentence in Thai."""
import http.server, json, sys, time, re

once = sys.argv[1] == "--once"; where, token, file = (["", ""] if once else []) + sys.argv[1 + once:]


def text_of(m): c = m.get("content") or ""; return c if isinstance(c, str) else " ".join(p.get("text", "") for p in c if isinstance(p, dict))


class Model(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *_): pass

    def answer(self, code, kind, body):
        self.close_connection = True; self.send_response(code); self.send_header("Content-Type", kind); self.send_header("Content-Length", str(len(body))); self.send_header("Connection", "close"); self.end_headers(); self.wfile.write(body)

    def note(self, body):
        with open(file, "a") as f: f.write(json.dumps({"line": self.requestline, "head": list(self.headers.items()), "body": body.decode(errors="replace")}, ensure_ascii=False) + "\n")

    def do_GET(self): self.note(b""); self.answer(405, "application/json", b'{"error":{"message":"only POST"}}')

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))); self.note(body)
        if self.headers.get("Authorization") != "Bearer " + token: return self.answer(401, "application/json", b'{"error":{"message":"wrong token"}}')
        asked = json.loads(body); last = asked["messages"][-1]; said = text_of(last)
        if last["role"] == "user" and (m := re.search(r"CALL (\w+) ({.*})", said)): parts, why = [{"role": "assistant", "content": None, "tool_calls": [{"index": 0, "id": f"call_{time.time_ns()}", "type": "function", "function": {"name": m[1], "arguments": m[2]}}]}], "tool_calls"
        elif last["role"] == "user" and "RUN " in said:
            call = {"index": 0, "id": f"call_{time.time_ns()}", "type": "function", "function": {"name": "Bash", "arguments": json.dumps({"command": said.split("RUN ", 1)[1].split("\n\n")[0].strip(), "description": "a test"})}}
            parts, why = [{"role": "assistant", "content": None, "tool_calls": [call]}], "tool_calls"
        else:
            words = "The tool said:\n" + said if last["role"] == "tool" else "สวัสดีครับ ผมคือ thClaws บน Raspberry Pi เครื่องนี้ ยังไม่มีโมเดลจริง นี่คือคำตอบทดสอบ"
            parts, why = [{"role": "assistant", "content": ""}] + [{"content": words[i:i + 12]} for i in range(0, len(words), 12)], "stop"
        use = {"prompt_tokens": 10, "completion_tokens": 10, "total_tokens": 20}; base = {"id": "x", "object": "chat.completion.chunk", "created": int(time.time()), "model": asked.get("model")}
        if not asked.get("stream"):
            m = {"role": "assistant", "content": "".join(p.get("content") or "" for p in parts)}
            if why == "tool_calls": m["tool_calls"] = parts[0]["tool_calls"]
            return self.answer(200, "application/json", json.dumps(base | {"object": "chat.completion", "choices": [{"index": 0, "message": m, "finish_reason": why}], "usage": use}).encode())
        self.close_connection = True; self.send_response(200); self.send_header("Content-Type", "text/event-stream"); self.send_header("Connection", "close"); self.end_headers()
        for p in parts: self.wfile.write(b"data: " + json.dumps(base | {"choices": [{"index": 0, "delta": p, "finish_reason": None}]}).encode() + b"\n\n"); self.wfile.flush(); time.sleep(.02)
        self.wfile.write(b"data: " + json.dumps(base | {"choices": [{"index": 0, "delta": {}, "finish_reason": why}], "usage": use}).encode() + b"\n\ndata: [DONE]\n\n")


class Once(Model):                                             # the same answers, without HTTP around them
    def __init__(self): self.requestline, self.headers, self.wfile = "POST through pass-on.py", {}, sys.stdout.buffer
    def send_response(self, code): self.code = code
    def send_header(self, name, value): self.kind = value if name == "Content-Type" else self.kind if hasattr(self, "kind") else ""
    def end_headers(self): self.wfile.write(f"{self.code} {self.kind}\n".encode()); self.wfile.flush()


if __name__ != "__main__": pass                                # test/far.py takes the class
elif once:
    body = sys.stdin.buffer.read(); m = Once(); m.headers = {"Content-Length": str(len(body)), "Authorization": "Bearer "}; m.rfile = __import__("io").BytesIO(body); m.do_POST(); sys.exit()
else: host, port = where.rsplit(":", 1); http.server.ThreadingHTTPServer((host, int(port)), Model).serve_forever()
