#!/usr/bin/env python3
"""Lets a voice satellite of Home Assistant say something: the board with the loudspeaker that is in the room already (#92, "home").

  claw-say.py --find                        what there is that can speak. Makes no sound
  claw-say.py --check                       does the token open the door, and is that satellite there? Makes no sound
  echo "พร้อมแล้วครับ" | claw-say.py          says it, and comes back when it is over

IT IS HEARD IN THE ROOM. So: at most 400 letters at a time and 60 times an hour, and only what comes on the standard input.

The token is Nat's to give, and nobody looks for it anywhere else than in this file: in Home Assistant, at the lower left the own name, "Security", "Long-lived access
tokens", "Create token", copy it, and then
  pbpaste > ~/.local/share/claw-room/ha-token && chmod 600 ~/.local/share/claw-room/ha-token
It goes to --url and nowhere else, never through a redirect, and stands in no log. Whoever has it can do in Home Assistant what its owner can: a user of its own there,
without rights for the house, is better than Nat's.

Python's own library is enough. The action is assist_satellite.announce, Home Assistant 2024.10 or newer; the voice is that of the satellite's own pipeline."""
import argparse, json, os, pathlib, stat, sys, time, unicodedata, urllib.error, urllib.request
ROOM = pathlib.Path.home() / ".local/share/claw-room"
URL = "https://homeassistant.example"
LETTERS, AN_HOUR, PATIENCE = 400, 60, 90                       # s: it answers when all of it is spoken


class No(Exception): pass


class Straight(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_): return None                # the token does not follow to somewhere else


def token(file):
    try: s = file.stat()
    except FileNotFoundError: raise No(f"there is no token yet: {file}. How to make one: --help") from None
    if s.st_uid != os.getuid() or stat.S_IMODE(s.st_mode) & 0o077: raise No(f"others can read {file}: chmod 600")
    t = file.read_text().strip()
    if not t or any(not 32 < ord(c) < 127 for c in t): raise No(f"in {file} is no token")
    return t


def ask(o, path, given=None):
    r = urllib.request.Request(o.url.rstrip("/") + path, None if given is None else json.dumps(given).encode(), {"Authorization": f"Bearer {token(o.token_file)}", "Content-Type": "application/json"})
    try:
        with urllib.request.build_opener(Straight).open(r, timeout=PATIENCE) as f: return json.loads(f.read())
    except urllib.error.HTTPError as e:
        raise No({401: "Home Assistant does not take this token", 404: "Home Assistant does not know this action: is it 2024.10 or newer?", 400: "Home Assistant does not do that: is the satellite there, and can it announce?"}.get(e.code, f"Home Assistant says {e.code}")) from None
    except (OSError, ValueError) as e: raise No(f"Home Assistant does not answer: {getattr(e, 'reason', None) or type(e).__name__}") from None


def speakers(o):
    return [(s["entity_id"], s["state"], s.get("attributes", {}).get("friendly_name", "")) for s in ask(o, "/api/states") if s["entity_id"].split(".")[0] == "assist_satellite"]


def which(o):
    if o.satellite: return o.satellite
    all_ = speakers(o)
    if len(all_) != 1: raise No("which satellite? --satellite " + " or ".join(e for e, *_ in all_) if all_ else "there is no voice satellite")
    return all_[0][0]


def counted(file):
    """Not more than so many in an hour, also when something calls it again and again"""
    now = time.time(); old = [float(t) for t in (file.read_text().split() if file.exists() else []) if now - float(t) < 3600]
    if len(old) >= AN_HOUR: raise No(f"{AN_HOUR} times in this hour already")
    file.write_text("\n".join(map(str, [*old, now])))


def main():
    o = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    o.add_argument("--url", default=URL); o.add_argument("--token-file", type=pathlib.Path, default=ROOM / "ha-token"); o.add_argument("--satellite", default="", metavar="assist_satellite.NAME")
    o.add_argument("--find", action="store_true"); o.add_argument("--check", action="store_true"); o = o.parse_args()
    try:
        if not o.url.startswith("https://") and not o.url.startswith("http://127.0.0.1:"): raise No("only with https: the token would go through the network for everybody to read")
        if o.find:
            for e in speakers(o): print("  ".join(e))
            return 0
        if o.check: print(f"ready: {which(o)}"); return 0
        words = " ".join("".join(c if c.isprintable() or c.isspace() else " " for c in sys.stdin.read(20000)).split())
        if not any(unicodedata.category(c)[0] in "LN" for c in words): raise No("there is nothing to say")
        if len(words) > LETTERS: words = words[:LETTERS].rsplit(" ", 1)[0]
        satellite = which(o); counted(o.token_file.parent / "ha-said"); begin = time.monotonic()
        ask(o, "/api/services/assist_satellite/announce", {"entity_id": satellite, "message": words, "preannounce": False})
        print(f"said, {len(words)} letters in {time.monotonic() - begin:.1f} s"); return 0
    except No as e: print(e, file=sys.stderr); return 1


if __name__ == "__main__":
    sys.exit(main())
