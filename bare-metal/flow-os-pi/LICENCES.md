# Licences

The code of this project is under the GNU General Public License, version 3 or (at your option) any later version: see [LICENSE](LICENSE).
This is not a product of Raspberry Pi Ltd and is not endorsed by them; "Raspberry Pi" is their trademark.

| On the card | Licence | Source |
|---|---|---|
| our system, in `kernel8-rpi4.img` (Raspberry Pi 4) and `kernel8.img` (Raspberry Pi 3 Model A+) | GPL-3.0-or-later | this folder |
| Circle 51.1.1, in the same files: start, memory, tasks, interrupts, USB, Ethernet, TCP/IP, SD card | GPL-3.0-or-later, and [some parts of others](#parts-of-others-in-circle) | https://github.com/rsta2/circle at `20bc3101116de089a9a6deb6d5d909725cbf26be`, with [patches/](patches) |
| the driver of the Wi-Fi chip, in the same files (Circle's `addon/wlan`): from Plan 9 | "GPL version 2" or Lucent Public License 1.02, says Circle's `addon/wlan/Plan9License` | the same |
| wpa_supplicant, in the same files; ssh takes SHA-256 from it | [BSD-3-Clause](#bsd-licence-of-wpa_supplicant). Copyright (c) 2002-2022, Jouni Malinen <j@w1.fi> and contributors | https://github.com/rsta2/hostap at `966cab4a3bc958e7ff304a46d91a6172a1bfecaf` |
| Monocypher 4.0.2, in the same files: the cryptography of ssh (X25519, Ed25519, ChaCha20, Poly1305) | BSD-2-Clause or CC0-1.0, whichever you like. We take CC0. Copyright (c) 2017-2023 Loup Vaillant, Michael Savage, Fabio Scotoni | https://monocypher.org/download/monocypher-4.0.2.tar.gz |
| mlkem-native 2.1.0, in the same files: ML-KEM-768 for the key exchange of ssh | Apache-2.0, ISC or [MIT](#mit-licence), whichever you like. Copyright (c) The mlkem-native project authors | https://github.com/pq-code-package/mlkem-native at `v2.1.0` |
| the lists for the 3D part of a Raspberry Pi 3, in `kernel8.img`: [src/core/v3d.c](src/core/v3d.c), used by nothing but the command `gpu` | ours, written after Broadcom's "VideoCore IV 3D Architecture Reference Guide". The order of the records, the empty store before the first tile, the place of the tile lists and some instruction words of the shader are those of asurati/x03: [BSD-2-Clause](#bsd-licence-of-x03). Copyright (c) 2021 Amol Surati. The registers and the layer message are facts that we read in Linux (`vc4_firmware_kms.c`, `vc4_regs.h`), none of its code is here | https://docs.broadcom.com/doc/12358545, https://github.com/asurati/x03 |
| the loop in which cores 1 to 3 wait between two systems, in the same files: `leave_piece` in [src/pi/leave.S](src/pi/leave.S) | ours, after the one in Raspberry Pi's `armstub8.S`: [BSD-3-Clause](#bsd-licence-of-armstub8s). Copyright (c) 2016-2019 Raspberry Pi (Trading) Ltd., Copyright (c) 2016 Stephen Warren <swarren@wwwdotorg.org> | https://github.com/raspberrypi/tools/blob/master/armstubs/armstub8.S |
| FatFs, in the same files: the files on the card | its own, like BSD-1-Clause | Circle's `addon/fatfs` |
| the letters on the screen, in the same files: JetBrains Mono | SIL Open Font License 1.1 | [src/core/letters-px.c](src/core/letters-px.c), which has the whole text of it |
| the letters of the Thai texts, in the same files: IBM Plex Sans Thai Looped and IBM Plex Sans, both SemiBold | SIL Open Font License 1.1 | [src/core/thai-font.c](src/core/thai-font.c), which has the whole text of it, made from https://github.com/IBM/plex at `8b06138d4db20ddf4436d25717e9e6fe0be7ed7f` |
| where Thai words begin, a table in the same files | our own numbers, learned from sentences of [Common Voice](https://github.com/common-voice/common-voice) (CC0) that PyThaiNLP's newmm (word list: CC0) and deepcut (MIT) had cut into words | [src/core/thai-words.c](src/core/thai-words.c), [tools/cut-thai.py](tools/cut-thai.py) |
| the small net that knows a voice when it hears one, in the same files | our own numbers, see [below](#what-the-small-net-has-heard) | [src/core/phrase-net.h](src/core/phrase-net.h), [tools/phrases/](tools/phrases) |
| `ears.bin`, only if you put one there: a model for Thai speech, in the form of [tools/ears/](tools/ears) | that of the model it was made from: [see below](#speech-models) | [tools/ears/README.md](tools/ears/README.md) names them, and where to get them |
| `words.bin`, only if you put one there: how often which words follow each other in the texts that it was made from | that of these texts: [see below](#speech-models) | [tools/ears/get.sh](tools/ears/get.sh) fetches them, [make-words.py](tools/ears/make-words.py) counts |
| libgcc and libm of Arm's GNU toolchain 15.2, in the same files | GPL-3.0 with the GCC Runtime Library Exception; newlib: BSD and similar | https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads |
| `start4.elf`, `fixup4.dat`: the firmware of the Raspberry Pi 4, and `bootcode.bin`, `start.elf`, `fixup.dat`: that of the 3 A+, unchanged | `LICENCE.broadcom` on the card: only for use with a Raspberry Pi | https://github.com/raspberrypi/firmware at `0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68` |
| `bcm2711-rpi-4-b.dtb`: the description of the hardware | GPL-2.0, `COPYING.linux` on the card | https://github.com/raspberrypi/linux |
| `firmware/brcmfmac43455-sdio.*`: the program of the Wi-Fi chip, unchanged | `firmware/LICENCE.cypress` on the card: only for use with this maker's chips, and nobody may take it apart | https://github.com/RPi-Distro/firmware-nonfree at `c9d3ae6584ab79d19a4f94ccf701e888f9f87a53` |
| the driver of the Wi-Fi stick, in both kernels: [src/pi/ralink.cpp](src/pi/ralink.cpp), [ralink-reg.h](src/pi/ralink-reg.h) | GPL-3.0-or-later, made from OpenBSD's `if_run.c` 1.141 and `rt2860reg.h` 1.35, which are under the ISC licence. Copyright (c) 2008-2010 Damien Bergamini, 2013-2014 Kevin Lo and, for the registers, those named in the file. Both files carry the whole notice | https://github.com/openbsd/src, `sys/dev/usb` and `sys/dev/ic` |
| `firmware/rt2870.bin`: the program of the Wi-Fi stick, unchanged | `firmware/LICENCE.ralink` on the card: may be passed on unchanged, and nobody may take it apart | https://gitlab.com/kernel-firmware/linux-firmware at `9023bf7dc753c99ea29be742fe4f09d455f379ba` |

How the orb looks and what it takes from the sound is from two programs, both under the [MIT licence](#mit-licence) at the end of this file:
- `flowengine-wgpu`, Copyright (c) 2026 Nat: https://github.com/Soul-Brews-Studio/nat-build-with-oracle at `7599be126ae21341d5d6bc4fcd87d692064725d2`;
- `the-oracle-voice`, Copyright (c) 2026 Soul Brews Studio.

**One question is open**, and needs an answer before anybody publishes this folder or a built card: some originals are under GPL version 2 alone, and
that does not go together with the version 3 of everything else here.

- The Wi-Fi driver from Plan 9. The historical editions of Plan 9 are under the MIT licence since 2021 (Plan 9 Foundation), but whether that covers this
  driver was not found out.
- Files of Circle that are ported from Linux, or have a part of it, and name version 2 for the original: in `lib/` `bcmpciehostbridge.cpp` (PCI Express),
  `bcm54213.cpp` (Ethernet) and `bcmrandom200.cpp` (random numbers), all three for a Pi 4, `serial.cpp` and `multicore.cpp`; `addon/SDCard/sdhost.cpp`
  (the SD card of a Pi 3 A+); headers such as `bcm2835int.h`, `bcm2836.h` and `pci_regs.h`; and what `lib/usb/` has from Linux's driver for USB 3. Circle as
  a whole says version 3 or later. Whether it can say so for these files was not found out either.

## Parts of others in Circle

Circle's files say in their heads whose work is in them. Most of that is under Circle's own licence. These parts, which end up in the kernels, are not:

- `addon/SDCard/emmc.cpp`, the SD card of a Pi 4: Copyright (C) 2013 by John Cronin, [MIT licence](#mit-licence).
- `lib/usb/`: from CSUD, Copyright (c) 2012 Alex Chadwick, [MIT licence](#mit-licence), and from drivers of Linux. `lib/usb/README` has the notices of all.
- `lib/cxa_guard.cpp`: after a file of LLVM, Copyright (c) 2003-2010 University of Illinois at Urbana-Champaign, [University of Illinois/NCSA](#licence-of-llvm).
- `lib/util_fast.S`: a part of the library "copies and fills" by Simon Hall, LGPL-2.1.
- the files of the next section.

## The landing page

[site/](site) is ours. Its letters are made from IBM Plex Sans Thai, with fewer signs and therefore under another name, and from JetBrains Mono: SIL Open Font
License 1.1. The finished `index.html` has parts of Tailwind CSS and of daisyUI in it, both MIT.

## Speech models

No model is part of this folder, and none is in a card that `./build card` makes, unless you have put one into `.work/`. If you pass such a card on:

- **OpenThai2.1 ASR Edge** of iApp Technology: OpenThai Community License 1.1. Free for research, teaching and personal use, and for commercial use up to a
  revenue of USD 10 million a year. Give its `LICENSE` and `NOTICE` along ([get.sh](tools/ears/get.sh) fetches both, and
  `./build card` puts them onto the card), and this sentence: "Based on OpenThai2.1 ASR Edge made available by iApp Technology Co., Ltd. under the OpenThai Community License 1.1.
  Modified by ..." with your name. What we change: the numbers are rounded to 7 bits and stand in another order.
- **Pathumma STT** of NECTEC: [CC-BY-4.0](https://creativecommons.org/licenses/by/4.0/). Name them, and say that the numbers were rounded.
- **Typhoon ASR Edge** of SCB 10X: [CC-BY-SA-4.0](https://creativecommons.org/licenses/by-sa/4.0/). The same, and the rounded model stays under this licence.
- `words.bin` holds how often which pieces of words follow each other. Wikipedia is under CC-BY-SA-4.0: name it. CC-100 (web pages) and the subtitles
  (from http://www.opensubtitles.org/, a link that their collectors ask for) are meant for research, and nobody can give a licence for all that is in them.
  A list from Wikipedia alone works, too: as well with read sentences, a little worse with everyday ones.

[test/moon.wav](test/moon.wav) is one sentence of [FLEURS](https://huggingface.co/datasets/google/fleurs) by Google
(CC-BY-4.0): the clip 10101128707722413083 of the Thai test set, unchanged.

[tools/qemu.patch](tools/qemu.patch) and [tools/qemu/](tools/qemu) change QEMU 11.2.0 and are under QEMU's licence, GPL-2.0-or-later. QEMU is only
for the tests; it is not on the card. The box of [tools/speech/gpu/](tools/speech/gpu) fetches OpenVINO (Apache-2.0), Intel's
drivers for its GPUs (MIT), NumPy and OpenBLAS (BSD-3-Clause) when it is built; it runs on the computer that helps the Pi, not on the Pi.

OpenSSH's client is in the box with the tools, for `./run ssh` and the tests. It is not on the card, and nothing of it is in our `ssh.c`.

Parts of this project come from [rpi-vnc-baremetal](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal) (GPL-3.0-or-later).

## What the small net has heard

It was trained with these public collections. None of their sounds is in the net or in this repository.

- [FLEURS](https://huggingface.co/datasets/google/fleurs) by Google (CC-BY-4.0): Thai sentences. Where in them somebody speaks was marked by
  [Silero VAD](https://github.com/snakers4/silero-vad) (MIT).
- [FSD50K](https://zenodo.org/records/4060432) by Eduardo Fonseca, Xavier Favory, Jordi Pons, Frederic Font and Xavier Serra: only clips under CC0 and
  CC-BY, and none with a voice in it.
- [DEMAND](https://zenodo.org/records/1227121) by Joachim Thiemann, Nobutaka Ito and Emmanuel Vincent (CC-BY-4.0): rooms, streets, a car.
- A part of the [Free Music Archive](https://huggingface.co/datasets/benjamin-paine/free-music-archive-commercial-16khz-full), pieces whose licence allows
  commercial use.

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

## BSD licence of x03

Copyright (c) 2021 Amol Surati

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
DAMAGE.

## BSD licence of armstub8.S

Copyright (c) 2016-2019 Raspberry Pi (Trading) Ltd.
Copyright (c) 2016 Stephen Warren <swarren@wwwdotorg.org>
All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

- Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.
- Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software
  without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
DAMAGE.

## Licence of LLVM

University of Illinois/NCSA Open Source License

Copyright (c) 2003-2010 University of Illinois at Urbana-Champaign. All rights reserved.

Developed by: LLVM Team, University of Illinois at Urbana-Champaign, http://llvm.org

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal
with the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

- Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimers.
- Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimers in the documentation
  and/or other materials provided with the distribution.
- Neither the names of the LLVM Team, University of Illinois at Urbana-Champaign, nor the names of its contributors may be used to endorse or promote
  products derived from this Software without specific prior written permission.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE CONTRIBUTORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS WITH
THE SOFTWARE.

## MIT licence

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
