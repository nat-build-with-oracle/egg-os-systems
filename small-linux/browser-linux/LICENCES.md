# Licences

The files of this folder and of `../../bare-metal/browser-pi`: GPL-3.0-or-later. Not a product of Raspberry Pi Ltd or of context.dev.
The full texts are on the running system in `/usr/share/licences`, so they are in `root.gz` on the card.

| On the card | Licence | Source |
|---|---|---|
| `blood-browser`, our build for Armv8.0, with `browser/patches`, with what is built into it | MIT, Copyright (c) context.dev and the notices of its release | https://github.com/context-dot-dev/blood-browser at `49cfe09`; `../../bare-metal/browser-pi/browser/make` |
| Linux 6.12.42-v8+ of Raspberry Pi and its drivers for network adapters | GPL-2.0 with the syscall note: `COPYING.linux` | https://github.com/raspberrypi/linux, the commit is in `extra/git_hash` of https://github.com/raspberrypi/firmware at `0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68` |
| busybox 1.37.0 | GPL-2.0 | Debian 13, source package `busybox` |
| glibc 2.41 | LGPL-2.1-or-later | Debian 13, source package `glibc` |
| `rtl_nic/rtl815*.fw`: firmware for Realtek adapters | Realtek's own: may be passed on, not changed | Debian 13, `firmware-realtek` |
| `rt2870.bin`, the program of the Wi-Fi stick, unchanged | `LICENCE.ralink`: may be passed on unchanged | as in `../../bare-metal/flow-os-pi` |
| `brcmfmac43455-sdio.*`, the program of the Pi's own Wi-Fi chip, unchanged | `LICENCE.cypress`: only for use with this maker's chips | the same |
| wpa_supplicant 2.12.2, Copyright (c) Jouni Malinen and others | BSD-3-Clause | https://w1.fi/releases/wpa_supplicant-2.12.2.tar.gz, `tools/make-wifi.sh` |
| libnl 3, inside of wpa_supplicant | LGPL-2.1 | Debian 13, source package `libnl3` |
| `regulatory.db`: which country allows which radio | ISC | Debian 13, `wireless-regdb` |
| certificates of authorities | MPL-2.0 | Debian 13, `ca-certificates` |
| Liberation fonts | SIL OFL 1.1 | Debian 13, `fonts-liberation` |
| Noto Sans Thai, Noto Serif Thai, Noto Color Emoji | SIL OFL 1.1 | Debian 13, `fonts-noto-core`, `fonts-noto-color-emoji` |
| IBM Plex Sans Thai and JetBrains Mono, as pictures of letters in `browser-pi` | SIL OFL 1.1 | `../../bare-metal/flow-os-pi` |
| stb_image 2.34 by Sean Barrett, in `browser-pi` | public domain or MIT; we take the public domain | https://github.com/nothings/stb at `21866938dc8288aec83f31bb02e655a0d3847cd7` |
| `bootcode.bin`, `start.elf`, `fixup.dat`: the firmware of the Pi 3, unchanged | `LICENCE.broadcom` on the card: only for use with a Raspberry Pi | the same repository as the kernel |

Before this card goes to anyone outside: the GPL asks that the sources of Linux and busybox are offered with it.
