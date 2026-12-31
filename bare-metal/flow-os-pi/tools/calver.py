#!/usr/bin/env python3
"""The next version of this system: v{year}.{month}.{day}-alpha.{time}, the time in Bangkok without its colon (9:37 is 937).

  tools/calver.py            the version now, the newest tag, and the next version; it writes nothing
  tools/calver.py --apply    writes the next version into the file VERSION, and nothing else: no commit, no tag

It stays "alpha" until somebody has run the system on a real Raspberry Pi.
"""
import datetime, pathlib, re, subprocess, sys

FILE = pathlib.Path(__file__).resolve().parent.parent / "VERSION"
if sys.argv[1:] not in ([], ["--check"], ["--apply"]):
    sys.exit(__doc__)


def order(version):
    parts = re.fullmatch(r"v(\d+)\.(\d+)\.(\d+)-alpha\.(\d+)", version)
    return [int(n) for n in parts.groups()] if parts else sys.exit(f'VERSION holds "{version}", and that is no version like v26.12.27-alpha.937')


old = FILE.read_text().strip() if FILE.exists() else None
t = datetime.datetime.now(datetime.timezone(datetime.timedelta(hours=7)))
new = f"v{t:%y}.{t.month}.{t.day}-alpha.{t.hour * 100 + t.minute}"
tags = subprocess.run(["git", "-C", str(FILE.parent), "tag", "--list", "rpi-flow-baremetal/v*", "--sort=-creatordate"],
                      capture_output=True, text=True).stdout.split()
print(f"now         {old or 'none'}\nnewest tag  {tags[0] if tags else 'none'}\nnext        {new}")
if old and order(new) <= order(old):
    sys.exit("The next version has to be later than the one now: wait a minute")
if sys.argv[1:] == ["--apply"]:
    FILE.write_text(new + "\n")
    print("written into VERSION; ./build puts it into the system")
