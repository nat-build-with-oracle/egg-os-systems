#!/usr/bin/env python3
"""Are there two different things with the same name in a built system? Two classes "Door" in two files of C++ are not allowed, but nobody says so: the linker keeps
one of them for both, and then one file runs the code of the other. Twice on 29 December 2026: the ssh door of remote.cpp against the one of claw-pi/src/live.cpp, and
against that of the loader (#90). The remedy: put such a class into a namespace without a name, and it belongs to its file alone.

  one-name.py NM FILE.o ...      NM: the nm of the compiler. 1 if there are any

What is written in a header and used by many files is in many objects, too, but it is the same everywhere. So only names count whose size is not the same."""
import collections, subprocess, sys

def names(nm, files):
    seen = collections.defaultdict(dict)
    for line in subprocess.run([nm, "-S", "-C", "-A", *files], capture_output=True, text=True, check=True).stdout.splitlines():
        file, _, rest = line.rpartition(".o:"); part = rest.split(None, 3)                         # place, size, kind, name. Without a size it is not defined here
        if len(part) == 4 and part[2] in "WVuwv": seen[part[3]][file.rpartition("/")[2] + ".o"] = int(part[1], 16)
    return seen

if __name__ == "__main__":
    bad = [(name, files) for name, files in sorted(names(sys.argv[1], sys.argv[2:]).items()) if len(set(files.values())) > 1]
    for name, files in bad: print(f"two different things are called {name}: " + ", ".join(f"{f} ({n} bytes)" for f, n in sorted(files.items())))
    sys.exit(bool(bad))
