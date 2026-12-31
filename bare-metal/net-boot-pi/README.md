# net-boot-pi

A boot loader for a Raspberry Pi 3 A+, without Linux. It gets an address over a USB network adapter or a USB Wi-Fi stick, downloads a system from a computer in the network, checks
it, and starts it from the memory. Each step stands on the monitor. It keeps the system in a partition of its own on the SD card: the next start needs no server and no network, until
somebody orders a factory reset. The files on the card, `boot.txt` and the loader itself, are only read: they stay the way home.

**State: version 1 works on a real Pi 3 A+; version 3, which keeps the system, in the emulator only** (29 December 2026). Version 1 was seen (28 December 2026), over a USB Wi-Fi stick and over a USB network adapter with a cable. What exactly has been seen on the board, and what
in the emulator only, stands under [What was tried](#what-was-tried).

**Known fault:** over Wi-Fi the first request to the server gets lost at some starts, 2 of 3 so far; why is not known. Version 1 then waits and tries again by itself, which costs 24 s.
The loader of this source asks again after 3.5 s, on a new connection. That needs a new card, and has been seen in the emulator only.

## Try it on a board

```
just build                                    .work/out/net-boot-pi.img, 66 MB (0.4 MB is the loader, 3 MB the firmware)
just key                                      once: a pair of keys, ~/.config/net-boot-pi/key.pem
just serve egg --word HELLO                   the computer's side, until Ctrl-C. It prints the lines for boot.txt
just mine "server = ..." "key = ..."          .work/out/net-boot-pi-mine.img, the same card with these lines in it
```

**Another system, the same card:** with `keep = no` in `boot.txt`, at each start the Pi gets what the server has then. Else it takes a factory reset. `./build pack button --name egg` puts the test of the button in the place of the egg while the server
runs; then start the Pi again.

The image is 66 MB and wants a card of 512 MB or more. Write the image onto a card, plug the adapter with its cable into the USB socket of the Pi and a monitor into HDMI, and switch it on. `boot.txt` can also be
changed on any computer: the card is FAT32. The Pi and the computer have to be in the same network, and a firewall on the computer has to let port 6480 in.

Adapters: Realtek RTL8156 (`0bda:8156`), others that speak CDC Ethernet, and those that Circle has drivers for. An unknown one is named on the monitor with
its USB number.

## It keeps the system (version 3, in the emulator only)

Like the loader of an ESP32 (issue #90):

| When | What it starts |
|---|---|
| the first start | the system from the server: checked, written to the card, read back |
| every other start | **the same one, from the card.** No server, no cable. It does not ask whether there is a newer one |
| after a factory reset | the card has forgotten it. The server's again, and that one is kept |
| three starts in a row that hung | the server's. If there is no server, after three rounds the kept one once more |
| another `system` or `key` in `boot.txt` | the server's: the kept one does not fit any more |

**A factory reset** is an order over the network (below), or the button of a ReSpeaker HAT (GPIO 17) held for 3 s from the start on, and then let go. A pin that is low for longer than 10 s does not count. **A system on trial is not kept:** a Linux with `claw.try=SECONDS` among its words
restarts by itself after that time, so the monitor says `on trial: not kept`. **While you work on a system,** `keep = no` in `boot.txt`
brings back what was before: at each start what the server has. The monitor says `FROM THE CARD` or `FROM THE SERVER`, the first digits of the kernel's SHA-256, and the version, if `pack` got a `--version`.
A loader older than this one refuses a plan with a version.

- **Where:** partition 2, type `da`, 268 MB from 64 MB on: a mark "forgotten up to number N", twice, and two slots for a system of up to 128 MB. A larger one starts, and is not kept. Nothing is
  ever written outside of it, and FatFs is still built without everything that writes. Without that partition the loader keeps nothing, and says so.
- **The power may go off at any moment.** A new system goes into the slot that is not in use, all of it is read back, and only then it gets the head that makes it count. So the old one or the new one starts,
  never half of one. What a real card does with the sectors *beside* the one it was writing is another matter, and not tried.
- **From the card it is checked as from the network:** the signature with the key in `boot.txt`, and the SHA-256 of each piece, at each start.
- **The count of starts that hung** lies in the memory. A power switch sets it to 0. Whether it outlives the restart by the watchdog on a real board is not known: [if it does not](#if-the-same-system-hangs-again-and-again).

**A card that has an older loader** gets this one and the partition, and keeps its `boot.txt`: `tools/upgrade-card.sh CARD .work/out/kernel8.img`. Writing the whole image anew works too, but then `boot.txt` is empty again.

### If the same system hangs again and again

**If the count works,** the loader says `BACK AGAIN. "NAME" was started and has ended or hung (1 times)`, waits 10 s, and after the third time asks the server by itself.

**If a board loses the count,** `BACK AGAIN` never comes. About every 17 s the monitor shows the loader, `FROM THE CARD`, then nothing or a picture that stands still, and so on without an end. Nothing
is damaged, but the loader does not ask the server by itself, and an order over the network reaches nobody: the system hangs, and the loader opens no network when it starts from the card. A person can do this:

1. Put a good system on the server first.
2. **With the HAT:** press its button at any moment and keep it down, until the monitor says `LET GO NOW`. Then let go, within 7 s. That is a factory reset. Without the HAT a wire from GPIO 17 (pin 11) to ground (pin 9) does
   the same; not tried on a board.
3. **Without either:** put the card into a computer and write `keep = no` into `boot.txt`. Then each start asks the server. For keeping again: a good system on the server, `keep = yes`, and a factory reset once.

To find out which board you have: `just serve hang`, a factory reset, and look whether `BACK AGAIN` comes after about 17 s.

**Could the count stand on the card?** Yes, and it is not built. The loader would write one more before each start from the card, and the system would have to set it to 0 when it has arrived: only the system
knows that. `claw-pi` can write there already. All others would look like failures after three good starts, so a plan would have to say that its system does it. The price is two writes at each start.
So: first look at the board, and build it only if the count gets lost there.

### From the server to the card, for good (for Nat, not done yet)

**First try the systems, then change the card.** With the loader of now each start gets what the server has. With this one a new system comes only after a factory reset, or with `keep = no`.

1. **Choose the system to keep,** one that has run on this board and that Nat calls good. Not one on trial: pack `claw-openwrt` again without `--try`, and sign it.
2. **Try the loader over the network,** as below. Nothing gets written. On the monitor: `v26.12.31`, `CABLE` white for about 3 s, then green, and never red.
3. **The card,** with Nat's word for this very card. While it lies in the Pi: [below](#a-newer-loader-onto-the-card-while-it-lies-in-the-pi-in-the-emulator-only), `look`, `try`, `go`. Or the Pi off, its card into black's reader, `tools/spare-card.sh look`, then `tools/upgrade-card.sh CARD .work/out/kernel8.img`: it stops before the first write if anything
   is not as it should be, reads back what it wrote, and never shows `boot.txt`. A spare card first is better: then the one of now stays the way home.
4. **The first start** needs the server and the cable: `keeps it, NN%`, then `FROM THE SERVER`. Then the cable out, the power off and on: `FROM THE CARD`.
5. **Another system later:** put it on the server, then `tools/remote.py HOST factory-reset`, or the button of the HAT held for 3 s from the start on.

| What could go wrong | What then |
|---|---|
| the emulator has written such a card, a board never has: a real card may be slower, or refuse | the loader says `NOT KEPT`, and starts the system all the same |
| the new loader does not start from the card | the card into the reader, `kernel8.old` gets its name back. That is why the old one stays on it |
| the kept system hangs, and the board loses the count of failed starts | [above](#if-the-same-system-hangs-again-and-again): the button, or `keep = no` |
| a factory reset, and the server is away | it waits for the server. The forgotten one does not come back |
| the power goes off while a new system is being written | after a factory reset there is no old one to fall back to: it fetches it anew |
| a voltage that is too low, as seen on 30 December 2026 | writing needs a steady supply more than anything else here. Mend that first |
| somebody takes the card | the kept system lies on it as the server sent it, with the settings that are built into it. A factory reset only marks it as forgotten |

### Try a new loader before it goes onto a card

`build pack file /work/out/kernel8.img --name NAME --watchdog on`, with the NAME that `boot.txt` asks for. The loader on the card starts the new one from the memory, and nothing gets written. The new one says
`BACK AGAIN` and waits 10 s; within that time the server needs the real system under this name again, or the new loader gets itself once more. The power switch brings the old one back.

**The way back to a loader from before 29 December 2026** (`kernel8.old`): take the line `keep = ...` out of `boot.txt` first. The old one takes it for a mistake and stops.

### A second card, as the way home

Before anything writes on the card in the Pi: a second one, with the loader of 28 December (`v26.12.28-alpha.1835`) and a `boot.txt` of its own, that has started this Pi once. It needs no Wi-Fi, only the cable.

**1. The image,** on black. It has no `keep` in its `boot.txt`, because that loader takes it for a mistake, and one partition, like the card in the Pi. It is not for git:

```
mkdir -p .work/in && cp THE-LOADER-OF-28-DECEMBER .work/in/old-loader.img      its SHA-256 has to be the one in tools/LOADER, or it stops
./build key                                                                    prints the line "key = ...". The pair of keys is there already: it makes no new one
./build old-card "server = ADDRESS" "system = NAME" "key = ..."                .work/out/net-boot-pi-old.img, and its SHA-256. ADDRESS and NAME as the server has them
```

**2. The card,** in black's reader. **Only with Nat's word for this very card.** The card of the Pi stays in the Pi, and nobody needs to touch the Pi:

```
tools/spare-card.sh look                                                       partitions, names, how much is used, its ID and SIZE. Changes nothing. Show it to Nat
tools/spare-card.sh write ID SIZE .work/out/net-boot-pi-old.img SHA-256        writes, and reads all of it back: "equal in every byte"
```

What keeps other cards and disks safe:
- It knows one place only, black's USB card reader, and there only a removable USB medium of 4 to 130 GB that is not mounted.
- **It never writes a card of net-boot-pi** (id `4e455442`, or the name NETBOOT on it), nor CATLAB (`57494649`), nor one of Raspberry Pi OS (`bootfs`). So the card out of the Pi cannot be hit, also if somebody puts it
  in by mistake. The spare card is one of them as soon as it is written: a second time is refused, too.
- It writes only if the card still has the ID and the SIZE that `look` has shown, and only an image with the SHA-256 that you name.
- `look` names no file and shows nothing out of one.
- What it cannot know: whether somebody still needs what is on a strange card. That is what `look` and Nat are for.

**3. The proof on the board:** the Pi off, the card of the Pi out and put away, marked, with its write protection if it has one. The spare card in, power on. The monitor has to show the loader, and the served system has to start.
The system on the server must be packed without `--version`: this loader refuses a plan that names one.
Only then it is a way home. Then the first card goes in again.

In the emulator, `prove upgrade-home`: such a card starts what the server has, over the cable, twice, and is the same afterwards. The card upgrade takes it as well. `test/spare-card.sh`, in `just build test`:
the writer with files that play the card; not with the reader itself.

### A newer loader onto the card while it lies in the Pi (in the emulator only)

`./build card-upgrade --name NAME` makes a system out of this loader that has the new one in it (`tools/LOADER` names its SHA-256; the file itself goes to `.work/in/new-loader.img`). The loader on the card
fetches it like any other system. It writes nothing without a signed order, and restarts after 15 minutes without one.

| `tools/card.py HOST ...` | What happens on the card |
|---|---|
| `look` (`--claw FILE`: that file comes onto the card as `claw.txt`) | nothing. It names every write, and a list for `try` and one for `go`: the SHA-256 of all of it |
| `try LIST` | `kernel8.new` and `tryboot.txt` in free room. The firmware starts that one time (`tryboot`), and a reset or the plug brings the old loader back. If the firmware does not confirm the word for it: STOP, and no restart |
| `go LIST` | the new loader becomes `kernel8.img`, the old one `kernel8.old`, the old MBR `mbr.old`, and the partition for the kept system comes. The last write, one sector, is the switch |

- **Which loader has started it?** `status` says `started-by the new loader` after a `try` that worked, and `the old loader` else. `go` counts only in a start by the new one from this card; in any other the program refuses it. The old loader leaves
  no note, so it cannot be mistaken for the new one. `try` without LIST: all of it is there already, only the start is left.
- **While it writes** the monitor says DO NOT PULL THE PLUG, and nothing restarts it: orders and the button do not count, the watchdog gets its food.
- **Afterwards** every sector of the first partition that was in use, and the MBR, has to be what it was, or what the list says. What is not gets written again, for as long as it takes. Before each write it asks for the number of the card (CID): another one in the slot gets
  nothing written on it.
- **A power cut** leaves a card that starts, but for one thing that no program can mend: a card that spoils the sector it is just writing, in the MBR or the one of the switch. `kernel8.old` and `mbr.old` are for a card reader then.
- `src/card.c` is that of `../../small-linux/claw-linux`, with two changes; `src/card-work.c` is what is new.

- **To look only:** `./build card-upgrade --look-only` makes the same system without `try` and `go`: it refuses both.

## Orders over the network

```
tools/remote.py HOST status              which system runs, from the card or the server, since when
tools/remote.py HOST reboot              the same one again
tools/remote.py HOST factory-reset       the card forgets it. The answer comes when that stands on the card
```

UDP, port 6481. The loader listens while it waits for something, and so does a system that has the door built in: [../claw-pi](../claw-pi) so far. For another one on Circle: `src/door.h`, `door.c`
and `door-task.h`; `../claw-pi/src/door-flow.cpp` is all that it needed.

- **An order is signed** with the key of the plans, for one address and for one number that the Pi has given out a moment before. The number counts once and for 30 s. So a packet that somebody has
  recorded does nothing. Whatever is wrong gets refused, with the reason, and changes nothing.
- Without `key = ...` in `boot.txt` the Pi answers questions and takes no order.
- Everybody in the network can ask for the status. The answers are not signed: somebody could answer in place of the Pi.
- Somebody who floods it with questions can push out the number of an order. Then the order is refused; send it again.

## What gets checked, and what that proves

- The plan of a system has the length and the SHA-256 of each piece. Something else than that does not start.
- **A checksum from the same server does not prove who sent it.** Whoever can answer in place of the server can send a system of his own with the right sums.
- So the plan can be signed (Ed25519). With `key = ...` in `boot.txt`, only a plan that this key has signed gets started. Without a key the monitor says so.
- A signature does not say how old a plan is: somebody in the network could send an older one of yours.
- The signature says nothing about the card. Whoever holds it can change `boot.txt`.
- Nothing is secret: the system goes through the network as it is.

## The line CABLE

An adapter needs about 3 s with the switch, and what is sent before is lost. Up to `v26.12.29-alpha.1040` the loader took its silence for a cable: green, then red `came out`, then all of it anew, at every start (seen on
the board, issue #200). Now it is white, `waits for the network (about 3 s)`, until the adapter says that the cable is in, and DHCP is asked only then. An adapter that says nothing counts as connected 5 s after it was
found, one that says no gets `NO CABLE` after 6 s.

## If something hangs

The watchdog of the chip runs from the start of a system on. If the system does not stop or feed it within 15 seconds, the board starts again, with the loader.
A bare-metal system says that it has arrived with two lines: [src/arrived.h](src/arrived.h). For one that cannot do that: `--watchdog off`, and then only the power switch helps.

### The loader itself stands still in its first second (issue #48)

At the serial port the log breaks off after any line, without `The loader itself has a fault`. About 15 s after the watchdog was fed last, or as soon as the computer goes on, `net-boot-pi v...` comes once more.
**In the emulator** it was the computer below the emulator, as far as anybody could see, and not the loader. `just stops` (31 December 2026, `v26.12.31-alpha.359`, on white while it was busy):

| Starts, 6 to 8 Pis at once | With a stop |
|---|---|
| Wi-Fi stick, the files of the Pis in memory | 1 of 520. In that same round 6 of the 7 other Pis stood still, too, for 12 to 14 s, and went on: the disk and the memory of white were short in that minute |
| cable, files in memory; stick, files on the disk | 0 of 80; 0 of 200 |
| the emulator stopped for 3, 10 or 14 s; for 16 or 20 s | 0 of 72; 37 of 48 |
| the emulator may read 5, 8, 12 or 20 KB/s from the disk | 6 of 6, 8 of 8, 2 of 8, 0 of 8 |
| the emulator gets 0.05 to 0.3 of a processor | 0 of 30 |
| to compare: an endless loop written into the loader | 35 of 35 |

- The log looks the same either way. What tells them apart is the emulator's thread `CPU 0/TCG`: held up by a slow disk it worked 0 to 130 ms in a second, stopped on purpose 0 ms, with a loader in an endless loop 960 to 1000 ms. `just stops` writes
  that down. It was added after the 1 of 520, so that one is judged by the other Pis alone; it stopped 4.5 s after its start, not in the first second.
- So nothing in the loader was changed. The watchdog cannot wait much longer: 16 s is all that the chip can do.
- On a board nobody has recorded the serial port of such starts yet.

## Over Wi-Fi

A stick with Ralink's RT3070 (USB `148f:3070`) takes the place of the adapter and its cable: 2.4 GHz, WPA2 with AES or no password. Fill in three lines of `boot.txt` on
the card, with any computer: `wifi_name` (exactly), `wifi_password`, `wifi_country` (two letters, `TH` is there). Then CABLE on the monitor becomes WI-FI.

- The password stands on the card and nowhere else: not on the monitor, not at the serial port. Whoever has the card can read it. Never commit it, and give no image away
  that has it.
- With a LAN adapter in the socket the cable is used, whatever stands in `boot.txt`.
- The Pi has to get into the same network as the computer with the system. A guest network often lets nobody see the others.
- The Wi-Fi chip on the board is not used, and other sticks are not known: the monitor shows their number.
- The system that gets started has to bring its own Wi-Fi: it gets nothing of this.

The driver is that of [../flow-os-pi](../flow-os-pi), taken at build time as it is.

## Linux, too

`just serve small-linux --word HELLO` gives the Pi OpenWrt with the egg of `board-os-template`, all of it in the memory: a kernel, a device tree and a root, 32 MB.
Nothing of it needs the card.

- The programs are those of the template's small-linux card. **The kernel is Raspberry Pi's**, because OpenWrt's is built without `CONFIG_BLK_DEV_INITRD` and
  cannot take a root from the memory. OpenWrt's kernel modules are therefore left out: whoever needs one has to take it from Raspberry Pi's kernel.
- The loader writes into the device tree what else the firmware would: the size of the memory, the words for the kernel, where the root is.
  What the firmware also puts there, such as the address of the Wi-Fi chip and the serial number of the board, is missing.
- Linux takes over the running watchdog and feeds it. If it hangs later, the board starts again.
- For the emulator it is packed with `--emulator`: other words for the serial port, and half of the power controller, which QEMU lacks, taken out of the tree. So
  **the tree and the words for a real board have been started nowhere yet**.
- The first time it makes the template's card, which takes some minutes. `SMALL_LINUX=FILE.img` takes a finished one.

## The system mqtt (version 2, not finished)

`just serve mqtt`, and `system = mqtt` in `boot.txt`: the same small Linux with Mosquitto and a bridge to the broker on the computer that `server` names. **In the emulator only, and
there only over a cable.** On a board it has not run yet, neither over a cable nor over the Wi-Fi stick.

| Topic | What |
|---|---|
| on the Pi, port 1883: `button` | `down 1`, `up 1`, ... from the button of the HAT |
| on the Pi: anything else | whatever your devices send there. It works without the other broker, too |
| on the computer: `pi/ID/...` | all of that, below the last six digits of the adapter's MAC address |
| on the computer: `pi/ID/online`, `pi/ID/address` | 1 or 0, and the address of the Pi; both stay (retained) |
| on the computer: `pi/ID/cmd/...` | goes to the Pi as `cmd/...`. `cmd/reboot` starts it again; in its first minute it does not listen to that |

- **Whoever is in the network can send and read everything,** and start the Pi again: no password on either side, and nothing is encrypted. Only for a network at home.
- The name and the password of the Wi-Fi come from `boot.txt`, which Linux only reads. Settings and messages live in the memory: after a start they are gone.
- The button held for 3 s starts the Pi again. Held on for 3 s more and then let go, it is a factory reset for the loader.
- **In the emulator** Linux does not see an adapter that was in the socket before it started; out and in again helps. Whether a board needs that, too, is not known. And the emulated
  Wi-Fi stick refuses Linux's driver, so the way over the stick can only be tried on a board.

## Speed

In the emulator 0.9 to 1.3 MB/s: its adapter can only do 12 Mbit/s, so Linux takes 25 s. On a board the socket is asked for 480 Mbit/s, unlike in Flow OS,
which slows it down for the sake of a microphone. With that setting the stick and an adapter work on a board; how fast a download
is there has not been measured yet, nor whether the socket really gets to 480: `espnow-pi`, loaded by this loader, read 12 Mbit/s on the real Pi
on 28 December 2026, cause not known yet. `usb = slow` in `boot.txt` goes back to 12.

**With the old loader (`.1835`) it is more than 12 Mbit/s on a board:** 2590456 bytes in 0.8 s, about 26 Mbit/s, through a USB hub (29 December 2026). The newer loaders have the same corrections of the
USB driver and read the same line of `boot.txt`. Their speed on a board has not been measured.

## A USB hub, and what else hangs on it

The adapter may be behind a hub. The loaders need no key and no mouse: their only button is that of the HAT (GPIO 17). They have Circle's drivers for both, but nothing asks them.

**A USB storage device is never taken for the card.** There is no driver for one in the loaders or in `card-upgrade` (`EXCLUDE_USB_STORAGE` in `build`; the word `int8-6-50`, by which Circle knows such a device, is not
in the finished files). What gets kept or upgraded goes to the driver of the SD slot, and `tools/card.py` only sends orders.

| | What shows it |
|---|---|
| **in the emulator**, `prove hub` | hub, adapter, keyboard or mouse, all at once or one after the other. And a storage device that is a twin of the card, with a `boot.txt` that names another system: the loader starts the system of the card in the slot, and both are the same afterwards, byte by byte |
| **in the emulator**, `prove upgrade-hub` | `look`, `try`, `go` and a kept system with that twin on the hub: it stays the same, byte by byte |
| **on a board**, only the old loader `.1835` | a high speed hub with an adapter (`0bda:8156`), a low speed mouse and a storage device (`1908:0226`): it loads and starts claw-pi. Nobody has compared the storage device before and after |
| **not shown** | any of it on a board with a newer loader or with `card-upgrade`. The emulator's hub, mouse and storage device are full speed ones, so it says nothing about a high speed hub that has to translate for a slow device |

## What was tried

**On a real Pi 3 A+,** 28 December 2026, seen by Nat and in the log of the server:

| What | Seen |
|---|---|
| the loader and its screen | yes |
| a USB Wi-Fi stick, Ralink RT3070 (`148f:3070`), WPA2 | three downloads, two of them only at the second try (the known fault) |
| a USB network adapter with a cable, very probably a Realtek RTL8156 | one download, at the first try |
| the egg with its word | HELLO |
| `button`, the button of a ReSpeaker 2-Mics HAT (GPIO 17) | it counts |

**Not on a board yet:** small-linux, mqtt, the restart with the button held for 3 s, and all the faults in the next table, but for the lost first request: that was seen, and what the
loader now does about it was not.

**Memory:** each part may take 2 GB and stops itself beyond that. Before 31 December 2026 the three parts `upgrade-cut` took about 5 GB each, and black went down.

`just prove` starts the finished card in emulated Raspberry Pis 3 A+, about seven minutes, and compares the monitor with what the egg should look like, pixel by
pixel. `just build test` tries and fuzzes what reads other people's bytes. All of this is **in the emulator**:

| What | What the loader does |
|---|---|
| adapter, cable, DHCP, plan, download, check | the chick with the word from the server; still there after 20 s; the card is the same afterwards, byte by byte |
| no adapter, no cable, no address, no server | says so, and goes on by itself when it comes |
| the Wi-Fi stick: WPA2, no password | the chick with the word from the server |
| no name in `boot.txt`, a wrong password, a network that is not there | says so; when the network comes, it goes on by itself |
| the access point or the stick away in the middle of a download | says so, and begins anew when it is back |
| `link-late`: an adapter that says "no cable" first, and 3 s later "cable" | white, green once, DHCP only then, nothing red |
| `link-wakes`: an adapter that is silent for a second, then says "no cable", then "cable" (`./build loader-late`) | the same. With the old rule in the driver (`./build loader-guess`): green, red `came out`, green, as on the real board |
| `link-silent`: an adapter that never says anything about its cable (played by a driver that does not hear it) | connected after 5 s, and the chick |
| cable or adapter out in the middle of a download | says so, and begins anew when it is in again |
| a cut download, one that falls asleep, a server that answers nonsense | says so, next try after 10 s |
| the first request gets lost, over Wi-Fi or a cable; the first two; that for the kernel | says so, and asks again after 3.5 s on a new connection. The old one is gone on both sides |
| nothing at all gets through for 5.5 s after the first request | the same, and the third connection brings the system, 6.6 s after the first request |
| every request gets lost | says so after the third, next try after 10 s. Three such rounds leave no connection behind and use up no memory |
| a server that takes 5 s for each answer | the third request waits for it, up to 8 s. The egg starts after 24 s |
| one wrong bit in the kernel; no signature, a wrong one, the plan of another system | refuses to start it |
| `quiet`: a system of 40 MB that does nothing, and broadcasts after its start | its memory stays what the server has sent, byte by byte |
| a kernel that hangs in its first instruction | back in the loader after 17 s, by itself. It tries again, and is back again |
| `serve button`: the button of a ReSpeaker 2-Mics HAT (GPIO 17) | the count on the monitor, down and up. Held for 3 s: the Pi starts again |
| mqtt, over a cable | an address, the bridge to a second broker, the button and `cmd/reboot` over it; nothing from outside of `pi/ID/cmd/` comes in |
| small-linux | the chick from OpenWrt, all four cores, still there 32 s after its start |

The parts that begin with `keep`, on a card of 512 MB; the others have one of 64 MB, where nothing is kept. **In the emulator:**

| What | What the loader does |
|---|---|
| the first start; then without server, adapter and cable; then a server with a newer system | keeps it; starts it from the card, and still does 20 s later; starts the kept one and asks nobody |
| the power off while 40 MB are written, at 1, 20, 45 and 58 %, and while they are read back, at 70 and 97 % | the old system starts from the card, each time |
| the same on this computer, with a card that is a piece of memory: off after each single sector, also after half of one | the old one starts, or the new one once all of it is there |
| one wrong bit in the kept system, or in its plan | it does not start; the server's does, and is kept |
| a system that hangs | twice more from the card, then the server's; without a server, after three rounds, the kept one again |
| the same, on a board that loses the count (played with the power switch) | the kept one each time, without `BACK AGAIN`; the button held from the middle of the hanging on, or `keep = no`, brings the server's |
| the button held for 1 s; for 3 s and let go; a pin that is always low | nothing; factory reset; nothing, after 10 s |
| an order that is not signed, signed with another key, changed on the way, for another address, with a number that is made up, pushed out, 31 s old, or used already before a restart | refused. Nothing starts anew, nothing is forgotten |
| claw-pi runs: `status`, `reboot` without a server, `factory-reset` with a newer system on the server | the answer; the same one from the card, and it answers again; the newer one, and that is kept |
| the power off the moment it has said `resetting` | forgotten all the same |
| a Linux of 32 MB from the card | the chick from OpenWrt, all four cores |
| `keep-big`: OpenWrt with all of claw-openwrt, 126,018,305 bytes; twice without server, adapter and cable; then a factory reset, with an egg on the server | kept, and 8.2 MB of the slot are left; its Linux runs each time, and nobody is asked; the egg from the server, and from then on from the card. To write and read back takes 90 s here, and 45 s until it starts from the card. How long on a board is not known |
| `keep-trial`: the same with `claw.try=60` among its words | `on trial: not kept`, nothing on the card; after its time the loader is back, takes what the server has by then, and keeps that |
| `tools/upgrade-card.sh` on a card like that of version 1 | the partition, the new loader, the old one as `kernel8.old`, the same `boot.txt`; stops if there is another partition |
| `twice`: the loader on the card (also `v26.12.28-alpha.1835`) gets the new loader over the network like any other system | the new one starts, waits 10 s, gets the next system; nothing is written, and after the power switch the old one is back |
| all of the MBR and the FAT partition, before and after | the same, byte by byte |
| `upgrade`: from the old loader `v26.12.28-alpha.1835` and its card on: `look`, `go`, then claw-pi | the new loader starts from the card; claw-pi is kept; `reboot` without a server brings the same; `factory-reset` fetches it anew and keeps it; `boot.txt` is the same |
| `upgrade-try`: `try`, with the flag of the firmware played by us, because the emulator has no firmware; then `go` | the new loader starts once, the old one after the power switch; then the new one for good |
| `upgrade-cut`: the power off after each of the 56 writes of `try` and `go` | all 58 cards start, 57 with the old loader, the last with the new one. `go` once more completes those that were asked: 17 of 17 |
| `upgrade-no`: another key, no signature, another list, the same packet twice, the button, the adapter out | refused, and nothing is written |
| the same upgrade on this computer (`build test`), with a card that spoils, loses or refuses each write 1 to 21 times, or spoils the MBR, the FAT, the root or `start.elf` beside it, and a power cut within a write | it always starts afterwards; if a sector never holds, the upgrade does not end and goes on trying |

**Not known, because no board has run it:** whether the driver writes well to a real card, how long that takes, whether the count of failed starts outlives a restart there, and orders over Wi-Fi.
A system that wants a new one from the server by starting anew, as `hatcher-os` does for its apps, needs `keep = no`.

## Versions

- **1**, 28 December 2026: the loader `v26.12.28-alpha.1419`, the egg, the button. The number stands at the top of the monitor.
- **2**, not finished: small Linux with an MQTT broker and a bridge to another one (issue #17). It works in the emulator over a cable; the board is missing.
- The loader `v26.12.28-alpha.1559`, 28 December 2026, in the emulator only: it asks again after 3.5 s when a request gets lost. A card with version 1 needs to be written anew for it.

- **3**, 29 December 2026, in the emulator only: the loader `v26.12.29-alpha.1040` keeps the system on the card (issue #90). A card with an older loader: `tools/upgrade-card.sh`.
- The loader `v26.12.31-alpha.359`, 31 December 2026, in the emulator only: `CABLE` waits for the word of the adapter (issue #200), and a system on trial is not kept.
- The loader `v26.12.31-alpha.1030`, 31 December 2026, in the emulator only: the driver of the Wi-Fi stick has the repairs of espnow-pi (issue #29). A stick that still runs is switched off first, so a restart by the button no longer waits for it in vain, and a disturbed request is asked up to ten times. The way onto the card over the network, from `v26.12.28-alpha.1835` to this one, went through in the emulator with the power off after every write.
- The loader `v26.12.28-alpha.1835`, 28 December 2026, in the emulator only: it stops the channels of the USB controller before it hands over. Needs a new card, too.

**A packet in the memory of the next system.** Up to `v26.12.28-alpha.1559` the loader left a question to the network adapter open when it handed over. The next packet of the network was
written where the loader had wanted it, in the middle of the new system: in the emulator into a speech model of Flow OS, and very probably that was the packet once seen in the picture of the egg, too. `just prove quiet` shows it: with
the old loader 3 of 3 starts, with this one 0 of 3. QEMU does not implement the reset of the USB controller that comes after it, so **the emulator cannot say whether a real board ever had
this**: there the reset may have ended the question already. Stopping the channels first is what Linux does.

## How it is made

- [src/main.cpp](src/main.cpp) the steps, [show.cpp](src/show.cpp) the monitor, [start.cpp](src/start.cpp) and [leave.S](src/leave.S) the way over,
  [wifi.cpp](src/wifi.cpp) the Wi-Fi stick, [plan.c](src/plan.c) reads `boot.txt`, plans and device trees.
- **Two classes of one name** in two files: the linker keeps one and says nothing, and one file runs the code of the other. On 29 December 2026 that was `Door`, here and in Flow OS. [tools/names.py](tools/names.py)
  finds it in the compiled files, also a function of ours that has a name of Circle. `build loader` stops on it; `just prove names` looks at what `flow-os-pi`, `claw-pi` and `hatcher-os` have built beside this folder and
  says what it left out. The remedy: such a class goes into a namespace without a name.
- One core only. Cores 1 to 3 stay where the firmware has parked them, so the next system finds them as after a start from the card.
- FatFs is built read-only. The only code that writes to the card is `keep_write()` in [door.c](src/door.c), which never leaves partition 2.
- [kept.c](src/kept.c) the two slots, [door.c](src/door.c) the mark, the orders and the note for the system that starts, [door-task.h](src/door-task.h) the door on Circle.
- The tool box is that of [../flow-os-pi](../flow-os-pi) and a few programs more. [patches/](patches) are corrections of Circle, most of them taken from there,
  and

## Any other program

`./build serve file /work/my-kernel8.img --name mine` for a kernel in `.work/` that belongs at 0x80000, as Circle makes them.
