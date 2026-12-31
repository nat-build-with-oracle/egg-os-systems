#!/usr/bin/env python3
"""In the tool box: a copy of a card with this token in its browser.txt.   mine.py FROM TO [LINE=VALUE ...], the token comes on standard input.
LINE=VALUE is for the tests: a real Wi-Fi password is typed into browser.txt on the card, by the person whose it is"""
import pathlib, re, shutil, subprocess, sys

card, mine, *more = sys.argv[1:]; token = sys.stdin.read().strip()
if not re.fullmatch(r"[A-Za-z0-9._~-]{16,71}", token): sys.exit("a token has 16 to 71 letters and digits")
shutil.copyfile(card, mine); pathlib.Path(mine).chmod(0o600)
text = pathlib.Path("/lab/card/browser.txt").read_text()
text = re.sub(r"(?m)^token *=.*$", f"token = {token}", text)
for m in more:
    name, value = m.split("=", 1); text, n = re.subn(rf"(?m)^{name} *=.*$", lambda _: f"{name} = {value}", text)
    if n != 1: sys.exit(f"browser.txt has no line {name}")
text = text.replace("\n", "\r\n")
subprocess.run(["mcopy", "-o", "-i", f"{mine}@@4M", "-", "::browser.txt"], input=text.encode(), check=True)
