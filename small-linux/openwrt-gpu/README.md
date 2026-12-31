# The graphics chip draws: OpenWrt's Mesa on a Raspberry Pi 3 A+

Issue #166. Two pictures from the chip (VideoCore IV): a cube, 40 s, then the Flow orb as a shader. From the network, **nothing on the card**. The emulator has no such chip: there
it only shows that the system starts and ends well. What the chip can do was read on the real board, below.

    ./build                                   for the emulator. First ../claw-linux/build root, or CLAW_LINUX_WORK=...
    test/start.py                             does it start, and does it end well without a chip?
    ./build pack --emulator --name openwrt-gpu-trial --try 60 && test/start.py trial       does a trial bring the Pi back?
    ./build pack --name glow --try 700        for the board: it restarts by itself after 700 s

## What it is made of, and why it is not yet OpenWrt by itself

OpenWrt's finished kernel (25.12.7, bcm2710) **cannot start from the network:** `CONFIG_BLK_DEV_INITRD` is not set, so it takes no root from the memory, and `/dev/mem` and devtmpfs are missing. So:

| | |
|---|---|
| Kernel, start, network, trial, recorder | those of `../claw-linux` (Linux 6.12.42 of Raspberry Pi), without desk, ears and thClaws |
| Driver of the chip | `vc4` of that same kernel, with the 13 modules that it names and two that it only waits for: `modules` |
| Mesa 25.2.4 with VC4, musl, all libraries | OpenWrt's packages, put together by its ImageBuilder (`packages`). Only the 19 files that `glow` needs come along (`chip.py`), packed in `/chip.sq` and opened at `/openwrt` |
| `glow` | `src/glow.c`: EGL, GBM, GLES 2 and DRM, no desktop. In place of `kmscube`, which wants GStreamer and GLib |

OpenWrt by itself, from the network, needs a kernel that we build ourselves with these three settings.

**The tree of devices:** the loader reads no `config.txt` for Linux, so `build pack` lays `vc4-kms-v3d` onto the tree itself. OpenWrt's own tree has no names in it (`__symbols__`), so it is that of
Raspberry Pi. The overlay wants 256 MB for the chip alone; here it is 64.

**Two drivers that `vc4` does not name:** its HDMI part answers "later" for ever, and without a word, until the I2C bus to the monitor is there (`i2c-bcm2835`). So on the real board, 29 December 2026: no
picture in the first run. The codec of its sound card (`snd-soc-hdmi-codec`) is wanted in the same way. If something is still missing, the log says it: `GLOW: waits:`.

**The memory:** the root lies in it, and there are only 512 MB. OpenWrt's whole root took 66 MB there; the 19 files are 49.5 MB unpacked and 16 MB as squashfs (zstd). The kernel unpacks
what is read and may forget it again. The whole root: 34 MB instead of 84. In the emulator each file is right to the last byte when it is read out of the pack. That the chip draws from it is
not known yet: only the board has one.

## The orb beside the terminal: `src/chip.h`

The driver of the chip brings its own `/dev/fb0`. So the terminal of claw-linux can draw as it always does, and over it lie two layers: the orb from the chip, and letters and the arrow from
the processor. When the orb fills the monitor it takes the place of `fb0`. Whoever ends, or is killed, leaves the terminal there alone: then the orb on the cores can go on.

`test/virtual.sh` proves it in a small x86 computer in QEMU with the kernel's virtual graphics card: six arrangements, each once as layers and once as plain pixels, and the monitor gets the
same picture to the last pixel; after the end and after a kill fb0 is back. **Not shown by it:** that card cannot make a layer larger, and it is not a VC4. 

`orb-chip` is `hat/orb.c` of claw-linux built with `CHIP`: the same program, but the chip draws. The same test starts it and looks at each page; the pictures lie in `.work/virtual/*.png`.

**claw-linux with it is a package of its own:** `./build claw` (add `--false-model` for a trial without a key, `--emulator` for the emulator). The build says whether every other file of claw-linux is
still the same (`test/files.py`). 64 MB belong to the chip when it wants them.

**The memory is tightest while the kernel unpacks the root,** because the packed one still lies there. So Mesa, thClaws, herdr and the library of the voice stay packed (`/chip.sq`, `/more.sq`): the root
takes 150 MB instead of 216. In the emulator it starts with 446 MB, as the board has it, and still with 382; with 350 it does not. The first package had less than 16 MB to spare.


- `/etc/chip` loads the driver before the recorder starts, because the recorder opens `/dev/fb0` at once and keeps it.
- `/usr/bin/orb` first tries the orb of the chip. If there is no chip, or it gives up, the orb on the cores goes on, as ever. `test/claw.py` proves both in the emulator.
- **No sound over HDMI:** the driver would bring a second sound card, and `hat.c` takes the first one.
- The lines that say how quick the orb is also say whether the Pi had enough voltage.

It has not run on the real board yet.

## What to look at on the board

The log has it (`GLOW:`), over the network and in the memory, as with claw-linux:

    glow: drawn by VC4 V3D 2.1, ...           the chip. "llvmpipe" or "softpipe" would be the processor
    glow: 60.0 a second, the longest after 16.9 ms, the chip needs 9.0 ms, 3 % of a core, 55 degrees       (an example, not measured)

**On the real board, a Pi 3 A+, 29 December 2026** (read from its log by black:hatcher):

| | pictures a second | the longest after | of a core | degrees |
|---|---|---|---|---|
| cube | 60.0 | 16.7 ms | 3 to 4 % | 54 |
| orb, first shader, all 1280x720 pixels | 10.0 | 100 ms | 1 % | 54 |
| to compare: claw-pi's orb, on the cores | 60 | 14.8 ms | three cores | 76 |

The second shader does less for each pixel, and `glow FILE SECONDS LINES` draws fewer of them and lets the chip make the picture larger. 54 to 55 degrees at each size:

| orb | pictures a second | the chip needs |
|---|---|---|
| 320x180 | 60 | 7.1 ms |
| 384x216 | 60 | 7.4 ms |
| 480x270 | 60 | 10.4 ms |
| **640x360** | **60** | 13.3 ms, 8 % of one core |
| 960x540 | 30 | 26.5 ms |
| 1280x720 | 28 | 33.8 ms (first 5 s only) |

**Layers** (`src/layers.h`, `glow FILE SECONDS LINES WORDS`): the part of the Pi that sends the picture to the monitor can make a layer larger and lay another one with letters over it. Then the chip draws
only the small orb. On the real board, 29 December 2026:

| orb drawn at | layers | pictures a second | the chip needs |
|---|---|---|---|
| 640x360 | one | 60 | 13.3 ms |
| 480x270 | two | 60 | 7.4 ms |
| 640x360 | two | 60 | 9.8 ms |
| **768x432** | two | **60**, for more than 8 minutes | 13.3 ms, 6 % of one core, 55 degrees |
| 854x480 | two | 30 | 18.0 ms |
| 960x540 | two | 30 | 21.7 ms |

New words are written in about 8 ms. **Not known:** how it looks, whether the letters are sharp and stand without a dark box around them. Nobody has told us yet.

## The shader

`src/orb.frag` is the porthole after `flow-exact.h` of Flow OS. `./build same` compares the two pixel by pixel, on this computer: silent, with a voice, loud, with the flames, with both, and grey. On average
0.16 to 0.30 of 255 apart. At the hard ends of the bars and in the folds of the swirl up to 25 of 230,400 pixels are right only a fifth of a pixel further; none is wrong. It has the bars of a real spectrum, the flush after a loud
moment, the flames while the agent thinks and the grey of the muted microphones, as the orb of claw-linux. **How long the chip needs for each of them is not measured yet:** `glow` shows one after the other and says it. It saves angles where products of coordinates do, because VC4 needs many steps for each sine. What depends only on the time, and the swirl itself, is worked out at the corners of a grid of 64 by 36
(`src/shader.h`) and drawn out between them.

## Two passes, and fewer lines for flames

`glow-packed` on the real board, 30 Dec 2026, one pass, with words as a second layer over it (table of black:hatcher in #166):

| Lines | silent, a voice, grey | flames |
|---|---|---|
| 270 | 60 pictures a second, 8.2 ms | 60, 14.1 ms |
| 360 | 60, 10.9 ms | 30, 19.2 ms |
| 432 | 60, 14.8 ms | 30, 26.5 ms |
| 480 | 30, 20.1 ms | 20, 36.4 ms |
| 540 | 30, 24.2 ms | 20, 44.1 ms |

What has changed after it. **None of this has run on a real Pi yet:**

- **What is soft is drawn half as wide and as high** (`SKY` in `src/orb.frag`), and only the edges for every pixel. The middle of the swirl is worked out exactly, too: there the direction turns within a few pixels.
  The reach of the flames stands in a table of 1024 angles.
- **Every program is used once before anybody looks** (`orb_warm`). On the board the first use of each took 150 to 217 ms.
- **`chip_open` measures flames, unseen.** Does one of five large pictures need more than 14 ms, flames get 480x270 instead of 768x432, from their first picture on. The log says which, and how fast each phase of flames was.

`./build same` holds for it unchanged. The change between the two sizes is tested only without making them larger: the virtual card cannot do that.
