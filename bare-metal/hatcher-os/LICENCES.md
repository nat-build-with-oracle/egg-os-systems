# Licences

The code of this folder is under the GNU General Public License, version 3 or later: [LICENSE](LICENSE). Not a product of Raspberry Pi Ltd.

| In `hatcher-os.img` | Licence | Source |
|---|---|---|
| our program; `text.c`, `plan.c`, `arrived.h` and the letters of `screen.cpp` are from net-boot-pi | GPL-3.0-or-later | this folder and [../net-boot-pi](../net-boot-pi) |
| Circle 51.1.1. Copyright (C) 2014-2026 R. Stange | GPL-3.0-or-later; some files have parts under MIT, NCSA and LGPL-2.1, named in their heads | https://github.com/rsta2/circle at `20bc3101116de089a9a6deb6d5d909725cbf26be`, with the patches of net-boot-pi |
| FatFs R0.16. Copyright (C) 2025, ChaN | its own, like BSD-1-Clause | Circle's `addon/fatfs` |
| the driver of the card. `emmc.cpp`: Copyright (C) 2013 by John Cronin. `sdhost.cpp`: Copyright (C) 2015-2016 Raspberry Pi (Trading) Ltd., Phil Elwell | MIT; GPL-2.0, and its head does not say "or later". That has to be looked at before anything of this is given to others. net-boot-pi has it, too | Circle's `addon/SDCard` |

The emulated broker is Eclipse Mosquitto (EPL-2.0 or EDL-1.0), from Docker Hub. It is not part of the image.
