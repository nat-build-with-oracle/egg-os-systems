"""take.py KERNEL-TREE LIST TO: the drivers of the list and all that they need, each as NAME.ko in one folder"""
import pathlib, re, subprocess, sys
k, names, to = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]).read_text().split(), pathlib.Path(sys.argv[3])
# Those of Wi-Fi are made in a folder beside the kernel (backports). The shortest way is the file itself, the longer ones are copies for the packages
there = {p.stem.replace("-", "_"): p for p in sorted(k.resolve().parent.rglob("*.ko"), key=lambda p: -len(p.parts))}; done, missing = set(), []
built_in = {pathlib.Path(l).stem.replace("-", "_") for l in (k / "modules.builtin").read_text().split()}
def take(n):
    n = n.replace("-", "_")
    if n in done or n in built_in: return
    if n not in there: missing.append(n); return
    done.add(n); d = there[n].read_bytes(); needs = re.search(rb"\0depends=([^\0]*)\0", d)
    for x in (needs[1].decode().split(",") if needs else []): x and take(x)
    subprocess.run(["cp", there[n], to / f"{there[n].stem}.ko"], check=True)
for old in to.glob("*.ko"): old.unlink()
for n in names: take(n)
# OpenWrt strips its drivers when it makes a package, and these come from before that. All of the root lies in the memory: with what a debugger wants they take 31 MB there, without it 6
subprocess.run(["aarch64-linux-gnu-strip", "--strip-debug", *sorted(to.glob("*.ko"))], check=True)
print("drivers:", " ".join(sorted(done)))
if missing: sys.exit("missing: " + " ".join(missing))
