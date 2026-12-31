"""The calculation of tools/calculated.py against the program's own C, and the receiver with good, broken and repeated phrases. Made sounds only."""
import array, http.client, http.server, json, pathlib, random, re, subprocess, sys, tempfile, threading, time
LAB = pathlib.Path(__file__).resolve().parents[1]; sys.path[:0] = [str(LAB / "tools"), str(LAB.parent / "flow-os-pi/tools/speech")]
import calculated, sound
bad = 0
def tell(good, what):
    global bad; bad += not good; print("ok  " if good else "BAD ", what, flush=True)

chance = random.Random(45)
loud = array.array("h", (chance.choice((-32768, 32767, chance.randrange(-32768, 32768))) for _ in range(2 * 20001))).tobytes()
want = calculated.shrink(loud).tobytes()
for piece in (1600, 1, 7, 1599): tell(subprocess.run([sys.argv[1], str(piece)], input=loud, capture_output=True, check=True).stdout == want, f"20001 loud frames in pieces of {piece} samples: what the calculation says, bit for bit")

heard = []
class Model(http.server.BaseHTTPRequestHandler):               # says how many samples it got, after 0.3 s
    def do_POST(self):
        fields = sound.form(self.headers["Content-Type"], self.rfile.read(int(self.headers["Content-Length"]))); heard.append(sound.samples(fields["file"])); time.sleep(.3)
        b = json.dumps({"text": f"ได้ยิน {len(heard[-1]) // 2}"}).encode(); self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *_): pass
model = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Model); threading.Thread(target=model.serve_forever, daemon=True).start()

folder = tempfile.TemporaryDirectory(); keep = pathlib.Path(folder.name) / "kept"; port = 6415
def receiver(*more):
    p = subprocess.Popen([sys.executable, "-B", LAB / "tools/receive.py", "--engine", f"http://127.0.0.1:{model.server_port}/x", *more], stdout=subprocess.PIPE, text=True)
    while "ready" not in p.stdout.readline(): pass
    return p
def ask(number, samples, start="00000001", taken=None, lost=0, body=None, path=None, cut=0, **headers):
    body = body if body is not None else b'--e\r\nContent-Disposition: form-data; name="file"; filename="a"\r\n\r\n' + sound.wav(samples) + b"\r\n--e--\r\n"
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=20); c.putrequest("POST", path or f"/v1/audio/transcriptions?start={start}&phrase={number}&samples={len(samples) // 2 if taken is None else taken}&lost={lost}")
    for k, v in {"Content-Type": "multipart/form-data; boundary=e", "Content-Length": str(len(body) + cut), **headers}.items(): c.putheader(k, v)
    c.endheaders(); c.send(body)
    if cut: return c.close()
    r = c.getresponse(); return r.status, json.loads(r.read())
p = receiver("--keep", str(keep)); one = chance.randbytes(32000)
tell(ask(1, one) == (200, {"text": "ได้ยิน 16000"}) and heard == [one], "a phrase reaches the model as it was, and its text comes back")
tell(ask(1, one)[0] == 200 and len(heard) == 1, "the same number again: the same text, and the model does not hear it twice")
answers = []; pair = [threading.Thread(target=lambda: answers.append(ask(2, one))) for _ in range(2)]; [t.start() for t in pair]; [t.join() for t in pair]
tell(answers[0] == answers[1] and answers[0][0] == 200 and len(heard) == 2, "twice at the same time: one phrase")
ask(3, one, cut=1000); time.sleep(.3); tell(len(heard) == 2 and ask(3, one)[0] == 200, "the line breaks in the middle: not counted, and the next try is taken")
ask(6, one); ask(7, one, taken=16100, lost=50)
tell(ask(5, one)[0] == 409, "an old phrase is refused")
tell([ask(8, one, path="/v1/audio/transcriptions")[0], ask(8, one, path="/x")[0], ask(8, one, Origin="http://a")[0], ask(8, one, body=b"nothing")[0], ask(8, bytes(2 * 16000 * 31))[0]] == [400, 404, 403, 400, 413], "without numbers, another path, from a web page, no form, 31 s: refused")
ask(1, one, start="00000002"); model.shutdown(); model.server_close(); tell(ask(2, one, start="00000002") == (502, {"error": {"message": "the speech model does not answer"}}), "no model there: it says so")
p.terminate(); said = p.stdout.read(); files = sorted(keep.iterdir())
tell("MISSING: 2 phrases before number 6" in said and re.search(r"phrase 7: 16000 samples, 1.00 s, -\d+ dB, peak -?0 dB, MISSING: 150", said), "it counts missing phrases and missing samples")
tell("ได้ยิน" not in said, "no text in its log")
tell(len(files) == 7 and all(sound.samples(f.read_bytes()) == one and f.stat().st_mode & 0o77 == 0 for f in files), f"--keep: {len(files)} files, each phrase once, for the owner only")
p = receiver(); p.terminate(); tell(sorted(keep.iterdir()) == files, "without --keep: no file")
(keep / ".git").mkdir(); tell(subprocess.run([sys.executable, LAB / "tools/receive.py", "--keep", keep / "x"], capture_output=True).returncode != 0, "--keep in a git repository: refused")
tell(subprocess.run([sys.executable, LAB / "tools/receive.py", "--engine", "http://192.0.2.1/x"], capture_output=True).returncode != 0, "an engine on another computer: refused")
print("all ok" if not bad else f"{bad} BAD"); sys.exit(bool(bad))
