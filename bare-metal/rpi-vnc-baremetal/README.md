# rpi-vnc-baremetal

A Raspberry Pi 4, or a Raspberry Pi 3 Model A+, that shows the screen of another computer, and nothing else. There is no Linux on it, and no
other operating system: one program of 2 or 3 MB, most of it pictures of a cat, drives the network, the monitor and the USB ports itself.

<p align="center"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/power-on.gif" width="100%" alt="Power on: the kitten in ink, the desktop, and then the screen of the other computer"></p>
<p align="center"><sub><b>Power on, and it finds the other computer.</b> Real speed, on an emulated Raspberry Pi 4</sub></p>

<table>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/desktop-windows.gif" width="100%" alt="Windows, dock and menu, moved with the mouse"><br><sub><b>The desktop.</b> Windows, dock and menu, without any graphics library</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/work.gif" width="100%" alt="Typing and drawing a cat on the remote computer"><br><sub><b>Work on the other computer</b> with mouse and keyboard (2x speed)</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/cable-out-in.gif" width="100%" alt="The network cable is pulled out and put back"><br><sub><b>Pull the cable</b> and it says so; put it back and it goes on by itself (2x speed)</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/panel-on-off.gif" width="100%" alt="A panel with processor, memory and network"><br><sub><b>Ctrl+Alt+S:</b> processor, memory and network of the Pi</sub></td>
</tr>
</table>

<details>
<summary><b>More pictures</b></summary>

<table>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/desktop.png" width="100%" alt="The desktop"><br><sub>Connected</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/start.gif" width="100%" alt="From power on straight to the remote screen"><br><sub>Without the desktop: from power-on straight to the remote screen</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/page-server.png" width="100%" alt="Three windows"><br><sub>Cable, address and server</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/menu.png" width="100%" alt="The open menu"><br><sub>The menu</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/cable-out.png" width="100%" alt="The kitten holds a loose cable"><br><sub>No network cable</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/server-down.png" width="100%" alt="The kitten looks through a magnifying glass"><br><sub>The other computer is there, but shares no screen</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/password-needed.png" width="100%" alt="The server wants a password"><br><sub>The server wants a password</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/wiki/Soul-Brews-Studio/rpi-vnc-baremetal/gallery/remote-drawing.png" width="100%" alt="The remote test desktop"><br><sub>The screen of the test computer, as the Pi shows it</sub></td>
</tr>
</table>

</details>

Everything here was recorded on an emulated Raspberry Pi 4 (QEMU), with our own test computer as the other one. The kitten is AI-made.

**This is a lab experiment.** We made it to learn how a Raspberry Pi works without an operating system, and we share it so that others can learn
from it, change it and pass it on. It stands on [Circle](https://github.com/rsta2/circle) by R. Stange: see [Credits](#credits).

**It has only run on an emulated Raspberry Pi 4 Model B and an emulated Raspberry Pi 3 Model A+ (QEMU).** Nobody has tried it on a real one
yet, neither on a Pi 4 nor on an A+, and nobody has reviewed the code independently. The Wi-Fi chip in the emulator is a model that we wrote
ourselves: that the real one works with this program is not shown. When commands on their way to the chip get lost, the program tries again, as
long as it takes; how often that happens on a real board is not known. [What was tested, with pictures and logs](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki/What-was-tested)

| | this one | [rpi-vnc-openwrt](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt) | [rpi-vnc-boot](https://github.com/Soul-Brews-Studio/rpi-vnc-boot) |
|---|---|---|---|
| Under the viewer | nothing: [Circle](https://github.com/rsta2/circle), a C++ library, is part of the program | OpenWrt, a small Linux. Viewer and desktop are the same as here | Raspberry Pi OS Lite, 64 bit. The desktop is the same as here, the viewer is another one |
| Remote picture in the emulator (Pi 4), without the time of the firmware | 2 to 6 seconds; Pi 3 A+, which has to join a Wi-Fi network first: 7 to 13 | 7 to 11 seconds; Pi 3 A+: 13 to 18 | 31 to 40 seconds |
| Image, compressed | 5.6 MB with xz, for both boards; there is no download, `just build` makes it | 13 MB, ready to download | 660 MB |
| Models | Pi 4 Model B, Pi 3 Model A+; one card for both | Pi 4 Model B, Pi 3 Models A+, B and B+; one card for all | Pi 3 and 4 emulated; the base image supports more |
| Network | Pi 4: cable. Pi 3 A+: Wi-Fi, WPA2 with a password at 2.4 GHz; not tried: networks with WPA2 and WPA3 together | cable or Wi-Fi | cable or Wi-Fi |
| Encryption (TLS), SSH | no | no | yes |

A real Pi runs its own firmware before our program starts. How long that takes was not measured.

## Try it without a Pi

You need Linux on a 64-bit x86 processor, with git, Python and a current docker that has buildx. [just](https://just.systems) is only for
the short commands: each recipe is one line around `./build`, `./run` or `./prove`.

```
just build     # everything from the sources; the first time it also compiles QEMU
just up        # an emulated Pi 4, a test computer, and a link to the Pi's screen
just server desktop      # the test computer shows windows to type and draw in
just cable out           # pull the network cable, and look at what the Pi says
just rm
just up pi3a             # an emulated Pi 3 A+, in a Wi-Fi network of its own
just wifi up=off         # switch that network off
just rm
```

If this computer is in a [Tailscale](https://tailscale.com) network with HTTPS certificates switched on, the link is an `https://` one, and
**everybody in that network who opens it controls the emulated Pi**. `./run new --only LOGIN` lets in one login only. With a real computer
behind the Pi there is no such link unless you ask for it.

## Write the card

1. `just build`, then write `.work/out/rpi-vnc-baremetal.img` to an SD card, for example with Raspberry Pi Imager (as a custom image; say no
   to its own settings).
2. The other computer needs a VNC server. On a Mac: System Settings, General, Sharing, Screen Sharing.
3. Open `vnc.txt` on the card and fill in what you need. For a Mac that is its user name and password. [card/vnc.txt](card/vnc.txt) explains
   each line.
   A Pi 3 A+ also needs `wifi`, `wifi_password` and `wifi_country`: Wi-Fi is its only network.
4. Card and network cable into the Pi 4, or only the card into the Pi 3 A+. The A+ has one USB socket: for a keyboard and a mouse it needs a
   USB hub. On the Pi 4 the monitor goes into the socket marked HDMI0 (next to the power socket). Then the power.

The monitor shows a message until the picture is there.
[When it stays black, or says why there is no picture](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki/When-it-does-not-work)

**Keys:** Ctrl+Alt+S shows and hides the panel; S is the key where a US keyboard has it. With two layouts, like `keyboard = us,th`,
Alt+Shift changes between them; where the right Alt key is AltGr, use the left one. Everything else goes to the other computer, unless
`view_only = yes`.

**The monitor:** HDMI, or DVI with a plain adapter. If it is higher than wide, the picture on it is turned; `rotate` in `vnc.txt` turns it
another way. The first official Touch Display (800x480, on the flat DSI cable) gets its picture from the Pi's firmware, so it should show it,
but this version does not read its touch, and nobody has tried it. The newer Touch Display 2 stays black: there is no driver for it here.

**The desktop:** Ctrl+Alt+D goes from the remote screen to the desktop of Cat Lab OS; the connection stays, and "Show it" goes back at once.
It has windows, a dock and a menu for the mouse, and the first icon tells about the cable (Pi 4) or the Wi-Fi (Pi 3 A+); Tab, arrows, Enter
and Esc work, too. Nothing that you do there reaches the other computer. With `desktop = yes` the desktop stays after the start until you
ask for the remote screen.

A click on a server in the list connects. That computer may ask for the `user` and `password` from `vnc.txt`, and gets them, so click only on
one that you trust with them. The Pi then stays with its address, also when another computer says that it has the same name. Right after the
change between desktop and remote screen, clicks and keys do nothing for half a second, or for a whole one when the connection broke: a
double-click on "Show it" does not click on the other computer, too.

## Not encrypted

What you see and type goes over the network in the clear. Use it in a network that you trust, or with one cable straight to the other
computer (`address = 169.254.10.10/16`).

- The login of a Mac account is encrypted, but nothing proves who asked for it: a false server gets the name and the password.
- An ordinary VNC password has 8 characters at most, and its protection is weak by today's standards.
- `server = find` takes a server that announces itself. An address in `vnc.txt` is safer.
- Whoever has the SD card can read `vnc.txt`, also the password of the Wi-Fi.
- WPA2 protects the way through the air, and only that. This version joins no Wi-Fi network without a password.

If you need encryption, use rpi-vnc-boot with a server that offers TLS.

## Read the code

| | |
|---|---|
| [src/pi/main.cpp](src/pi/main.cpp) | our first line of code on the Pi: memory, serial port, settings, then the viewer |
| [src/pi/view.cpp](src/pi/view.cpp) | **the viewer**: finds the server, logs in, shows the picture, and begins again whenever that ends |
| [src/pi/net.cpp](src/pi/net.cpp), [usb.cpp](src/pi/usb.cpp), [screen.cpp](src/pi/screen.cpp) | network, keyboard and mouse, monitor |
| [src/pi/wifi.cpp](src/pi/wifi.cpp) | Wi-Fi, only in the program for the Pi 3 A+ |
| [src/core/rfb.c](src/core/rfb.c), [zrle.c](src/core/zrle.c) | the VNC protocol and its compressed pictures |
| [src/core/auth.c](src/core/auth.c) | logins: VNC password, account of a Mac |
| [src/core/find.c](src/core/find.c) | asks the network which computers offer their screen (mDNS) |
| [src/core/keys.c](src/core/keys.c), [hid.c](src/core/hid.c), [mouse.c](src/core/mouse.c) | from what USB devices say to keys and pointer |
| [src/core/scale.c](src/core/scale.c), [waiting.c](src/core/waiting.c) | fits the picture to the monitor; the words while there is no picture |
| [src/core/shell.c](src/core/shell.c) | the desktop under a hand: where its windows and buttons are, and what a click does |
| [src/core/desk.c](src/core/desk.c), [paint.c](src/core/paint.c) | **Cat Lab OS**, the look: windows, dock, panel; smooth letters, glass, shadows and pictures, without any graphics library |
| [src/core/desktop.h](src/core/desktop.h) | all that another program needs to have the same desktop: this header and six files of `src/core`. rpi-vnc-boot does that |
| [patches/](patches/), [tools/qemu.patch](tools/qemu.patch) | what we corrected in Circle and in QEMU |
| [patches/pi3/](patches/pi3), [tools/qemu/](tools/qemu) | the same for the Pi 3 A+, and the emulated Wi-Fi chip with its access point |

`src/core` knows nothing about the Pi, so its tests and fuzzers run on any computer: `just test`. `just prove` tries the finished image on
new emulated Pis, 297 cases for the two boards in about 12 minutes (`just prove pi3a`: only the Pi 3 A+). `keymaps.c` and `shapes.c` are made by scripts in [tools/](tools/).

Longer texts are in the [wiki](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki):
[how a Pi 4 starts](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki/How-a-Pi-4-starts),
[why it is built this way](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki/Why-it-is-built-this-way),
[what we changed in Circle and QEMU](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal/wiki/What-we-changed-in-Circle-and-QEMU).

## Credits

- **[Circle](https://github.com/rsta2/circle) by R. Stange (rsta2)** and its contributors: the C++ environment for programs without an operating
  system on the Raspberry Pi. The start of the Pi, memory, interrupts, USB, Ethernet, Wi-Fi and TCP/IP in this project are Circle's work, and
  that of the projects it builds on: Linux, Plan 9 and wpa_supplicant. Without it this project would not exist. Thank you!
- We use Circle 51.1.1 with changes of our own, which are in [patches/](patches/). If something does not work here, please tell us first, not
  the author of Circle: it may be our mistake.
- **[QEMU](https://www.qemu.org)**: the emulated Raspberry Pi that all our tests run on.

Everything else that is in the image, with its licence: [LICENCES.md](LICENCES.md).

## Licence

GPL-3.0-or-later. The parts of the image and where their sources are: [LICENCES.md](LICENCES.md); the card has the licence texts.
Not a product of Raspberry Pi Ltd.
