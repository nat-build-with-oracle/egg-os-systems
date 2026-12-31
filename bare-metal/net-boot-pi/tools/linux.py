"""small-linux of board-os-template as a system that needs nothing from the card: for pack.py.

Its programs are OpenWrt's, taken from the card that the template builds. The kernel is that of Raspberry Pi, because OpenWrt's cannot take a root from the
memory: it is built without CONFIG_BLK_DEV_INITRD. So OpenWrt's kernel modules are left out; the egg needs none."""
import gzip, pathlib, shutil, subprocess, sys, tempfile

at = pathlib.Path("/work/linux")


def run(*c, **kw): return subprocess.run([str(x) for x in c], check=True, stdout=subprocess.PIPE, **kw).stdout


def pieces(emulator, word, more=None):
    tmp = pathlib.Path(tempfile.mkdtemp(dir="/work"))
    try:
        run("dd", f"if={at}/small-linux.img", f"of={tmp}/root.squashfs", "bs=512", f"skip={start(at / 'small-linux.img', 2)}", "status=none")
        r = subprocess.run(["unsquashfs", "-q", "-n", "-no-xattrs", "-d", tmp / "root", tmp / "root.squashfs"], capture_output=True, text=True)
        wrong = [l for l in r.stderr.splitlines() if l and "/dev/console, because you're not superuser" not in l]       # the kernel brings that one
        if wrong or r.returncode not in (0, 2): sys.exit("\n".join(wrong) or f"unsquashfs: {r.returncode}")
        shutil.rmtree(tmp / "root/lib/modules")
        if more:                                        # the system "mqtt": get-mqtt.sh has made it. Its own programs come instead of the egg and of OpenWrt's Wi-Fi
            for old in ("S11egg", "S19wpad"): (tmp / "root/etc/rc.d" / old).unlink()
            shutil.copytree(more, tmp / "root", symlinks=True, dirs_exist_ok=True)
        # As in an image of OpenWrt that starts from the memory (target/linux/generic/other-files/init). It must not look for a disk
        (tmp / "root/init").write_text("#!/bin/sh\nexport INITRAMFS=1\nexec /sbin/init\n"); (tmp / "root/init").chmod(0o755)
        names = b"\0".join(sorted(str(p.relative_to(tmp / "root")).encode() for p in (tmp / "root").rglob("*")))
        root = gzip.compress(run("cpio", "-o", "-0", "-H", "newc", "-R", "0:0", "--quiet", "--reproducible", input=names, cwd=tmp / "root"), 9, mtime=0)
        tree = tmp / "tree.dtb"
        shutil.copy(at / "bcm2710-rpi-3-b-plus.dtb", tree)                      # that of the 3 A+ as well
        put = lambda *c: run("fdtput", *c)
        put("-t", "s", tree, "/chosen", "bootargs", " " * 1300)                 # room: the loader writes the words into it, and where the root is
        for end in ("start", "end"): put("-t", "x", tree, "/chosen", f"linux,initrd-{end}", "0")
        if more:                                        # the page with the loader's note, so that a restart that somebody wants is not taken for a failure
            put("-c", tree, "/reserved-memory/net-boot@61000"); put("-t", "x", tree, "/reserved-memory/net-boot@61000", "reg", *(["0"] * (cells(tree, "address") - 1)), "61000", *(["0"] * (cells(tree, "size") - 1)), "1000")
            put(tree, "/reserved-memory/net-boot@61000", "no-map")
        if emulator:                                    # it lacks half of the power controller, and resets the Pi when Linux asks for it. The other half is the watchdog
            pm = run("fdtget", tree, "/__symbols__", "pm").decode().strip()
            reg = run("fdtget", "-t", "x", tree, pm, "reg").decode().split()
            put("-t", "x", tree, pm, "reg", *reg[:2]); put("-t", "s", tree, pm, "reg-names", "pm")
        serial = "console=ttyAMA1,115200 ignore_loglevel dwc_otg.fiq_fsm_enable=0 dwc_otg.lpm_enable=0" if emulator else "8250.nr_uarts=1 console=ttyS0,115200 quiet"
        words = f"word={word} {serial} fbcon=map:1 panic=5 bcm2708_fb.fbdepth=32 bcm2708_fb.fbswap=1"
        return {"kernel": gzip.decompress((at / "kernel8.img").read_bytes()), "tree": tree.read_bytes(), "root": root}, words
    finally:
        shutil.rmtree(tmp)


def cells(tree, what): return int(run("fdtget", tree, "/reserved-memory", f"#{what}-cells"))


def start(card, n):
    import json
    return json.loads(run("sfdisk", "-J", card))["partitiontable"]["partitions"][n - 1]["start"]
