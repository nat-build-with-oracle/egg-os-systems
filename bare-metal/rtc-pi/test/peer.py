#!/usr/bin/env python3
"""../src/rtc.c against another WebRTC, aiortc, on this computer: finding each other, the lock, the data channel, the picture, the sound; with packets that get
lost, with a wrong password and a wrong key. No browser: that is ../try. First: ../build. Needs aiortc: uv run --with aiortc --with numpy test/peer.py"""
import asyncio, os, pathlib, re, socket, sys, time, unittest
import numpy
from aiortc import AudioStreamTrack, RTCConfiguration, RTCPeerConnection, RTCSessionDescription
from av import AudioFrame
LAB = pathlib.Path(__file__).resolve().parents[1]
PLAY = pathlib.Path(os.environ.get("RTC_WORK", LAB / ".work")) / "play"
FIELD, FIELDS = 16, 16
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
    s.connect(("192.0.2.1", 9)); HERE = s.getsockname()[0]     # the address of this computer in its network: aiortc does not look at 127.0.0.1. Nothing is sent


class Pi:
    """.work/play, and the way to it: what page/pi.js does in a browser"""
    async def __aenter__(self): return self

    def __init__(self, *more): self.more, self.p, self.said = more, None, []

    async def start(self):
        self.p = await asyncio.create_subprocess_exec(PLAY, *self.more, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
        self.reads = asyncio.create_task(self.read()); return self

    async def read(self):
        async for line in self.p.stderr:
            self.said.append(line.decode().strip())
            if "-v" in sys.argv: print("  pi:", self.said[-1])

    async def __aexit__(self, *_):
        if self.p: self.p.stdin.close(); await self.p.wait(); await self.reads

    async def answer(self, offer, name=None, password=None, fingerprint=None, wide=True):
        of = lambda what, text=offer: re.search(rf"^a={what}:(.+?)\r?$", text, re.M)[1]
        parts, first = re.split(r"(?=^m=)", offer, flags=re.M)[1:], lambda text, what: next((int(m[1]) for m in re.finditer(what, text)), -1)
        kinds = [(n, fmtp) for part in parts if part.startswith("m=video") for n in re.findall(r"a=rtpmap:(\d+) H264/90000", part)
                 for fmtp in re.findall(rf"a=fmtp:{n} (.*?)\r?\n", part) if "packetization-mode=1" in fmtp]
        picture, fmtp = next((k for profile in ("42e0", "4200") for k in kinds if f"profile-level-id={profile}" in k[1].lower()), ("-1", ""))      # the answer says the same words
        sound = -1 if "m=audio" not in offer else 9 if wide and re.search(r"^a=rtpmap:9 G722/8000", offer, re.M) else 0
        key = fingerprint or re.search(r"a=fingerprint:sha-256 ([0-9A-Fa-f:]+)", offer)[1].replace(":", "")
        async def ask(sound):
            self.p.stdin.write(f"offer {name or of('ice-ufrag')} {password or of('ice-pwd')} {key} {picture} {sound}\n".encode()); line = (await asyncio.wait_for(self.p.stdout.readline(), 5)).decode().split()
            assert line[0] == "answer", line; return line
        line = await ask(sound)
        if sound == 9 and int(line[6]) & 0xffff != 0x0722: sound = 0; line = await ask(sound)      # it does not know G.722
        self.sound = sound
        _, name, password, fingerprint, port, *ssrc = line
        out = ["v=0", "o=- 1 1 IN IP4 0.0.0.0", "s=-", "t=0 0", "a=ice-lite", "a=group:BUNDLE " + " ".join(of("mid", part) for part in parts), "a=msid-semantic:WMS *"]
        for part in parts:
            kind = part.split()[0][2:]
            out += [f"m={kind} 9 " + {"application": "UDP/DTLS/SCTP webrtc-datachannel", "video": f"UDP/TLS/RTP/SAVPF {picture}", "audio": f"UDP/TLS/RTP/SAVPF {sound}"}[kind], "c=IN IP4 0.0.0.0", f"a=mid:{of('mid', part)}",
                    f"a=ice-ufrag:{name}", f"a=ice-pwd:{password}", f"a=fingerprint:sha-256 {fingerprint}", "a=setup:passive", f"a=candidate:1 1 udp 2130706431 {HERE} {port} typ host", "a=end-of-candidates"]
            out += {"application": ["a=sctp-port:5000", "a=max-message-size:16384"],
                    "video": ["a=sendonly", "a=rtcp-mux", f"a=rtpmap:{picture} H264/90000", f"a=fmtp:{picture} {fmtp}", f"a=rtcp-fb:{picture} nack",
                              f"a=rtcp-fb:{picture} nack pli", "a=msid:pi picture", f"a=ssrc:{ssrc[0]} cname:pi"],
                    "audio": ["a=sendonly" if "\na=recvonly" in part else "a=sendrecv", "a=rtcp-mux", f"a=rtpmap:{sound} {'G722' if sound else 'PCMU'}/8000", "a=msid:pi sound", f"a=ssrc:{ssrc[1]} cname:pi"]}[kind]
        return RTCSessionDescription("\r\n".join(out) + "\r\n", "answer")


async def until(what, seconds=8):
    end = time.monotonic() + seconds
    while not what() and time.monotonic() < end: await asyncio.sleep(.02)
    return what()


class Microphone(AudioStreamTrack):
    """A loud tone, 1000 Hz"""
    async def recv(self):
        f = await super().recv(); t = (f.pts + numpy.arange(f.samples)) / f.sample_rate
        new = AudioFrame.from_ndarray((numpy.sin(2 * numpy.pi * 1000 * t) * 16000).astype(numpy.int16).reshape(1, -1), layout="mono"); new.pts, new.sample_rate, new.time_base = f.pts, f.sample_rate, f.time_base; return new


class Browser:
    """aiortc in the place of one"""
    def __init__(self, picture=False, sound=False, microphone=False):
        self.pc, self.got, self.tracks, self.open = RTCPeerConnection(RTCConfiguration([])), [], {}, False
        self.channel = self.pc.createDataChannel("pi")
        self.channel.on("open", lambda: setattr(self, "open", True)); self.channel.on("message", self.got.append); self.pc.on("track", lambda t: self.tracks.__setitem__(t.kind, t))
        if picture: self.pc.addTransceiver("video", "recvonly")
        if microphone: self.pc.addTrack(Microphone())
        elif sound: self.pc.addTransceiver("audio", "recvonly")

    async def meet(self, pi, **wrong):
        await self.pc.setLocalDescription(await self.pc.createOffer()); await self.pc.setRemoteDescription(await pi.answer(self.pc.localDescription.sdp, **wrong)); return self

    async def __aenter__(self): return self
    async def __aexit__(self, *_): await self.pc.close()


def number(frame):
    """Which picture this is: the 16 fields in its corner"""
    y = frame.to_ndarray(format="gray"); n = 0
    for b in range(FIELDS): n = n << 1 | int(y[4:12, b * FIELD + 4:b * FIELD + 12].mean() > 128)
    return n


class Test(unittest.IsolatedAsyncioTestCase):
    async def test_data_channel(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); begin = time.monotonic(); await b.meet(pi); self.assertTrue(await until(lambda: b.open), pi.said); print(f"open after {(time.monotonic() - begin) * 1000:.0f} ms", end=" ")
            for m in ("สวัสดี", "", "x" * 1120, "y" * 1121, "z" * 16000): b.channel.send(m)
            for m in (b"\0\1\2", bytes(range(256)) * 60): b.channel.send(m)
            self.assertTrue(await until(lambda: b.got), pi.said)

    async def test_echo_of_every_size(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); await b.meet(pi); await until(lambda: b.open)
            for m in ("สวัสดี", "", "x", "x" * 1113, "x" * 1114, "x" * 1115, "y" * 5000, "z" * 16000, b"\0", bytes(range(256)) * 62):
                b.got.clear(); b.channel.send(m); self.assertTrue(await until(lambda: b.got), (len(m), pi.said)); self.assertEqual(b.got[0], "echo: " + m if isinstance(m, str) else m)

    async def test_two_hundred_messages_in_a_row(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); await b.meet(pi); await until(lambda: b.open); begin = time.monotonic()
            for i in range(200):
                b.channel.send(f"{i} " + "x" * (i * 7 % 900)); await until(lambda: len(b.got) > i)
            self.assertEqual([m.split()[1] for m in b.got], [str(i) for i in range(200)]); print(f"{(time.monotonic() - begin) * 5:.1f} ms there and back", end=" ")

    async def test_picture(self):
        async with Pi() as pi, Browser(picture=True) as b:
            await pi.start(); await b.meet(pi); self.assertTrue(await until(lambda: "video" in b.tracks), pi.said)
            seen = [number(await asyncio.wait_for(b.tracks["video"].recv(), 8)) for _ in range(45)]
            self.assertEqual(seen, list(range(seen[0], seen[0] + 45))); f = await b.tracks["video"].recv(); self.assertEqual((f.width, f.height), (640, 360))

    async def tones(self, pi, **how):
        """What comes: its height, its loudest moment, and how loud 6000 Hz is against 440"""
        async with Browser(sound=True) as b:
            await pi.start(); await b.meet(pi, **how); self.assertTrue(await until(lambda: "audio" in b.tracks), pi.said); all_ = []
            for _ in range(60): all_.append((f := await asyncio.wait_for(b.tracks["audio"].recv(), 8)).to_ndarray().reshape(-1)[::len(f.layout.channels)])
            x = numpy.concatenate(all_)[-f.sample_rate:].astype(float); of = numpy.abs(numpy.fft.rfft(x)); at = lambda hz: of[round((hz - 9) * len(x) / f.sample_rate):round((hz + 9) * len(x) / f.sample_rate)].max(initial=0)
            self.assertAlmostEqual(of.argmax() * f.sample_rate / len(x), 440, delta=2); self.assertGreater(numpy.abs(x).max(), 3000); return at(6000) / at(440)

    async def test_sound_as_on_a_telephone(self):
        async with Pi() as pi: self.assertLess(await self.tones(pi, wide=False), .01); self.assertEqual(pi.sound, 0)

    async def test_sound_as_in_the_room(self):
        async with Pi() as pi: self.assertGreater(await self.tones(pi), .15); self.assertEqual(pi.sound, 9)

    async def test_sound_of_an_older_pi(self):
        async with Pi("--old") as pi: self.assertLess(await self.tones(pi), .01); self.assertEqual(pi.sound, 0)          # and not a hiss: it was asked again

    async def test_microphone(self): await self.microphone(False)
    async def test_microphone_as_in_the_room(self): await self.microphone(True)
    async def microphone(self, wide):
        async with Pi() as pi, Browser(microphone=True) as b:
            await pi.start(); await b.meet(pi, wide=wide); find = lambda: [m for line in pi.said if (m := re.search(r"heard (\d+), loud (\d+)", line)) and int(m[1]) > 60]
            self.assertTrue(await until(find, 12), pi.said); self.assertAlmostEqual(int(find()[-1][2]), 16000 / 2 ** .5, delta=900)             # what a tone of that height has on average

    async def test_with_packets_that_get_lost(self):
        async with Pi("--loss", "8") as pi, Browser(picture=True) as b:
            await pi.start(); await b.meet(pi); self.assertTrue(await until(lambda: b.open, 20), pi.said)
            for i in range(60):
                b.channel.send(f"{i} " + "x" * (i * 61 % 3000)); self.assertTrue(await until(lambda: len(b.got) > i, 15), (i, pi.said[-3:]))
            self.assertEqual([m.split()[1] for m in b.got], [str(i) for i in range(60)])
            for _ in range(30): await asyncio.wait_for(b.tracks["video"].recv(), 10)

    async def test_wrong_password(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); await b.meet(pi, name="wrong"); await asyncio.sleep(1.5); self.assertFalse(b.open); self.assertFalse(any("found" in s for s in pi.said), pi.said)

    async def test_wrong_key(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); await b.meet(pi, fingerprint="ab" * 32); self.assertTrue(await until(lambda: any("not the browser of the offer" in s for s in pi.said)), pi.said); self.assertFalse(b.open)

    async def test_a_second_one_takes_its_place(self):
        async with Pi() as pi, Browser() as a, Browser() as b:
            await pi.start(); await a.meet(pi); await until(lambda: a.open); await b.meet(pi); self.assertTrue(await until(lambda: b.open), pi.said); b.channel.send("x"); self.assertTrue(await until(lambda: b.got)); a.channel.send("y"); await asyncio.sleep(.5); self.assertEqual(a.got, [])

    async def test_it_says_goodbye(self):
        async with Pi() as pi, Browser() as b:
            await pi.start(); await b.meet(pi); await until(lambda: b.open); await b.pc.close(); self.assertTrue(await until(lambda: any("gone" in s for s in pi.said), 5), pi.said)


if __name__ == "__main__":
    unittest.main(argv=[a for a in sys.argv if a != "-v"], verbosity=2)
