#!/usr/bin/env python3
"""A question and an answer as large subtitles, for the trial of the two layers:   words.py OUT.raw [LOOK.png]
1280x720, blue first, then green, red, alpha; the colours already multiplied with it. Around the letters it gets darker, so they can be read over the orb"""
import pathlib, subprocess, sys, tempfile
W, H, FONT = 1280, 720, "/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf"
LINES = [("ดวงจันทร์อยู่ไกลแค่ไหน", 34, 470, (0.65, 0.68, 0.78)), ("ดวงจันทร์อยู่ห่างจากโลกประมาณ", 52, 530, (1, 1, 1)), ("สามแสนแปดหมื่นสี่พันกิโลเมตรครับ", 52, 606, (1, 1, 1))]
def mask(text, size, y, more=""):
    with tempfile.NamedTemporaryFile("w", suffix=".txt") as f:
        f.write(text); f.flush()
        return subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-f", "lavfi", "-i", f"color=black:s={W}x{H}", "-frames:v", "1", "-vf", f"drawtext=fontfile={FONT}:textfile={f.name}:fontsize={size}:fontcolor=white:x=(w-text_w)/2:y={y}{more},format=gray", "-f", "rawvideo", "-"], check=True, stdout=subprocess.PIPE).stdout
out = bytearray(W * H * 4); dark = [0] * (W * H)
for text, size, y, _ in LINES: dark = [min(255, a + 2 * b) for a, b in zip(dark, mask(text, size, y, ",gblur=sigma=9"))]
for i, d in enumerate(dark): out[4 * i + 3] = d * 6 // 10
for text, size, y, ink in LINES:
    for i, m in enumerate(mask(text, size, y)):
        if m:
            for c in range(3): out[4 * i + c] = max(out[4 * i + c], int(m * ink[2 - c]))
            out[4 * i + 3] = max(out[4 * i + 3], m)
pathlib.Path(sys.argv[1]).write_bytes(out)
if len(sys.argv) > 2: subprocess.run(["ffmpeg", "-v", "error", "-y", "-nostdin", "-f", "lavfi", "-i", f"color=0x28508c:s={W}x{H}", "-f", "rawvideo", "-pix_fmt", "bgra", "-s", f"{W}x{H}", "-i", sys.argv[1], "-frames:v", "1", "-filter_complex", "overlay=alpha=premultiplied", sys.argv[2]], check=True)
