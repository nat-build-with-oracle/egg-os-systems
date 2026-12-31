# Cat Lab OS with a Wi-Fi stick or a network cable

For the **Raspberry Pi 3 Model A+**. A USB Wi-Fi stick (Ralink RT3070, USB `148f:3070`) joins your network, the monitor shows the address that it got, in
letters that can be read from two metres, and then the desktop of Cat Lab OS comes up. Without a stick the Pi uses its own Wi-Fi, and all else is the same.

**With a USB network adapter and a cable** it uses the cable and needs no Wi-Fi settings. It can show the screen of a Mac, also one with several monitors.

There is no operating system on the card: it is [Cat Lab OS](../rpi-vnc-baremetal) on Circle, with the driver of the stick from [Flow OS](../flow-os-pi).

There is no finished image to download: build it yourself.

| | |
|---|---|
| ![It looks for the network](screens/stick-1-looks-for-the-network.png) | ![The address](screens/stick-2-address.png) |
| ![The desktop](screens/stick-3-desktop.png) | ![Without a stick](screens/no-stick-1-address.png) |

## What has been seen where

**On Nat's Pi 3 A+, 28 Dec 2026,** as Nat reported it and two photos show it: a USB network adapter with a cable, plugged in while the Pi ran, got an address; the
Pi found the Macs in the network, logged in at one with macOS's account login, and showed all its monitors as one picture of 12176x3840. It had started with
Wi-Fi before that; whether with the stick or the chip of the board, nobody wrote down. The driver of the stick has run on the same board in
[net-boot-pi](../net-boot-pi): WPA2, an address and a program loaded. It asks for 480 Mbit/s there;
what the socket really did, nobody read (`espnow-pi` read 12 Mbit/s on that board the same evening, cause not known yet). "Yes" in the first column means in the emulator.

| | in the emulator (QEMU) | on the real board |
|---|---|---|
| the stick at the port of the Pi: WPA2, address by DHCP, address on the monitor, desktop | yes, 28 Dec 2026 | not yet |
| the same with the stick in a hub, beside keyboard and tablet | yes, 28 Dec 2026 | not yet |
| no stick: the Wi-Fi of the Pi, address, desktop | yes, 28 Dec 2026 | not yet |
| the stick at 12 instead of 480 Mbit/s (`usbspeed=full`, see below) | yes, 28 Dec 2026 | not yet |
| what goes wrong: wrong password, no such network, no DHCP, stick pulled out and put in again, stick that does not start | yes, 28 Dec 2026 | not yet |
| loaded by net-boot-pi over the stick, without a card of its own | yes, 28 Dec 2026 | not yet |
| a network that demands protected management frames (802.11w) | no | not yet |
| a USB network adapter with a cable, there at the start | yes, 28 Dec 2026 | not written down: the report is of one that came later |
| the adapter comes later | yes, without Wi-Fi settings | yes, after a start with Wi-Fi |
| an adapter without a cable: the Wi-Fi takes over | yes, 28 Dec 2026 | not yet |
| cable or adapter out, and in again | yes, 28 Dec 2026 | not yet |
| the account of a Mac whose key has 4096 bits | yes, a test server with OpenSSL | yes, 28 Dec 2026 |
| a remote screen of 12176x3840 | yes, 11 s after the start, 236 MB in use | yes, 28 Dec 2026 |
| `display`: one monitor of several, Ctrl+Alt+N to the next | yes, pixel by pixel | not yet |

`./prove` tries all of it again and keeps a picture of each change on the monitor.

What an emulator does not show, and what we did about it:

- **How much of a write has been sent.** For a write, the byte counter of the Pi's USB controller cannot be trusted: Linux's driver for it says so and counts
  packets, and Circle's own drivers never ask. The driver of the stick compared that number. Whether a real board gives a wrong one has not been measured;
  `patches/usb.patch` counts by packets now. Tried with a Circle that gives the wrong number: with the patch the stick joins, without it the driver gives up at
  its first write ("There is a Wi-Fi stick, but it does not start: no answer to request 6 at 0580").
- **Processor fault 835769 of the Cortex-A53,** the processor of the Pi 3: some pairs of instructions can give a wrong result. The kernel is made with the
  compiler's way around it, and `./build` ends with an error if `flow-os-pi/tools/a53.py` still finds one such place.

## Unfinished

Issue #6 stays open. What we know to be missing, found by reading our driver beside those of
OpenBSD and Linux; none of it is mended, and the emulator shows none of it:

- **One ping of 512 bytes over the cable got lost** in one run in the emulator, 1 of 10. 2,400 more in sizes around it all came back; the reason is not known.
- **A stick that still runs from before may not start,** for example after net-boot-pi has used it: we do not stop its chip first. The monitor would say
  `waited in vain for 0208`. Pull the stick or the power for some seconds.
- **One disturbed USB request ends the start,** and there is no second try before the next power-on. The Pi's own Wi-Fi takes over.
- **At 12 Mbit/s** (`usbspeed=full`) a write that the stick refuses for a moment counts as sent.
- **A write that never ends is not noticed:** nothing goes out any more, and the address on the monitor stays green.

The whole list, with proposals: [docs/beside-the-originals.md](docs/beside-the-originals.md).

## Use it

1. `just cat-lab-wifi-stick build` makes `.work/out/cat-lab-wifi-stick.img` and says its SHA-256. It needs git and docker.
2. Write the image to an SD card (only with Nat's word for that card: `just card`, `just cat-lab-wifi-stick flash ID`).
3. Open `vnc.txt` on the card and fill in three lines: `wifi` (the name, exactly), `wifi_password`, `wifi_country` (two letters, like `TH`). 2.4 GHz, WPA2.
   Whoever has the card can read them. In this repository they stay empty.
4. Plug in the stick first, then the power. A stick that comes later is only used after the next start.

**With a cable** step 3 is not needed. The adapter has to be one that speaks CDC Ethernet; Realtek's RTL8152, RTL8153 and RTL8156 do. What the Pi takes:
an adapter with a cable first; then the stick; then its own Wi-Fi. It looks at the start. If the cable comes when the Wi-Fi runs already, the monitor asks for
a new start.

**The screen of a Mac:** `server` is its address, `user` and `password` are those of its account. `find` would give them to whoever announces a server.
A Mac sends all its monitors as one picture. `display` shows one of them alone: `WIDTHxHEIGHT+LEFT+TOP` in pixels, several with commas, and Ctrl+Alt+N on the
keyboard of the Pi goes to the next. On the Mac with four monitors they stood side by side from the left, each in its own pixels; its height above the others
counted in points. That was worked out from the numbers of macOS and fits the photo, and has not been tried yet.

If the stick does not start, or falls out again and again: `cmdline.txt` on the card gets the one line `socmaxtemp=78 usbspeed=full`. Then the USB port runs at
12 instead of 480 Mbit/s, which is slower but asks less of the stick, the socket and the power. Try it last: see "Unfinished".

**Without a card of its own:** if the card of [net-boot-pi](../net-boot-pi) is in the Pi, its computer can send this system over the stick:
`./build serve file /work/KERNEL --name cat-lab` there, with `kernel8-rpi3.img` from `.work/out` here. It then takes the network from `boot.txt`. The Pi's own
Wi-Fi does not work that way, because its files are not on that card.

`desktop = yes` is set, so the desktop stays when a computer shares its screen: "Show it" brings that screen. With `desktop = no` it comes by itself.

## What the monitor says

First a page with the cat. The small line above says which Wi-Fi is used and the name of the network, the large one what goes on. When something is wrong it
is red, and a sentence below says what to do. After the address has stood there for 6 seconds, or a fault for 12, the desktop comes, and after a minute in any
case; the large line goes on there, at the top on the left. A key or a mouse button brings the desktop at once.

| The large line | What to do | Seen in the emulator |
|---|---|---|
| Looking for a USB stick · Starting the Wi-Fi · Looking for the network · Checking the password · Asking for an address | wait | yes |
| an address, green | this Pi can be reached there | yes |
| Network not found | Is it on, near, and 2.4 GHz? The name in `vnc.txt` has to be exact. The Pi joins by itself when the network comes. The sentence says how many others are heard; none at all: the place or the stick | yes |
| The network does not let us in | it is heard, but it did not come as far as the password. The sentence says how loud (-50 dBm is near, -85 far) and what the network did: gave no answer, confirmed our words or not, or said no and why. Nearer; or does the router let only certain devices in? | yes, in a test build: a login that never leaves the stick, and a network that says no |
| Wrong password? | correct `wifi_password` in `vnc.txt`. If it is right: does the router let only certain devices in? | yes |
| This network uses TKIP | the stick can do WPA2 with AES only. Set that in the router, in place of "mixed" | yes, the other way round: a test build that knows only TKIP, in a network with AES |
| This network requires 802.11w | set "protected management frames" in the router to "optional" | no, only drawn by a test |
| No address from the network | the router does not answer; the Pi goes on asking | yes |
| No network cable | plug it into the adapter and into the router; it goes on by itself | yes |
| The network adapter is out | plug it in again. Or start again without it, for the Wi-Fi | yes |
| The Wi-Fi stick is out | plug it in again, and it joins again. Or start without it | yes |
| The Wi-Fi stick does not answer | pull it out and plug it in again; the reason stands in brackets. Or start without it | yes, in a test build whose second start fails |
| No Wi-Fi in vnc.txt · Mistake in vnc.txt | fill in the three lines; the sentence names the line with the mistake | yes |
| The SD card cannot be read | power off, the card out and in again; or another card | yes, in a test build |
| vnc.txt is missing · This network has no WPA2 · The Wi-Fi chip does not answer · Wi-Fi files are missing | the sentence below says it | no, only drawn by a test |

Which Wi-Fi is used, and why not the stick, stands beside the address:

| The sentence | What it means |
|---|---|
| There is a Wi-Fi stick, but it does not start: ... | the Pi's own Wi-Fi has taken over. After the colon stands the reason, in the words of the driver |
| To use the network cable, start this Pi again | the cable came when the Wi-Fi was in use already |
| To use the Wi-Fi stick, start this Pi again | it was plugged in when the Pi was in the network already |
| USB device 148f:5370 is not known here. The stick has to be 148f:3070 | perhaps a Wi-Fi stick, but of another kind |
| Something is at the USB port, but it does not answer | three tries were in vain. Without power for some seconds, it begins anew |

## How it is made

`./build` takes the two neighbours as they are and changes nothing in their folders. Only what joins them is here:

- `patches/usb.patch`: Circle. A place for drivers of our own, how much of a write has been sent, and what happens to open USB requests when the stick is
  pulled out; and what is at the port, for the monitor.
- `patches/network.patch`: Circle. The address goes 3 seconds after the network. `wpa_supplicant` says why a network does not fit, and a network that never
  let us in is no wrong password.
- `patches/wire.patch`: Circle. The USB network adapter, from net-boot-pi: cable in and out, adapter in and out, and the empty packet that ends a full frame.
- `patches/cable.patch`: Cat Lab OS. The cable goes before the Wi-Fi. A Mac's login with 4096 bits, whose secret has 512: more would keep the Pi busy for so long
  that its watchdog might start it again. Remote screens up to 12288x4096, and `display`.
- `patches/join.patch` and `src/`: Cat Lab OS. The stick goes first and the chip on the board second; the large page and the large line on the desktop.
- `patches/card.patch`: only a 3 A+, `desktop = yes`, the licences of the stick. `patches/run.patch`, `tools/`: the emulator with the stick.

From Flow OS: `src/pi/ralink*` and `patches/50-stick.patch`. Licences: [LICENCES.md](LICENCES.md), and all of them on the card.

The same sources make the same image, bit by bit. `./build` says its SHA-256; the commit stands in `LICENCES.txt` on the card, too.

`./run up`, `./run shot`, `./run stick out` and more: `./run help`. Every container that is started from here has at most 3 GB, without swap. The tool boxes for
the emulator come ready from the neighbours; whether 3 GB are enough to make them anew has not been tried.

Builds and proofs can go to the machine white: `just cat-lab-wifi-stick build`, `just cat-lab-wifi-stick prove`. See "Build on white" in
[systems/README.md](../../README.md).
