
# What this card has besides

It is made for a Raspberry Pi 3 Model A+ alone: what is said above about `kernel8-rpi4.img`, `start4.elf`, `fixup4.dat` and the `.dtb` file does not count here.

| On the card | Licence | Source |
|---|---|---|
| the driver of the Wi-Fi stick, in `kernel8-rpi3.img` | GPL-3.0-or-later, made from OpenBSD's `if_run.c` 1.141 and `rt2860reg.h` 1.35, which are under the ISC licence. Copyright (c) 2008-2010 Damien Bergamini, 2013-2014 Kevin Lo and, for the registers, those named there. `LICENCE-stick.txt` on the card | flow-os-pi, `src/pi/ralink*`; https://github.com/openbsd/src, `sys/dev/usb` and `sys/dev/ic` |
| `COPYING.linux`: the text of the GPL, version 2 | here it is on the card for the parts of Circle that the list above has under that version | kernel.org, as it comes with the firmware |
| `firmware/rt2870.bin`: the program of the Wi-Fi stick, unchanged | `firmware/LICENCE.ralink` on the card: may be passed on unchanged, and nobody may take it apart | https://gitlab.com/kernel-firmware/linux-firmware at `9023bf7dc753c99ea29be742fe4f09d455f379ba` |

The code of this folder: GPL-3.0-or-later.
