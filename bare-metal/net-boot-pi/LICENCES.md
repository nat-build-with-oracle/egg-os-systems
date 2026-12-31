# Licences

The code of this folder is under the GNU General Public License, version 3 or later: [LICENSE](LICENSE). Not a product of Raspberry Pi Ltd.

| On the card | Licence | Source |
|---|---|---|
| the loader, in `kernel8.img` | GPL-3.0-or-later | this folder; `leave.S`, `start.cpp` and `text.c` are made from flow-os-pi |
| Circle 51.1.1, in the same file. Copyright (C) 2014-2026 R. Stange | GPL-3.0-or-later; some files have parts under MIT, NCSA and LGPL-2.1, named in their heads | https://github.com/rsta2/circle at `20bc3101116de089a9a6deb6d5d909725cbf26be`, with [patches/](patches) |
| FatFs, in the same file. Copyright (C) ChaN | its own, like BSD-1-Clause | Circle's `addon/fatfs` |
| Monocypher 4.0.2, in the same file: Ed25519 | BSD-2-Clause or CC0-1.0; we take CC0 | https://monocypher.org |
| the driver of the Wi-Fi chip, in the same file; never used, but wpa_supplicant wants it (Circle's `addon/wlan`): from Plan 9 | "GPL version 2" or Lucent Public License 1.02, says Circle's `addon/wlan/Plan9License` | the same as Circle |
| wpa_supplicant, in the same file | [BSD-3-Clause](#bsd-licence-of-wpa_supplicant). Copyright (c) 2002-2022, Jouni Malinen <j@w1.fi> and contributors | https://github.com/rsta2/hostap at `966cab4a3bc958e7ff304a46d91a6172a1bfecaf` |
| the driver of the Wi-Fi stick, in the same file: `src/pi/ralink.cpp` and `ralink-reg.h` of flow-os-pi | GPL-3.0-or-later, made from OpenBSD's `if_run.c` 1.141 and `rt2860reg.h` 1.35, which are under the ISC licence. Copyright (c) 2008-2010 Damien Bergamini, 2013-2014 Kevin Lo and, for the registers, those named in the file. Both files carry the whole notice | https://github.com/openbsd/src, `sys/dev/usb` and `sys/dev/ic` |
| `bootcode.bin`, `start.elf`, `fixup.dat`: the firmware of the Pi 3, unchanged | `LICENCE.broadcom` on the card: only for use with a Raspberry Pi | https://github.com/raspberrypi/firmware at `0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68` |
| `firmware/rt2870.bin`: the program of the Wi-Fi stick, unchanged | `firmware/LICENCE.ralink` on the card: may be passed on unchanged, and nobody may take it apart | https://gitlab.com/kernel-firmware/linux-firmware at `9023bf7dc753c99ea29be742fe4f09d455f379ba` |

What the systems `small-linux` and `mqtt` bring along comes over the network and is not on the card:

| Piece | Licence | Source |
|---|---|---|
| the kernel, its modules and the device tree | GPL-2.0 | https://github.com/raspberrypi/firmware at `0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68`, made from https://github.com/raspberrypi/linux |
| the programs of OpenWrt 25.12.7 | each its own, most of them GPL-2.0 | https://openwrt.org |
| Mosquitto 2.0.23 | EPL-2.0 or BSD-3-Clause | https://mosquitto.org, package of OpenWrt |
| cJSON 1.7.19, c-ares 1.34.9 | MIT | packages of OpenWrt |
| `rt2870.bin` | as above | package `rt2800-usb-firmware` of OpenWrt |

The corrections of Circle in `patches/` are under the licence of Circle, GPL-3.0-or-later.

## BSD licence of wpa_supplicant

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

3. Neither the name(s) of the above-listed copyright holder(s) nor the
   names of its contributors may be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## ISC licence of the driver of the Wi-Fi stick

Copyright (c) 2008-2010 Damien Bergamini <damien.bergamini@free.fr>
Copyright (c) 2013-2014 Kevin Lo

Permission to use, copy, modify, and distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
