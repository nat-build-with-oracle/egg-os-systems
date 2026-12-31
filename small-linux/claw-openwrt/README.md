# claw-openwrt

The system of [`../claw-linux`](../claw-linux/README.md) on a real OpenWrt, for a Raspberry Pi 3 A+: terminal, herdr, thClaws in its cage, the HAT with ears and voice, and the orb. It comes
from the network through the loader of `net-boot-pi`; nothing on the card is written. Issue #194.

**State, 30 December 2026.** `claw-chip-2-openwrt` ran its whole trial of 1800 s on the real board: orb drawn by the graphics chip at 58 to 60 pictures a second, HAT, 14 orders by voice with 14 answers
of the false model, and the loader back by itself. The one before it had no picture, because the driver of the chip makes `/dev/fb0` with 16 bits; `-32` in the words of `--chip` is the remedy.
`claw-chip-4-openwrt`, with the way to a real model, ran on the board on 31 December 2026 for its 30 minutes, without a key for the model. `claw-chip-5-openwrt`, the same with a shell over SSH, has been in the emulator only. (`claw-chip-3-openwrt` was never started: in a very long answer the button brought no quiet.)

| | |
|---|---|
| Base | OpenWrt 25.12.7, `bcm27xx/bcm2710`, procd is number 1 |
| Kernel | 6.12.122 from OpenWrt's source, with the options in `kernel/config` and `kernel/more` |
| C libraries | musl for OpenWrt and the orb of the chip; glibc beside it, in `/lib/aarch64-linux-gnu`, for the programs of claw-linux |
| Programs | those of claw-linux, byte for byte. `/etc/claw-name` makes them say `claw-openwrt` on the start screen, in the log and in the network |
| Size | 163 MB in the memory, 113 MB packed |

## Build

```bash
./build kernel          # once, long. OPENWRT_SRC=FOLDER takes a source that is there already, JOBS=N
./build openwrt         # OpenWrt's root with Mesa
CLAW_ROOT=.../claw-linux/.work/out/root.gz ORB_CHIP=.../openwrt-gpu/.work/orb-chip ./build root
./build pack --emulator --name claw-emulator
```

A package for the board is `./build pack --chip --root NAME --try 1800 --name claw-chip-N-openwrt`. What runs on a real OpenWrt has a name that ends in `-openwrt`.

**Words that this system knows** (`--words "..."`, signed with the plan):

| Word | What it does |
|---|---|
| `claw.text=1` | on trial every line of the log runs over the monitor until the terminal comes, and not only ours. With the graphics chip there is no picture before second 5.5 |
| `claw.door=https://NAME/PATH`, `claw.model=NAME` | go before `door` and `model` in `claw.txt`. So the card stays as it is for another system that reads it. The key is in no plan: it lies in `model.key` on the card |
| `claw.limit=-6.5` | the loudspeaker, at most |

`TO=NAME ./build root` and `./build pack --root NAME` keep several roots side by side. `--chip` gives the monitor to the driver of the graphics chip. That is for the board: the emulator has no such
chip, and there the orb on the processor takes over.

## What is different from claw-linux

- **`root/init` is ours.** OpenWrt's copies the whole root into the memory once more, and there is no room for that.
- **The watchdog.** procd opens and feeds it. `root/etc/init.d/claw` makes procd let go before the keeper starts, so a keeper that hangs still brings a restart.
- **A trial that never comes to anything ends, too.** With `--try` the kernel gets `watchdog.open_timeout=60`: if nobody has opened the watchdog by then, the board restarts.
- **The send queue of the network** is `pfifo_fast`, as in claw-linux, and not OpenWrt's `fq_codel`. With that one a packet of the log was missing in two runs; that it was the cause is likely, not proven.
- **The largest files stay packed** in `/more.sq` and are mounted in their places.
- **No netifd, no firewall.** The network is the keeper's, as in claw-linux. Nobody listens, unless the root was made with keys for SSH, see below.

## Memory

All of the root lies in the memory. The drivers had 25 MB of debug information in them; `kernel/take.py` takes it out, and their code is the same. **Measured in the emulator,** three talks with the false
model: 142 MB available before, 119 to 123 while the voice speaks, 140 after the second. So nothing grows, the voice needs about 20 MB for a moment. On the board it was 53 MB at the least, before the 25 MB were gone.
**Over TLS** (`../claw-linux/test/long.py`), in the emulator: 170 MB quiet, 137 at the least while an answer of 4000 words comes, 141 with 4000 words of thinking before it, 138 over five orders in a row. What is in the cage may
have 96 MB; it takes about 30. If something in there wants more, it is ended, and 54 MB stayed for the rest.

## What was missing in OpenWrt's kernel

Each of these was silent, or looked like something else:

| Missing | What one saw |
|---|---|
| `BLK_DEV_INITRD`, `DEVTMPFS` | no start |
| `DEVMEM` | no log over a restart, no note for the loader |
| vfat is a module | the settings on the card were not read, and the tests did not notice |
| usbhid is a module | no keyboard |
| `brcmfmac-wcc` is a module of its own | no Wi-Fi of the board |
| `DRM_FBDEV_EMULATION` | with the graphics chip there would be no `/dev/fb0`, so no terminal. The emulator cannot show it |
| `PROC_PAGE_MONITOR` | the search for the key of the model could read no memory, and found nothing for that reason |

And in its root:

- The account `network` has the number 101, which is that of thClaws in its cage. The build stops if two accounts share a number.
- `nc` knows no `-w`, and `wget -q` is silent when it is refused. The checks of the cage use both, and a check that cannot knock says nothing about the door. Both come from our busybox.

## Tests

Those of claw-linux, not changed: `test/prove PART...` runs parts of `../claw-linux/prove` with the packages of this folder (`claw-emulator`, `claw-direct`, `claw-broken`; for the upgrades of the
card also a root with `TO=card`). It builds nothing of claw-linux. Its preparation (`.work/prove`, and `.work/prove/far` for `direct`) has to be there. The only word it reads in another way is the name
of the system in the log.

- `test/start.py NAME`: the smallest start.
- `test/watch.py NAME`, with a package of `--try 120`: the keeper hangs, is killed, or the trial is over. Three emulated Pis at once.
- `test/files.py PACKAGE-FOLDER BASE.gz`: every file of a package against where it comes from, and no key in it. Before each package for a board.

**30 December 2026, in the emulator, as many checks green as on claw-linux:** trial-driver 17, direct 70, direct-broken 26, direct-empty 13, cage 17, trial 16, trial-stuck 5, wifi 5, desk 14, look 17,
flags 10, keyboard 8, hub 7, faults 11, button 10, upgrade 28, upgrade-cuts 45, upgrade-stops 45.

**What the emulator cannot do:** start a package for the board. The kernel ends in `bcm2835_power_probe`, because the emulated Pi has no `asb`, the second half of the power controller. And it has no
graphics chip, so it did not show the 16 bits. `test/files.py` looks for the `-32` now.

## Not tested

- On a real board: a real model with a real key, keyboard and mouse, the button, Wi-Fi. How the voice sounds (this kernel has `HZ=100` and no preemption) nobody has said yet.
- The parts of `prove` card, size, egg, orders, empty, torn and images.

## A shell over SSH

`SSH_KEYS=FILE ./build root` puts the public keys of FILE (ed25519, one in a line) into the root. **Whoever has one of these keys is root on the Pi, outside the cage of thClaws, and can read the key of the model.** Without `SSH_KEYS` nothing listens.

```
ssh -o UserKnownHostsFile=/dev/null root@ADDRESS        # the Pi has a new host key after each start: compare the fingerprint with the page Debug (F3) or the log
```

- **Only with a key.** No password for anybody, nothing is passed on in either direction (`-L`, `-R`, agent).
- **Only from the network that the Pi is in itself.** `src/visitors.c` has port 22, looks where somebody comes from, and passes it on to OpenWrt's dropbear, which listens inside the Pi only. Five at once.
- **The host key is made at each start,** in the memory. None is in the package.
- **What is there:** `/bin/ash`, `free`, `top`, `ps`, `dmesg` (the log, there is no logd), `uci`, `scp -O`. It says which version it is and how long the trial goes on. A restart forgets everything.
- **What it costs,** in the emulator: about 1 MB for the two programs. What a visitor adds is lost in the noise of the measurement, 2 MB. A visitor's programs go first when the memory is short.

`test/ssh.py` proves it, with the right key, a foreign one, none, from another network and from the cage.
