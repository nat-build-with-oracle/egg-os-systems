# Licences

The code of this project is under the GNU General Public License, version 3 or (at your option) any later version: see
[LICENSE](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/blob/main/LICENSE), on the card `COPYING.txt`. Linux and many programs of OpenWrt are under
version 2: [tools/COPYING.GPL2](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/blob/main/tools/COPYING.GPL2), on the card `COPYING.GPL2.txt`.

The card has two things side by side: our viewer, which is one program, and [OpenWrt](https://openwrt.org) with Linux, which starts it. They are
separate programs, each under its own licence. The card has OpenWrt's finished packages, without those that a screen does not need, and with our own
start scripts.

**Changed by us, on 27 December 2026:** netifd's `dhcp.sh` asks for an address every second, not every three. And one instruction each in the kernel (`kernel8.img`), in `busybox` and in `libc.so`. OpenWrt made these files for the
Raspberry Pi 4; the processor of a Raspberry Pi 3 has a fault (Arm's erratum 843419) that this way of saying the same avoids.
[tools/a53.py](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/blob/main/tools/a53.py) does it, and says how. Nothing else is changed.

This is not a product of Raspberry Pi Ltd or of the OpenWrt project, and is not endorsed by them; "Raspberry Pi" and "OpenWrt" are their trademarks.

**The sources of a released image are on its release page**, in the file whose name ends with `sources.tar`: OpenWrt's own tree with all its changes and
build recipes, the original source of each program in the tables, and the drivers from Raspberry Pi. A card names, in the last line of its `LICENCES.txt`, the commit of this
project that it was made from.

## Our viewer: `/usr/lib/catlab/cable` and `/usr/lib/catlab/wifi`

| In the program | Licence | Source |
|---|---|---|
| the Linux side and the start scripts | GPL-3.0-or-later | https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt |
| the viewer and the desktop of Cat Lab OS | GPL-3.0-or-later | https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal at `735755e`, its folders `src/core` and `src/art` and the files `src/pi/view.cpp` and `src/pi/pi.h`, not changed. Nothing of Circle is in it. |
| zlib 1.4: unpacks the pictures | zlib | https://github.com/madler/zlib/releases/tag/v1.4 |
| the letters on the monitor: Inter 4.1, regular and semibold | SIL Open Font License 1.1 | https://github.com/rsms/inter |
| the large pictures of the kitten | GPL-3.0-or-later, as far as anybody can own them: they are AI-generated | `src/art` of rpi-vnc-baremetal |
| the sitting kitten in ink | the logo of Cat Lab, our own, drawn again by AI: it may be passed on with this program under GPL-3.0-or-later; as a sign it stands for Cat Lab | `src/art/catlab-ink.png` of rpi-vnc-baremetal |
| the keyboard layouts: xkeyboard-config, as libxkbcommon reads it | MIT and similar | `src/core/keymaps.c` of rpi-vnc-baremetal |
| musl 1.2.5, the C library | MIT | https://musl.libc.org |
| libgcc 14.3 | GPL-3.0 with the GCC Runtime Library Exception | https://gcc.gnu.org |

## OpenWrt 25.12.7

| On the card | Licence |
|---|---|
| Linux 6.12.122 with OpenWrt's changes, its device trees and modules (`kernel8.img`, `*.dtb`, `overlays/`) | GPL-2.0-only |
| cfg80211, brcmfmac: the driver of the Wi-Fi chip, from Linux 6.18.67 (backports) | GPL-2.0-only |
| `raspberrypi-ts`, `panel-ilitek-ili9881c`, `rpi-panel-v2-regulator`, `goodix_ts`: drivers of the official touch displays, from [Raspberry Pi's Linux 6.12](https://github.com/raspberrypi/linux/tree/73f9ff1d14b6117a23b9e089aa1481598ac8eb66), compiled by us, not changed | GPL-2.0 |
| BusyBox 1.37.0: shell, DHCP and small tools | GPL-2.0-only |
| procd, netifd, ubox, fstools, udebug, and the scripts of base-files and wifi-scripts: start, network, modules | GPL-2.0-only |
| ubus, uci, libnl-tiny | LGPL-2.1-only |
| libubox, jsonfilter, iw, libucode, libuclient | ISC |
| wpa_supplicant: the keys of the Wi-Fi | BSD-3-Clause |
| Mbed TLS 3.6.8 | Apache-2.0 or GPL-2.0-or-later |
| json-c 0.18, musl 1.2.5 | MIT |
| libgcc 14.3.0, `libgcc_s.so.1` | GPL-3.0 with the GCC Runtime Library Exception. Its source is https://ftp.gnu.org/gnu/gcc/gcc-14.3.0/gcc-14.3.0.tar.xz with the changes in `toolchain/gcc/patches-14.x` of OpenWrt's tree |
| zlib 1.3.2 | zlib |
| wireless-regdb 2026.09.03: the radio rules of each country | ISC |

`rpi-vnc-openwrt.txt`, next to a finished image, lists every package with its exact version. These sources are also at
https://github.com/openwrt/openwrt/tree/v25.12.7 and https://sources.openwrt.org.

## Programs for the chips

They have no public sources. They are not changed.

| On the card | Licence |
|---|---|
| `start4.elf`, `fixup4.dat`: the firmware of the Raspberry Pi 4; `bootcode.bin`, `start.elf`, `fixup.dat`: that of the Raspberry Pi 3 | `LICENCE.broadcom` on the card: only for use with a Raspberry Pi |
| `cyfmac43455-sdio.*`, `cyfmac43430-sdio.*`: the programs of the Wi-Fi chips | `LICENCE.cypress` on the card: only for use with this maker's chips, and nobody may take them apart |
| `brcmfmac43455-sdio.raspberrypi,*.txt`, `brcmfmac43430-sdio.raspberrypi,*.txt`: the settings of these chips for each board | GPL-2.0 |

## Only for the tests, not on the card

`tools/qemu.patch`, `tools/qemu/` and `web/patches/` change QEMU 11.2.0 and are under QEMU's licence, GPL-2.0-or-later. What is in the web page:
[web/SOURCE.txt](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/blob/main/web/SOURCE.txt).
