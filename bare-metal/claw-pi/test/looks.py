#!/usr/bin/env python3
"""Plays the browser that looks at a Pi: aiortc instead of one, and the door (../tools/rtc_door.py) as the page would use it. ../prove starts it beside the emulated Pi.
  looks.py DOOR SECONDS FOLDER [SENTENCE.wav]     writes the last picture to FOLDER as PPM, and what it has seen as JSON to its output. SENTENCE: it speaks that, after 2 s
LOOKS_SOUND=0: a browser without G.722. LOOKS_FIRST: the clock of its voice begins at this number, and not anywhere"""
import asyncio, fractions, json, os, pathlib, re, sys, time, urllib.request, wave
import numpy, aiortc.rtcrtpsender
from aiortc import AudioStreamTrack, RTCConfiguration, RTCPeerConnection, RTCSessionDescription
from av import AudioFrame


class Sentence(AudioStreamTrack):
    """A microphone: nothing at all until "go", then silence, the sentence, silence. 16000 Hz, 20 ms at a time"""
    def __init__(self, path):
        super().__init__(); w = wave.open(path); a = numpy.frombuffer(w.readframes(w.getnframes()), numpy.int16).astype(float); r = w.getframerate()
        a = numpy.interp(numpy.arange(int(len(a) * 16000 / r)) * r / 16000, numpy.arange(len(a)), a); self.a = numpy.concatenate([numpy.zeros(32000), a, numpy.zeros(16000 * 60)]).astype(numpy.int16); self.n = 0; self.begin = None; self.go = asyncio.Event()

    async def recv(self):
        await self.go.wait(); self.begin = self.begin or time.time(); await asyncio.sleep(max(0, self.begin + self.n / 16000 - time.time()))
        f = AudioFrame.from_ndarray(self.a[self.n:self.n + 320].reshape(1, -1), layout="mono"); f.pts, f.sample_rate, f.time_base = self.n, 16000, fractions.Fraction(1, 16000); self.n += 320; return f


def essence(sdp):
    of = lambda what, text=sdp: re.search(rf"^a={what}:(.+?)\r?$", text, re.M)[1]; parts = re.split(r"(?=^m=)", sdp, flags=re.M)[1:]
    kinds = [(int(n), f) for p in parts if p.startswith("m=video") for n in re.findall(r"a=rtpmap:(\d+) H264/90000", p) for f in re.findall(rf"a=fmtp:{n} (.*?)\r?\n", p) if "packetization-mode=1" in f]
    picture, fmtp = next(k for profile in ("42e0", "4200") for k in kinds if f"profile-level-id={profile}" in k[1].lower())
    return parts, fmtp, dict(name=of("ice-ufrag"), password=of("ice-pwd"), fingerprint=re.search(r"a=fingerprint:sha-256 ([0-9A-Fa-f:]+)", sdp)[1].replace(":", "").lower(), picture=picture, sound=9 if re.search(r"^a=rtpmap:9 G722/8000", sdp, re.M) and os.environ.get("LOOKS_SOUND") != "0" else 0)


def answer(parts, fmtp, offer, s):
    mid = lambda p: re.search(r"^a=mid:(\S+)", p, re.M)[1]; n = offer["picture"]
    out = ["v=0", "o=- 1 1 IN IP4 0.0.0.0", "s=-", "t=0 0", "a=ice-lite", "a=group:BUNDLE " + " ".join(map(mid, parts)), "a=msid-semantic:WMS *"]
    for p in parts:
        kind = p.split()[0][2:]
        out += [f"m={kind} 9 " + {"application": "UDP/DTLS/SCTP webrtc-datachannel", "video": f"UDP/TLS/RTP/SAVPF {n}", "audio": f"UDP/TLS/RTP/SAVPF {offer['sound']}"}[kind], "c=IN IP4 0.0.0.0", f"a=mid:{mid(p)}", f"a=ice-ufrag:{s['name']}",
                f"a=ice-pwd:{s['password']}", f"a=fingerprint:sha-256 {s['fingerprint']}", "a=setup:passive", f"a=candidate:1 1 udp 2130706431 {s['address']} {s['port']} typ host", "a=end-of-candidates"]
        out += {"application": ["a=sctp-port:5000", "a=max-message-size:16384"], "video": ["a=sendonly", "a=rtcp-mux", f"a=rtpmap:{n} H264/90000", f"a=fmtp:{n} {fmtp}", f"a=rtcp-fb:{n} nack", f"a=rtcp-fb:{n} nack pli", "a=msid:pi picture",
                f"a=ssrc:{s['picture']} cname:pi"], "audio": ["a=sendonly" if "\na=recvonly" in p else "a=sendrecv", "a=rtcp-mux", f"a=rtpmap:{offer['sound']} {'G722' if offer['sound'] else 'PCMU'}/8000", "a=msid:pi sound", f"a=ssrc:{s['sound']} cname:pi"]}[kind]
    return RTCSessionDescription("\r\n".join(out) + "\r\n", "answer")


def ask(door, offer):
    r = urllib.request.Request(door + "/rtc", json.dumps(offer).encode(), {"Content-Type": "application/json", "Origin": door})
    with urllib.request.urlopen(r, timeout=30) as f: return json.loads(f.read())


async def main(door, seconds, folder, sentence=None):
    pc, seen, begin = RTCPeerConnection(RTCConfiguration([])), dict(pictures=0, sounds=0, words=[], loud=0.), time.monotonic(); after = lambda: round(time.monotonic() - begin, 2); heard = []
    ch, jobs, last = pc.createDataChannel("pi"), [], []
    ch.on("open", lambda: seen.setdefault("open_after", after())); ch.on("message", lambda m: seen["words"].append(m))
    voice = Sentence(sentence) if sentence else None           # its first sound comes after the word, as a browser that is slow to begin does it
    if voice: ch.on("open", lambda: (ch.send("speak"), asyncio.get_running_loop().call_later(.4, voice.go.set)))
    pc.addTransceiver("video", "recvonly"); pc.addTrack(voice) if voice else pc.addTransceiver("audio", "recvonly")
    if first := os.environ.get("LOOKS_FIRST"): aiortc.rtcrtpsender.random32 = lambda: int(first)

    async def take(track):
        while True:
            f = await track.recv()
            if track.kind == "video": seen["pictures"] += 1; seen.setdefault("first_after", after()); seen["size"] = [f.width, f.height]; last[:] = last[-2:] + [f]
            else: a = f.to_ndarray().reshape(-1)[::len(f.layout.channels)].astype(float); seen["sounds"] += 1; seen["loud"] = max(seen["loud"], float(numpy.abs(a).max())); heard.append(a); rate = f.sample_rate; seen["rate"] = rate
    pc.on("track", lambda t: jobs.append(asyncio.ensure_future(take(t))))
    await pc.setLocalDescription(await pc.createOffer()); parts, fmtp, offer = essence(pc.localDescription.sdp); said = await asyncio.to_thread(ask, door, offer)
    seen["said_after"] = after()
    if offer["sound"] == 9 and "error" not in said and said["sound"] & 0xffff != 0x0722: offer["sound"] = 0; said = await asyncio.to_thread(ask, door, offer)     # it does not know G.722
    seen["codec"] = {0: "G.711", 9: "G.722"}[offer["sound"]]
    if "error" in said: print(json.dumps(said, ensure_ascii=False)); return 1
    await pc.setRemoteDescription(answer(parts, fmtp, offer, said)); await asyncio.sleep(seconds)
    if last:
        a = last[-1].to_ndarray(format="rgb24"); (pathlib.Path(folder) / "looks.ppm").write_bytes(b"P6\n%d %d\n255\n" % (a.shape[1], a.shape[0]) + a.tobytes())
    if heard:                                                  # the strongest tone of the loudest half second
        a = numpy.concatenate(heard); n = seen["rate"] // 2; k = max(range(0, max(1, len(a) - n), n // 2), key=lambda i: (a[i:i + n] ** 2).sum()); b = a[k:k + n]; seen["tone"] = round(float(numpy.abs(numpy.fft.rfft(b * numpy.hanning(len(b)))).argmax() * seen["rate"] / len(b)))
    seen["state"], seen["words"], seen["number_of_words"] = pc.connectionState, seen["words"][-1:], len(seen["words"]); print(json.dumps(seen, ensure_ascii=False))
    for j in jobs: j.cancel()
    await pc.close(); return 0


sys.exit(asyncio.run(main(sys.argv[1], float(sys.argv[2]), *sys.argv[3:5])))
