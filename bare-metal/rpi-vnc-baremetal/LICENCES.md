# Licences

The code of this project is under the GNU General Public License, version 3 or (at your option) any later version: see
[LICENSE](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/blob/main/LICENSE), on the card `COPYING.txt`.
The sources of everything are at the addresses in this table. A card names, in the last line of its `LICENCES.txt`, the commit of this
project that it was made from.

This is not a product of Raspberry Pi Ltd and is not endorsed by them; "Raspberry Pi" is their trademark.

| On the card | Licence | Source |
|---|---|---|
| our program, in `kernel8-rpi4.img` for the Raspberry Pi 4 and `kernel8-rpi3.img` for the Raspberry Pi 3 Model A+ | GPL-3.0-or-later | https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal |
| Circle 51.1.1, in both files: start, memory, tasks, interrupts, USB, Ethernet, TCP/IP | GPL-3.0-or-later | https://github.com/rsta2/circle at `20bc3101116de089a9a6deb6d5d909725cbf26be`, changed by all files in https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/tree/main/patches. Notices of others in it: `LICENCE-circle.txt` on the card |
| the driver of the Wi-Fi chip, only in `kernel8-rpi3.img` (Circle's `addon/wlan`): from Plan 9 | "GPL version 2" or Lucent Public License 1.02, says Circle's `addon/wlan/Plan9License`: `LICENCE-wifi.txt` on the card | the same, changed by https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/tree/main/patches/pi3 |
| wpa_supplicant, only in `kernel8-rpi3.img`: the keys of the Wi-Fi | BSD-3-Clause: `LICENCE-wifi.txt` on the card | https://github.com/rsta2/hostap at `966cab4a3bc958e7ff304a46d91a6172a1bfecaf`, changed by the same |
| FatFs and the driver of the SD card, only in `kernel8-rpi3.img` | FatFs: its own, like BSD-1-Clause; the driver: MIT, a part of it GPL version 2. `LICENCE-wifi.txt` on the card | Circle's `addon/fatfs` and `addon/SDCard` |
| zlib 1.4, in both files: unpacks the pictures | zlib | https://github.com/madler/zlib/releases/tag/v1.4 |
| the letters on the monitor, in both files: Inter 4.1, regular and semibold | SIL Open Font License 1.1 | https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/blob/main/src/core/shapes.c; https://github.com/rsms/inter; the whole text of it: `LICENCE-font.txt` on the card |
| the large pictures of the kitten, in both files | GPL-3.0-or-later, as far as anybody can own them: they are AI-generated (`alone.jpg` is `look.jpg` without the board) | https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/tree/main/src/art |
| the sitting kitten in ink (start screen, menu bar, panel), in both files | the logo of Cat Lab, our own, drawn again by AI: it may be passed on with this program under GPL-3.0-or-later; as a sign it stands for Cat Lab | `src/art/catlab-ink.png`, packed in `src/core/cat.c` |
| the keyboard layouts, in both files: xkeyboard-config, as libxkbcommon reads it | MIT and similar | https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/blob/main/src/core/keymaps.c; the whole texts: `LICENCE-keymaps.txt` on the card |
| libgcc of Arm's GNU toolchain 15.2, in both files | GPL-3.0 with the GCC Runtime Library Exception | https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads |
| `start4.elf`, `fixup4.dat`: the firmware of the Raspberry Pi 4; `bootcode.bin`, `start.elf`, `fixup.dat`: that of the Raspberry Pi 3; all unchanged | `LICENCE.broadcom` on the card: only for use with a Raspberry Pi | https://github.com/raspberrypi/firmware at `0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68` |
| `bcm2711-rpi-4-b.dtb`: the description of the hardware | GPL-2.0, `COPYING.linux` on the card | https://github.com/raspberrypi/linux at `2fa00bc2d0ecd77c12620f13dbc38aa27a42cf87` (which `extra/git_hash` in the firmware's repository names) |
| `firmware/brcmfmac43455-sdio.*`: the program of the Wi-Fi chip, unchanged | `firmware/LICENCE.cypress` on the card: only for use with this maker's chips, and nobody may take it apart | https://github.com/RPi-Distro/firmware-nonfree at `c9d3ae6584ab79d19a4f94ccf701e888f9f87a53` |

**Before anybody publishes `kernel8-rpi3.img`, or a card with it, one question needs an answer.** Our program and Circle as a whole are under
version 3 of the GPL, and "version 2" alone does not go together with version 3. Two parts that only this file has say version 2, without
"or later":

- The Wi-Fi driver from Plan 9. The historical editions of Plan 9 are under the MIT licence since 2021 (Plan 9 Foundation), but whether that
  covers this driver was not found out.
- The driver of the SD card, `addon/SDCard/sdhost.cpp`, (C) Raspberry Pi (Trading) Ltd. Nobody has asked them. Without it this program could
  read neither `vnc.txt` nor the files of the Wi-Fi chip.

The files of Circle that the list below has under "GPL version 2" raise the same question. Most of them are in `kernel8-rpi4.img`, too.

The changes of the Wi-Fi driver and of wpa_supplicant in `patches/pi3/wlan.patch`, some lines of `src/pi/wifi.cpp`, and the emulated Wi-Fi chip in
`tools/qemu/` are from our other project rpi-flow-baremetal, its commit `72bb23f`.

Circle as a whole says version 3 or later. These of its files that are part of our program name another licence for something in them that
was taken from elsewhere, mostly from Linux (searched: every file in the linker's map, and the headers they use):

- **GPL version 2:** `lib/bcm54213.cpp` and its header (Ethernet), `lib/bcmpciehostbridge.cpp` and its header (PCI Express; parts of it say
  version 2 or later), `lib/bcmrandom200.cpp` (random numbers), `lib/serial.cpp` (some constants), `lib/usb/lan7800.cpp`,
  `lib/usb/usbgamepadps3.cpp`, `usbgamepadps4.cpp`, `usbgamepadxbox360.cpp`, `usbgamepadxboxone.cpp` in the same folder, and
  in `include/circle/`: `bcm2835int.h` and `bcm2836.h` (lists of interrupts and registers), `pci_regs.h` (with the Linux-syscall-note).
- **GPL version 2 or later:** `lib/bcmwatchdog.cpp`, `lib/startup64.S`, `lib/usb/smsc951x.cpp` (says `lib/usb/README`),
  `include/circle/macb.h`.
- **LGPL version 2.1:** `lib/util_fast.S`. **NCSA (LLVM):** `lib/cxa_guard.cpp`.
- **Only in `kernel8-rpi3.img`:** `addon/SDCard/sdhost.cpp` is under GPL version 2, `addon/SDCard/emmc.cpp` under the MIT licence.
- **From Linux, without a version:** `lib/virtualgpiopin.cpp`, a table in `lib/usb/usbmidi.cpp`. `lib/usb/README` names
  the sources of the USB library, with their notices.

The table from USB keys to key codes in `tools/make-keymaps.py` and `test/keys-xkb.c` is from Linux 6.18, `drivers/hid/hid-input.c`,
GPL-2.0-or-later.

`tools/qemu.patch` and `tools/qemu/` change QEMU 11.2.0 and are under QEMU's licence, GPL-2.0-or-later. QEMU is only for the tests; it is not on
the card.
