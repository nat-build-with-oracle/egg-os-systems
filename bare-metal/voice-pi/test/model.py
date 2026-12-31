#!/usr/bin/env python3
"""In the room of the emulated Pi: stands where the speech model is on black. It understands nothing, and its text says how much it got."""
import http.server, json
class Model(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"])); n = int.from_bytes((at := body.index(b"data", body.index(b"WAVE"))) and body[at + 4:at + 8], "little") // 2
        b = json.dumps({"text": f"สวัสดีค่ะ เสียงจากปุ่มนี้มาถึงเครื่องแล้ว ได้รับ {n} ตัวอย่าง"}, ensure_ascii=False).encode()
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *_): pass
http.server.ThreadingHTTPServer(("127.0.0.1", 7000), Model).serve_forever()
