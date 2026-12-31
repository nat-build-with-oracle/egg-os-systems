# The whole machine in a web page

The unchanged `kernel8-rpi4.img` boots in QEMU 11.2.0 (`-M raspi4b`), which is compiled to WebAssembly and runs in Chrome. The page shows
the monitor and the serial port, and plays keyboard, mouse and everything behind the network cable. No server part, no request to another host.

    KERNEL=.../out/kernel8-rpi4.img CARD=.../out/rpi-vnc-baremetal.img web/machine/build-qemu.sh     # -> .work/web-out/machine/
    python3 web/machine/serve.py .work/web-out/machine 6496                                          # -> http://127.0.0.1:6496/
    node --experimental-websocket web/machine/try.mjs OUTFOLDER http://127.0.0.1:6496/ 75 40:shot    # Chrome does it by itself

The page needs `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` (threads). Where the server does not send
them, as on GitHub Pages, `headers.js` adds them: the page loads itself once more, and then has them. It needs https for that, or 127.0.0.1.
`?size=800x450` gives the Pi a smaller monitor: it is faster. From 640x400, which is the kernel's own limit, to 1920x1080.

## The files

| File | What |
|---|---|
| `Dockerfile`, `build-qemu.sh`, `in-box.sh` | the tool box (Emscripten 5.0.2), and the build in it. Every download has its checksum |
| `cat.mak` | the devices in this QEMU. Four of them (`ARM_GIC`, `OR_IRQ`, `SPLIT_IRQ`, `UNIMP`) and `PCIE_PORT`, `ARM_GICV5` are needed but not selected by QEMU's own `RASPI` |
| `patches/page.patch` | 1 GB of memory instead of 2 (board revision a03111, a real one), cores 1 to 3 off, and wires to `page.c`: where the picture is, what keyboard and tablet still hold |
| `patches/bell.patch` | the threads of QEMU wake each other through shared memory, not through pipes, and its main loop sleeps when it has nothing to do |
| `page.c` | goes into QEMU as `net/page.c`: picture, keys, mouse, network frames. The page calls its functions |
| `patches/wasm-jit.patch` | Kohei Tokunaga's code generator for WebAssembly (v4, January 2026), moved from 10.2.50 to 11.2.0 |
| `machine.js`, `index.html`, `machine.css` | the page |
| `cable.js` | the network: ARP, DHCP, mDNS, TCP for one connection. The computer in it is `../viewer/demo.js` |
| `come.js` | one file as it comes in. When its connection breaks or falls silent, it goes on from there. The same file as in rpi-vnc-openwrt |
| `headers.js` | adds the two headers that a server does not send. The same file as in rpi-vnc-openwrt |
| `ticker.js` | the clock of that network, which also goes on in a tab in the background |
| `serve.py` | the two headers, 127.0.0.1 only. For both pages. With `plain` it does not send them, with `broken` it is a server on a bad day, without them, too |
| `test.mjs` | checks the page: wrong sizes, an emulator that ends or crashes, no memory, a touch screen, fast typing, a tab in the background; and `plain` and `broken`, each with that server |
| `try.mjs` | drives the page in a headless Chrome: pictures, times, serial log; names every request to another host |

## Measured

28 December 2026, headless Chrome 156 on a Core i5-12600K (16 threads), 1280x720 (`test.mjs FOLDER URL time`). Three pairs at a load of 7 to 10:
the page without `bell.patch` and the page with it, always both at the same moment. The first two are times after the click:

| | First picture (the cat, not the black one before) | The Pi has the picture of the demo computer | 21 letters typed at once have arrived after | New pictures each second |
|---|---|---|---|---|
| without | 3.3 to 4.2 s | 29 to 42 s | 3.6 to 5.7 s | 25 to 36 |
| with it | 1.7 s | 7.6 to 9.2 s | 1.0 to 1.2 s | 45 to 48 |

- on a very busy computer (load 58, one pair): the picture of the demo computer after 85 s without it, 35 s with it
- 6 MB to load, unpacked 18 MB
- not measured on a computer with nothing else to do
- an earlier version of this page, at a load of 40 to 45: 0.91 to 0.99 GB for the whole Chrome at its peak

## Decisions

- **Upstream 11.2.0 and not ktock/qemu-wasm:** that fork is QEMU 8.2.0; the network port (GENET) and PCI Express of the Pi 4 came in 11.2.
  11.2.0 builds with Emscripten by itself, but only with the interpreter (TCI). `MODE=tci` builds that; it was never measured here.
- **wasm64 code with 32-bit addresses** (`-sMEMORY64=2`): 1344 MB are enough, and browsers check such addresses for free.
- **The same sources make the same emulator**, byte by byte. By itself QEMU does not: its `decodetree.py` writes C code in the order of
  Python's sets, which is another one in each run, and 22 of the 18,286 functions came out different. `in-box.sh` gives Python a fixed seed.
- **The picture** is read out of the Pi's own frame buffer, on the browser's thread, 60 times a second. It can show half of a new picture; a monitor does, too.
- **The clock of the Pi counts instructions** (`-icount shift=3`: 8 ns for each) while it is busy, and goes on by itself while it waits. With the
  clock of the computer, a load of 63 to 75 made the Pi so late that it gave up on everything ("it takes too long to log in"), and in 2 of 2 runs
  there was no remote picture after 4 minutes; with this, 8 of 8 runs had one, after 98 to 215 s, at a load of 44 to 75. The price: the Pi's own
  times (serial port, top right on its screen) pass more slowly than ours. Shifts 0, 2, 3, 4 were tried twice each: the differences are smaller than those between two runs. 3 leaves
  a wide margin: the remote picture is there when the Pi's clock says 5 s. It also makes a patched watchdog unnecessary, which an earlier version had.
- **How QEMU's threads wake each other:** elsewhere they write into pipes and sleep in `ppoll()`. In a page only the browser's own thread can
  write into a pipe, and Emscripten's `ppoll()` returns at once with "not implemented". So the Pi's processor stood still for every wake-up until
  that thread had time, up to 1215 times a second, and the main loop never slept. With `patches/bell.patch` a wake-up is a flag in the shared
  memory and a bell. The page of rpi-vnc-openwrt had it first.
- **Keys and clicks** wait in `page.c` until the Pi has read those before. QEMU's keyboard keeps 16 events and drops the rest, also that a key
  went up, which the Pi then repeats for ever; and its tablet moves a click that was not read yet to where the pointer is now.
- **Half a second of the Pi** is longer here. For that time after the change to the other computer the program takes no clicks and no keys (a second
  click on "Show it" was not for that one). With a load of 50 a visitor would have lost all that he did in 3.5 s. So what comes after half a second of
  his own waits in the page until the Pi's clock (`page_clock()`) has gone on as far.
- **When QEMU ends:** a crash of a thread comes as an error of its worker, but an `exit()` tells the page nothing. So QEMU's timer counts, and
  after 30 looks (30 s) without a new number the page says that it has stopped.
- **The network** is a QEMU hub with our own plug in it. A slow Pi may not answer for seconds, so TCP waits 8 s before it sends again.

## Known limits

- The numbers of the panel (Ctrl+Alt+S) are those of the emulated Pi, which has no real temperature.
- "Power on" works once; to start again, load the page again.
- Once, before `bell.patch`, the emulator stood still; the page said so after 30 s, but not why. The reason is not known (issue #23).
- Only Chrome 156 on Linux was tried. It needs about 1.4 GB of address space, so it is not for phones.
- In the background the Pi goes on, and takes as much of the processor as before.
- Seen once, with the clock of the computer: "connection ended after 0 s: the address of this Pi has changed", then it connected
  again by itself. That is the kernel, not the emulator: `own` in `src/pi/view.cpp` is still empty between the login and `stay_connected()`, and when `every_second()` runs just then, it
  ends the connection. Slowness makes it likely here; a real Pi has only a very short moment for it.

## Licences

`SOURCE.txt` goes with the page, and the whole texts: `LICENCES-emulator.txt` for the emulator, the others as on the SD card. QEMU is GPL
version 2: whoever publishes the page has to offer the source of this very build too, which is QEMU's archive, `tools/qemu.patch`, this folder, and the libraries at the addresses in `build-qemu.sh`.
