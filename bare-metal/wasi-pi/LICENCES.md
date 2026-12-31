# Licences

The code of this folder is under the GNU General Public License, version 3 or later: [LICENSE](LICENSE). Not a product of Raspberry Pi Ltd.

| In `kernel8.img` | Licence | Source |
|---|---|---|
| the kernel and the program's side: monitor, network, files, WASI | GPL-3.0-or-later | this folder; `src/network.cpp` and `src/http.c` began as parts of [../net-boot-pi](../net-boot-pi) |
| Circle 51.1.1. Copyright (C) 2014-2026 R. Stange | GPL-3.0-or-later; some files have parts under MIT, NCSA and LGPL-2.1, named in their heads | https://github.com/rsta2/circle at `20bc3101116de089a9a6deb6d5d909725cbf26be`, with the patches of net-boot-pi |
| FatFs. Copyright (C) ChaN. It reads `boot.txt`; built without anything that writes | its own, like BSD-1-Clause | Circle's `addon/fatfs` |
| the driver of the Wi-Fi stick: `src/pi/ralink.cpp` and `ralink-reg.h` of flow-os-pi | GPL-3.0-or-later, made from OpenBSD's `if_run.c` 1.141 and `rt2860reg.h` 1.35, which are under the ISC licence | [../flow-os-pi](../flow-os-pi) |
| wpa_supplicant. Copyright (c) 2002-2022, Jouni Malinen <j@w1.fi> and contributors | BSD-3-Clause, its whole text is in net-boot-pi's [LICENCES.md](../net-boot-pi/LICENCES.md) | https://github.com/rsta2/hostap at `966cab4a3bc958e7ff304a46d91a6172a1bfecaf` |
| the driver of the Wi-Fi chip, never used, but wpa_supplicant wants it (Circle's `addon/wlan`): from Plan 9 | "GPL version 2" or Lucent Public License 1.02, says Circle's `addon/wlan/Plan9License` | the same as Circle |
| the letters on the monitor: JetBrains Mono | SIL Open Font License 1.1, its whole text is in the file | flow-os-pi's `src/core/letters-px.c` |
| wasm3 0.9.2, the engine, with our [patches/](patches), which are under the same licence. Copyright (c) 2019 Steven Massey, Volodymyr Shymanskyy | MIT, its whole text is at the end of this file | https://github.com/wasm3/wasm3 at `28ecb9af6d2040e474a70f7cb7f43666740141fb` |
| Monocypher 4.0.2: Ed25519, ChaCha20 | BSD-2-Clause or CC0-1.0; we take CC0 | https://monocypher.org |
| a few functions of newlib and libgcc in the program's side, such as `memcpy` | newlib: BSD and MIT; libgcc: GPL-3.0-or-later with the GCC Runtime Library Exception | Arm GNU Toolchain 15.2 |

Only for building and trying, nothing of it is in the kernel, and none of it lies in this folder. `./build` fetches each at a fixed commit or with a checksum:

| What | For | Licence |
|---|---|---|
| wasi-sdk 35, Rust 1.101.0, wasm-tools 1.264.0, wamrc 2.4.6 | the tool box | Apache-2.0 with LLVM exceptions; MIT or Apache-2.0; Apache-2.0 |
| the official tests of WASI, https://github.com/WebAssembly/wasi-testsuite | `./build test`, `./prove` | Apache-2.0 |
| the official tests of WebAssembly, https://github.com/WebAssembly/spec | `./build compare` | Apache-2.0 |
| CoreMark, https://github.com/eembc/coremark | `./build compare` | Apache-2.0, and CoreMark's own rules for the name |
| the engines that were compared | `./build compare` | named in [compare/README.md](compare/README.md). The patches for them have a few lines of each engine, under its licence |

A program that somebody runs with this is not part of it and has a licence of its own.

## wasm3

```
MIT License

Copyright (c) 2019 Steven Massey, Volodymyr Shymanskyy

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
