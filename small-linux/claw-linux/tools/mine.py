#!/usr/bin/env python3
"""claw.txt with these lines filled in.   mine.py FROM TO ["NAME = VALUE" ...]. "token_file = FILE" takes the token from a file: a command line can be read by others"""
import os, pathlib, re, sys

text = pathlib.Path(sys.argv[1]).read_text(); to = pathlib.Path(sys.argv[2])
for m in sys.argv[3:]:
    name, _, value = (p.strip() for p in m.partition("="))
    if name == "token": sys.exit("the token comes from a file: token_file = FILE")
    if name == "token_file": name, value = "token", pathlib.Path(value).expanduser().read_text().strip()
    text, n = re.subn(rf"(?m)^{re.escape(name)} *=.*$", lambda _: f"{name} = {value}", text)
    if n != 1: sys.exit(f"claw.txt has no line {name}")
to.unlink(missing_ok=True)
with os.fdopen(os.open(to, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w", newline="") as f: f.write(text.replace("\n", "\r\n"))
