# rpi-vnc-openwrt

A Raspberry Pi that shows the screen of another computer, and nothing else. It is Cat Lab OS on [OpenWrt](https://openwrt.org), the small Linux
that usually runs in routers: a kitten while it starts, a desktop with a dock, and then the other computer's screen, with your mouse and keyboard.
The whole system is a 13 MB download.

**[Try it in your browser](https://soul-brews-studio.github.io/rpi-vnc-openwrt/)**: a whole emulated Raspberry Pi 4 in a web page, running this same card. It
loads about 25 MB, and nothing is installed.

<p align="center"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/power-on.gif" width="100%" alt="Power on: the kitten in ink with a moving bar, the desktop, and then the screen of the other computer"></p>
<p align="center"><sub><b>Power on, and it finds the other computer.</b> Real speed, on an emulated Raspberry Pi 4; two black seconds at the start are left out</sub></p>

<table>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/desktop-windows.gif" width="100%" alt="Windows, dock and menu, moved with the mouse"><br><sub><b>The desktop.</b> Windows, dock and menu, without X, Wayland or any graphics library</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/work.gif" width="100%" alt="Typing and drawing a cat on the remote computer"><br><sub><b>Work on the other computer</b> with mouse and keyboard (2x speed)</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/cable-out-in.gif" width="100%" alt="The network cable is pulled out and put back"><br><sub><b>Pull the cable</b> and it says so; put it back and it goes on by itself (2x speed)</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/panel-on-off.gif" width="100%" alt="A panel with processor, memory and network"><br><sub><b>Ctrl+Alt+S:</b> processor, memory and network of the Pi</sub></td>
</tr>
</table>

<details>
<summary><b>More pictures</b></summary>

<table>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/desktop.png" width="100%" alt="The desktop"><br><sub>Connected</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/start.gif" width="100%" alt="From power on straight to the remote screen"><br><sub>Without the desktop: from power-on straight to the remote screen</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/page-server.png" width="100%" alt="Windows of the desktop"><br><sub>Cable, address and server</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/menu.png" width="100%" alt="The open menu"><br><sub>The menu</sub></td>
</tr>
<tr>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/cable-out.png" width="100%" alt="The kitten holds a loose cable"><br><sub>No network cable</sub></td>
<td width="50%"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/wifi-refused.png" width="100%" alt="The Wi-Fi network refuses this Pi"><br><sub>A wrong Wi-Fi password: it says which line of vnc.txt to correct</sub></td>
</tr>
<tr>
<td colspan="2"><a href="https://soul-brews-studio.github.io/rpi-vnc-openwrt/"><img src="https://raw.githubusercontent.com/Soul-Brews-Studio/rpi-vnc-openwrt/pictures/browser.png" width="100%" alt="The web page with the emulated Pi, and what comes out of its serial port"></a><br><sub>The same card in a web page, with the Pi's serial port below it</sub></td>
</tr>
</table>

</details>

Everything here was recorded on an emulated Raspberry Pi 4 (QEMU), with our own test computer as the other one; the Wi-Fi password on an emulated 3 A+. The kitten is AI-made.

**This is a lab experiment, and it has only run on emulated boards (QEMU), never on a real Raspberry Pi.** If you try it on one, please open an
issue and say how it went. [What was tested](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/blob/pictures/tested.md)

## Which Pi, which screen

One card for the **Raspberry Pi 4 Model B** and the **Raspberry Pi 3 Model A+, B and B+**. The tests ran on an emulated Pi 4 and 3 A+. A 3 B has only
started there, because the emulator does not have its network port, and a 3 B+ it does not have at all.

| Screen | What to do |
|---|---|
| **HDMI** monitor or television, **DVI** monitor with an adapter | Nothing. On a Pi 4 it goes into the socket marked HDMI0, next to the power |
| The first official **Touch Display** (7 inch, 800x480), on the flat cable at the **DSI** socket | Nothing: the firmware finds it, and its touch |
| The official **Touch Display 2** (5 or 7 inch, 720x1280), at the same socket | In `config.txt` on the card, take away the two `#` where it speaks of it. The picture is turned by itself, so that the display lies on its side |
| A monitor that stands on its side or upside down | `rotate = 90`, `180` or `270` in `vnc.txt` |

A finger on a touch screen is the mouse. On the two official displays all of this is untried, because QEMU has no DSI socket. What we could test: their
drivers load, a picture for 720x1280 is right in every pixel, and a finger hits the right place on a turned picture.

## Three ways to the same screen

| | **rpi-vnc-openwrt** | [rpi-vnc-baremetal](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal) | [rpi-vnc-boot](https://github.com/Soul-Brews-Studio/rpi-vnc-boot) |
|---|---|---|---|
| Under the viewer | OpenWrt 25.12, Linux 6.12 | nothing, no operating system | Raspberry Pi OS Lite |
| Remote picture in the emulator (Pi 4), without the time of the firmware | 7 to 11 seconds | 2 to 6 seconds | 31 to 40 seconds |
| Image, compressed | 13 MB | 5.6 MB, only to build yourself | 660 MB |
| Desktop with dock and windows | yes, the same program | yes | yes, the same one, with another viewer |
| Network | cable or Wi-Fi | Pi 4: cable. Pi 3 A+: Wi-Fi | cable or Wi-Fi |
| Official touch displays at DSI (all untried) | both, with touch | the first one, without touch | both should work |
| Encryption (TLS), SSH | no | no | yes |

## Write the card

1. Get `rpi-vnc-openwrt-….img.xz` from the [releases](https://github.com/Soul-Brews-Studio/rpi-vnc-openwrt/releases) and write it to an SD card,
   for example with Raspberry Pi Imager (as a custom image; say no to its own settings).
2. The other computer needs a VNC server. On a Mac: System Settings, General, Sharing, Screen Sharing.
3. Open `vnc.txt` on the card and fill in what you need. For a Mac that is its user name and password. For Wi-Fi: `wifi`, `wifi_password` and
   `wifi_country`. [card/vnc.txt](card/vnc.txt) explains each line.
4. Card into the Pi, screen, keyboard and mouse, network cable if you have one, then the power.

**Keys:** Ctrl+Alt+D goes from the remote screen to the desktop, and the connection stays; "Show it" goes back. Ctrl+Alt+S shows and hides the
panel. Everything else goes to the other computer, unless `view_only = yes`. With `desktop = yes` the desktop stays after the start until you ask for
the remote screen.

**The list of servers on the desktop:** a click connects. That computer may ask for the `user` and `password` from `vnc.txt`, and gets them, so
click only on one that you trust with them. The Pi then stays with its address, also when another computer says that it has the same name. Right
after the change between desktop and remote screen, clicks and keys do nothing for half a second, or for a whole one when the connection broke: a
double-click on "Show it" does not click on the other computer, too.

## Try it without a Pi

You need Linux on a 64-bit x86 processor, with git, curl, Python and a docker that has buildx. [just](https://just.systems) is only for the short
commands: each recipe but `pack` is one line around `./build`, `./run` or `./prove`.

```
just build     # OpenWrt's packages, our program, the card; the first time it also compiles QEMU
just up        # an emulated Pi 4, a test computer, and a link to the Pi's screen
just server desktop      # the test computer shows windows to type and draw in
just cable out           # pull the network cable, and look at what the Pi says
just rm
```

If this computer is in a [Tailscale](https://tailscale.com) network with HTTPS certificates switched on, the link is an `https://` one, and
**everybody in that network who opens it controls the emulated Pi**. `just up --only LOGIN` lets in one login only.

**In a web browser:** `web/build` makes [the page](https://soul-brews-studio.github.io/rpi-vnc-openwrt/) with the emulated Raspberry Pi 4 (QEMU as
WebAssembly); it also needs `awk` and `patch`. The page is a folder of files for any web server with https; without https a browser shows it only on the computer it lies on
(`web/build serve`). So far only Chrome on a desktop computer was tried. [web/](web/)

## Not encrypted

What you see and type goes over the network in the clear. Use it in a network that you trust, or with one cable straight to the other
computer (`address = 169.254.10.10/16`).

- The login of a Mac account is encrypted, but nothing proves who asked for it: a false server gets the name and the password.
- An ordinary VNC password has 8 characters at most, and its protection is weak by today's standards.
- `server = find` takes a server that announces itself. An address in `vnc.txt` is safer.
- Whoever has the SD card can read `vnc.txt`, also the password of the Wi-Fi.

If you need encryption, use rpi-vnc-boot with a server that offers TLS.

**The Pi itself listens to nobody.** This is OpenWrt without the router: no SSH, no web page, no DHCP server, no routing, IPv4 only. The system on the card
is packed and can only be read, so you may simply pull the plug. For repairs there is a shell without a password on the serial port (GPIO 14 and
15): whoever can open the case can use it.

## Read the code

| | |
|---|---|
| [src/linux/](src/linux) | **the Linux side of the viewer**, about 1,200 lines: [screen](src/linux/screen.cpp) (frame buffer), [keyboard and mouse](src/linux/input.cpp), [network](src/linux/net.cpp), [Wi-Fi](src/linux/wifi.cpp), [tasks](src/linux/tasks.cpp) |
| [src/linux/config.cpp](src/linux/config.cpp) | says `vnc.txt` in the words of OpenWrt |
| [image/packages](image/packages), [image/without](image/without) | which parts of OpenWrt are on the card, and which are not |
| [image/drivers](image/drivers) | the drivers of the official touch displays that OpenWrt does not have |
| [image/root/](image/root) | our own files in the system: the start, from the first picture to the viewer |
| [tools/make-image.sh](tools/make-image.sh) | makes the card out of all this. The same commit of this project, in a git clone (the card names it), and the same packages make the same card, byte by byte |
| [tools/a53.py](tools/a53.py) | OpenWrt's kernel for the Pi 4 runs on the Pi 3, too: this steps around a fault of the older processor |
| [run](run), [prove](prove) | the emulated Pi, and the tests that use it |
| [web/](web) | the page |

The viewer and the desktop are those of [rpi-vnc-baremetal](https://github.com/Soul-Brews-Studio/rpi-vnc-baremetal), taken from there without a change:
the VNC protocol, the logins, the search for servers, windows, dock and letters. There it runs without any operating system. Here `src/linux/` answers the
same questions with the means of Linux.

## Credits

- **[OpenWrt](https://openwrt.org)** and its contributors: the system under it, its packages, and an image builder that makes this so easy. If something does
  not work here, please tell us first, not them: it is probably our mistake.
- **[Linux](https://kernel.org)**, **[BusyBox](https://busybox.net)**, **[musl](https://musl.libc.org)** and **[wpa_supplicant](https://w1.fi)**.
- **[Raspberry Pi](https://github.com/raspberrypi/linux)**: the drivers of their touch displays.
- **[QEMU](https://www.qemu.org)**: the emulated Raspberry Pi that all our tests run on.

## Licence

GPL-3.0-or-later. What else is on the card, with its licence and where its sources are: [LICENCES.md](LICENCES.md).
Not a product of Raspberry Pi Ltd or of the OpenWrt project.
