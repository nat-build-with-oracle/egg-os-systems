# rpi-flow-baremetal

A Raspberry Pi that is the Flow orb, and nothing else. You speak into a USB microphone, and the orb moves with your voice. There is no
Linux on it, and no other operating system: one program of 1.5 MB drives the monitor, USB, the microphone, Ethernet, Wi-Fi and the SD card
itself, and writes down in Thai what you say.

One card starts two boards: a **Raspberry Pi 4 Model B** and a **Raspberry Pi 3 Model A+** (2018, 512 MB). The small one has Wi-Fi and one USB socket: the
microphone fits into it, or a hub with more than that, for example a USB network adapter for a cable. It is slower, so it draws a coarser picture.

**A real 3 A+ with the HAT has started and shown the orb** (28 December 2026). How fast it is there nobody has measured yet, and the Pi 4 has only run in an
emulator (QEMU).

| | |
|---|---|
| Display | the golden porthole of `flowengine` and the voice box of the Flow app, drawn by three processor cores, without the GPU. Each picture stays for the same number of the monitor's turns, so there are a steady 60, 30, 20 or 15 of them a second and nothing in between. While text is written there may be fewer, so that it gets more of the processor |
| Microphone | Samson Go Mic; it can be pulled out and plugged in again at any time. Others with 16 bits and one or two channels work, too, at 16,000, 22,050, 24,000, 32,000, 44,100 or 48,000 Hz |
| Microphone HAT | [ReSpeaker 2-Mics Pi HAT](https://wiki.seeedstudio.com/respeaker_2_mics_pi_hat_faq/), both versions, found by itself: two microphones, the button changes the look, the three lights glow with a loud voice. A USB microphone comes first |
| Speech to text | Thai. The Pi writes down what you say, with a model on its card and without any other computer. A computer in your network with a GPU or a Neural Engine can do the same, and then both texts stand under each other on the orb |
| Ethernet | on the Pi 4 its own port, on the 3 A+ a USB network adapter (CDC Ethernet, for example with a Realtek RTL8156), which may come and go at any time, and so may its cable: address by DHCP, a page that shows how the system is |
| Wi-Fi | the chip of both boards, WPA2, also a network that hides its name; the same page. Also at the same time as Ethernet. A USB stick with Ralink's RT3070 (`148f:3070`) takes over from that chip if it is plugged in when the Pi starts: 2.4 GHz, WPA2 or open, without 802.11n. It may come and go after that, but the other chip only comes back with a new start |
| USB | keyboard, mouse, tablet, hubs. Touch screens too, but those were only tried with what real ones send, in [test/hid.c](test/hid.c) |
| Shell | on the serial port, on the screen with F1, and from another computer with ssh, if `flow.txt` has a key for it |

**Is the room too loud, or a microphone covered?** Some seconds after the start the log says how loud the quietest second was, each microphone alone, in dB below the loudest there is and before `gain`, with its strongest tone. `state` has it as `noise`, new every 10 s. A voice has to stand out from that by about 12 dB (measured with one sentence and the small model for the card).

## Try it without a Pi

You need Linux with docker, git and Python. [just](https://just.systems) is only for the short commands: each recipe is one line around
`./build`, `./run` or `./prove`.

```
just build      # everything from the sources; the first time it also compiles QEMU, which takes a while
just up         # an emulated Pi with microphone, network cable and Wi-Fi, and a link to its screen
just tone 440   # its microphone hears a tone
just sh help    # its own shell
just ssh        # the same from another computer in its network; "exit" ends it
just rm
```

`./run up --hat 2` puts the ReSpeaker HAT on its pins (1 is the older version), and after `./run unplug mic` the Pi listens to that one.
`./run up --board 3a+` is a Raspberry Pi 3 A+. `./run plug lan` puts a USB network adapter into its hub, `./run plug stick` a Wi-Fi stick, and `./run up --board 3a+ --usb 0bda:8156` gives it
a real USB device of your computer.

The page behind the link shows the Pi's screen, takes your keyboard and mouse, and has a button **that gives the Pi your own microphone**:
speak, and the orb moves. The link is an `https://` one in your [Tailscale](https://tailscale.com) network, and everybody in that network who
opens it controls the emulated Pi.

## Write the card

1. `just build`, then write `.work/out/rpi-flow-baremetal.img` to an SD card, for example with Raspberry Pi Imager (as a custom image; say no to
   its own settings).
2. For Wi-Fi open `flow.txt` on the card and write its name, password and country (two letters; without it the Pi joins no network with a password).
   [card/flow.txt](card/flow.txt) explains each line. A cable works without any setting; a Raspberry Pi 3 A+ needs a USB network adapter for it.
3. Card, monitor (on a Pi 4 the socket next to the power socket) and microphone into the Pi, then the power. Switching it off does no harm: pull the
   plug. It draws all the time, so give it a heat sink or a small fan.

**Few have done this before you.** [FIRST-BOOT.md](FIRST-BOOT.md) says what to look at, in which order, and what each sign means.

## Speech to text

Two ways, and you can have both at once to compare them. What was said stands on the screen for 20 seconds, with the name of who has written it down and
how long after your last word it was there. The letters in which one differs from the others are golden.

- **The Pi itself.** It needs a model, `ears.bin`, on its card. The models are not part of this folder: [tools/ears/](tools/ears) makes one from what
  iApp, NECTEC or SCB 10X have published, and says how good and how fast each one is. Take `openthai` for the emulator. For a real Pi 4 take
  `pathumma`: it makes a fifth fewer mistakes and needs three times as long, but by our count that is still less than a second for five seconds of sound.
  The processor of a 3 A+ is slower: begin with `openthai` there.
  A second file for `openthai`, `words.bin`, tells which words follow each other: with it the text comes a sixth to a third sooner. If `.work/ears.bin`
  and `.work/words.bin` are there, `./build card` puts them onto the card.
- **A computer in your network.** Start [tools/speech/](tools/speech) there, and write the line that it prints into `flow.txt`:
  `send_to = gpu http://192.168.7.20:6414`. Up to three of them.

The Pi begins to write in the pause, 0.3 s after your last word, and does not wait until it is sure that you have finished (0.6 s). If you go on speaking it throws
that away, and nobody sees it. Computers in the network get finished phrases only.

`said` in the shell shows the last sentences, `hear FILE.wav` takes one from the card instead of the microphone, `speech off` stops it.

## From another computer: ssh

The shell and the log of the Pi, from any computer in your network that has `ssh`. It is off until you name a key that may come in:

1. On your computer: `ssh-keygen -t ed25519`, if there is no file `.ssh/id_ed25519.pub` in your home folder yet. Of the two files that it makes, the one
   with `.pub` is for others, and the other one never leaves your computer.
2. Write the line in that `.pub` file into `flow.txt` on the card, up to four of them: `ssh_key = ssh-ed25519 AAAA... you@laptop`. Start the Pi again.
3. `ssh ADDRESS`. Any user name is right. The first time, `ssh` shows a fingerprint and asks whether this is the right computer: the same one stands
   in the log on the Pi's own screen (F1) and at its serial port. `http://ADDRESS/log` has it too, but if somebody in your network pretends to be this Pi,
   that page may be theirs as well. A new card has a new key: `ssh` then says `REMOTE HOST IDENTIFICATION HAS CHANGED`, and `ssh-keygen -R ADDRESS` lets you in again.

`ssh ADDRESS` is the shell with the log as it is written, and `exit` or Ctrl-D ends it. Ctrl-C stops `record`, `hear` and `bench`. `ssh ADDRESS log` gives the answer of one command and nothing
else, so it goes into a file or another program: `ssh ADDRESS state | jq .speech`. `printf 'mic\nmem\n' | ssh ADDRESS` does the same for several
commands. The exit status is 0, or 127 if there is no such command, or 1 if `try`, `keep` or `back` (see below) did not work. As long as somebody is logged in, the second line on the screen says who, unless
the text is switched off (key H). Eight connections fit at the same time.

There are no passwords, no other kinds of keys, no copying of other files (scp, sftp) and no forwarding of ports. Clients need the encryption
`chacha20-poly1305@openssh.com`: OpenSSH, PuTTY, dropbear and asyncssh have it, paramiko 3.5 has not. The connection is also safe from somebody
who records it today and has a quantum computer one day, if the client knows ML-KEM (OpenSSH 9.9 and later).

We wrote the server ourselves, but not its cryptography, which is from [Monocypher](https://monocypher.org), [mlkem-native](https://github.com/pq-code-package/mlkem-native)
and wpa_supplicant. Nobody from outside has examined it. Keep the Pi in your own network, and open no way to it from the internet.

**A new system, without taking the card out.** This needs a line of its own in `flow.txt`, `update_key = ssh-ed25519 AAAA... you@laptop`: whoever has that key
can put any program into the Pi. Then, after `./build`:

```
tools/update.sh ADDRESS
```

The Pi first starts the new system from its memory (`try`), and nothing gets written to the card: if the new one does not answer, the power switch brings the
old one back. Nobody has to go there for that, either. The watchdog of the chip starts the Pi again, with the old one, 15 seconds after the new one hangs, and
the new one gives up by itself if it shows no pictures for a minute, or if nobody comes in with that key within five minutes. When the new one has shown
pictures for a minute, it writes itself onto the card (`keep`). The one before it stays there as `kernel8.old`, on a Pi 4 as `kernel8-rpi4.old`:
`ssh ADDRESS back` and then `ssh ADDRESS reboot` take it again. The
power may go off at any moment of that: one whole system is always on the card.

Without a network: copy only `kernel8.img` (3 A+) or `kernel8-rpi4.img` (Pi 4) from `.work/out` onto the card. `flow.txt` and the model stay as they are.

Somebody in your network who keeps knocking without a key gets only a part of the eight places, and you still come in. With dozens of addresses at once
they can keep you out for as long as they go on. That is all they get: the picture, the sound, the page, the keyboard and the serial port go on.

## The shell and the keys

**Keys:** V changes the look, the space bar turns the bars around, H hides the text, + and - change how loud the microphone counts, Ctrl gives
power as long as it is held, F1 opens the shell. With a mouse: middle button, right button, wheel, left button. `keyboard = DE` in
`flow.txt` is for a German keyboard; six other layouts are there.

`record 10 hello.wav` in the shell writes what the microphone hears to the card, sample for sample.

**Sound out of the 3.5 mm socket** of a Raspberry Pi 3: `tone` plays 440 Hz for two seconds, at a tenth of what the socket can do; `tone 1000 5` is 1000 Hz for five.
Whatever plays there never gets more than a third. It shares nothing with a HAT on the pins, whose sound has another clock, other pins and a DMA channel of its own: in the
emulator all samples of a tone came out and the HAT heard everything meanwhile, bit for bit (`just jack`). **No real board has played it yet.** What it sounds like, and
whether it hums or cracks, only that can say.

**Or out of the loudspeaker socket of the ReSpeaker HAT V2.0,** with `voice = hat` in `flow.txt`; `tone` goes there, too. The two microphones go on meanwhile. Version 1 of the board cannot do it here.

- **The amplifier there (TPA2005D1, 5 V) wants a loudspeaker with at least 6.4 ohm;** that is one of its absolute maximum ratings. One with 8 ohm is right. For one with 4 ohm all the same, the sound chip has a limit of -12.5 dB before that output is opened: 950 mV and 0.24 A at most (0.28 A if it has 3.4 ohm), whatever is played, where the amplifier may give 0.78 A. No setting changes it ([patches/90-hat-speaks.patch](patches/90-hat-speaks.patch)).
- Speech may use all of that limit: 949 mV at most (`LOUD`, 0 dB, in [src/pi/hat.cpp](src/pi/hat.cpp)). A tone is 10 dB softer by itself: 285 mV.
- **`HAT_LIMIT=-6.5 ./build`** makes an image with twice the voltage: 1.89 V at most, 0.47 A with 4 ohm, 0.56 A with 3.4. The build takes -12.5 (normal) and -6.5, and nothing louder. **The risk:** with 4 ohm the amplifier works outside its sheet, and at worst the loudspeaker socket of the HAT breaks for good. So it is only for a board whose owner has said yes to that. Nat did for the lab board on 29 December 2026, with the 4 ohm loudspeaker of the ReSpeaker Lite: louder, not hot, and it stays so there. The log says which one it is: `hat: the loudspeaker gets 948 mV at most`, or 1892.
- Nothing can switch that amplifier off. So the chip is muted whenever there is nothing to say, and before a restart. After a crash it stays as it was until the next start.
- Without this setting all outputs of the chip stay off, as before.
- In the emulator, `just hat-voice`: the voltage at the loudspeaker sample by sample, also through a restart and a reset, and all that the microphones hear, bit for bit.
- **On the real board** (Raspberry Pi 3 A+, 29 December 2026): two tones, 144,000 samples each, 0 holes, and Nat heard them; 60 pictures a second meanwhile. The microphones stood at 0.010 in silence and at 0.467 during the tone. Speech, too: first 10 dB softer, then with these 0 dB, and Nat heard no distortion.

**How fast is it?** `times` shows how long a picture, each of its steps and the last phrase took; `times new` counts from now on. To compare two versions,
`bench flow` draws the same 300 pictures with 1, 2 and 3 cores, and `bench ears FILE.wav` writes a file from the card down ten times. Checksums say whether
the result is still the same, and a run during which the processor changed its speed does not count. In an emulator that is always so.
`bench flow 20 2:5000` makes step 2 of its pictures 5000 us longer, to see whether the numbers say so.
Whether a version has more to do than the one before shows on a busy computer, too: with `./run up --board 3a+ -icount shift=0,sleep=off` QEMU counts, and its
clock goes by the work: 1 ns for each instruction, all cores together. "a picture 41.5" in `times` then means 41.5 million. It is slow, and knows nothing about the memory of a real Pi.
If `up` says that the Pi does not answer, it runs all the same: wait a little, then `./run sh times`.
`bar on` puts a white bar on the picture that moves by the same step in each turn of the monitor: film it in slow motion, and pictures that come late show.
On a computer in the same network `tools/measure.py ADDRESS [MINUTES]` asks the Pi for so many minutes (10) and says what to try next, and `tools/board-numbers.py FOLDER ssh ADDRESS`
asks for everything at once: the log, the loops, the counters, and `bench flow` seven times.

`layer`, `gpu` and `pmu` try hardware that no emulator has. [FIRST-BOOT.md](FIRST-BOOT.md) says how, and what can go wrong.

## What others can see

- The page of the Pi (`http://ADDRESS/`) only shows how the system is: levels, names and the log (`http://ADDRESS/log`), never sound, and nothing can be
  changed there. Everybody in the same network can open it.
- What the microphone hears stays in the Pi, **unless you write a computer into `flow.txt` that gets the phrases** (`send_to`). They go there without
  encryption: whoever is in the same network may be able to listen. Only `record` writes sound to the card.
- What was said, as text, is on the screen and in the shell, nowhere else: not on the page, not in the log, not on the card. With ssh it goes to your
  computer, encrypted.
- Whoever has one of the keys in `flow.txt` can do everything in the shell that you can: read what was said, record, start the Pi again.
- The log says who came in with ssh: the name that stands behind the key in `flow.txt`, and the address. Everybody in the network can read it at `/log`.
  You can change that name to any other one. The log has only letters from a to z: others show as `?`, and a name with none of them as `key 1`.
- Whoever has the key of `update_key` can replace the whole system. Without that line nobody can, also not with an ordinary key.
- Whoever has the SD card can read the Wi-Fi password in `flow.txt`, and the Pi's own key for ssh in `ssh.key`: with that one another computer could
  pretend to be this Pi. The shell and the page show neither. To get a new key, delete `ssh.key`.

## Read the code

| | |
|---|---|
| [src/pi/main.cpp](src/pi/main.cpp) | our first line of code on the Pi: memory, serial port, settings, then everything else |
| [src/pi/cores.cpp](src/pi/cores.cpp) | **the picture**: core 1 listens and leads, cores 2 and 3 help; as long as there is a phrase to write down, core 3 does that; core 0 has all the rest |
| [src/core/flow.c](src/core/flow.c), [sound.c](src/core/sound.c) | how the orb looks, and what it takes from the sound |
| [src/pi/mic.cpp](src/pi/mic.cpp), [hat.cpp](src/pi/hat.cpp), [usb.cpp](src/pi/usb.cpp) | the microphones, the HAT on the pins; keyboards, mice, and what gets plugged in |
| [src/pi/speaker.cpp](src/pi/speaker.cpp) | sound out of the 3.5 mm socket of a Raspberry Pi 3 |
| [src/pi/listen.cpp](src/pi/listen.cpp) | **speech to text**: from the microphone to phrases, to the model and to the computers in the network, and back onto the screen |
| [src/core/ears.c](src/core/ears.c), [ears-words.c](src/core/ears-words.c), [phrase.c](src/core/phrase.c), [speech.c](src/core/speech.c), [said.c](src/core/said.c), [thai.c](src/core/thai.c) | the model as a program in C; which words follow each other; where a phrase begins and ends; the question to a computer; the page with the texts; Thai letters |
| [src/pi/net.cpp](src/pi/net.cpp), [wifi.cpp](src/pi/wifi.cpp), [web.cpp](src/pi/web.cpp) | cable, air, and the page |
| [src/pi/ralink.cpp](src/pi/ralink.cpp), [ralink-air.cpp](src/pi/ralink-air.cpp) | a Wi-Fi stick with the RT3070: its chip, and what a station says and hears in the air |
| [src/core/ssh.c](src/core/ssh.c), [src/pi/remote.cpp](src/pi/remote.cpp) | **ssh**: the protocol, from the packets to the session; and the network, the Pi's key, who has to go and when |
| [src/pi/update.cpp](src/pi/update.cpp), [leave.S](src/pi/leave.S), [tools/update.sh](tools/update.sh) | a new system over ssh: into the memory, from there onto the card, and back |
| [src/pi/shell.cpp](src/pi/shell.cpp), [screen.cpp](src/pi/screen.cpp), [card.cpp](src/pi/card.cpp), [log.cpp](src/pi/log.cpp), [state.cpp](src/pi/state.cpp) | shell, monitor, SD card, log, and all of it in one line of JSON |
| [src/pi/times.cpp](src/pi/times.cpp), [bench.cpp](src/pi/bench.cpp), [tools/measure.py](tools/measure.py), [board-numbers.py](tools/board-numbers.py) | how long everything takes |
| [src/core/loops.h](src/core/loops.h), [src/pi/loops.cpp](src/pi/loops.cpp), [tools/a53-order.py](tools/a53-order.py) | loops that exist twice: as always, and in an order of instructions for the Cortex-A53 of the 3 A+. The one for the matrices of speech to text exists a third time, for the same processor. The Pi tries them at its start and takes a new one only if it is clearly faster and gives the same result |
| [src/pi/gpu.cpp](src/pi/gpu.cpp), [src/core/v3d.c](src/core/v3d.c), [tools/gpu-check.py](tools/gpu-check.py) | two tests of the graphics hardware, and a model of it after Broadcom's guide that checks one of them. The picture does not use it |
| [src/core/](src/core) | everything that knows nothing about the Pi: its tests and fuzzers run on any computer, `just test` |
| [patches/](patches) | what we corrected and added in [Circle](https://github.com/rsta2/circle), the C++ library below all this |
| [tools/phrases/](tools/phrases) | what taught the cutter to know a voice, and [rooms.py](tools/phrases/rooms.py): soft voices and rooms that are not silent, tried on a PC |
| [tools/qemu/](tools/qemu) | the parts that QEMU has not: **the Samson Go Mic, the ReSpeaker HAT, the PWM behind the 3.5 mm socket, and the Wi-Fi chip with an access point**. The chip starts only with whole files on the card, and [tools/wifi-files.py](tools/wifi-files.py) tells it which those are |
| [VERSION](VERSION) | which version this is: the day and the time (`just calver`). It stands in the first line of the log and in `state` |
| [run](run), [prove](prove), [tools/live/](tools/live) | the emulated Pi, all the cases, the page with its screen |

`just prove` tries everything on new cards, on both boards. [test/live.py](test/live.py) opens the page in a real browser and gives the Pi a tone in place of a voice;
`test/live.py --url ADDRESS` does that with an emulated Pi that runs already. [test/speech.py](test/speech.py) has the long tests of speech to
text: broken models, 100 phrases, sentence after sentence for minutes, the start with and without a model. [test/lan-pi.py](test/lan-pi.py), [stick-pi.py](test/stick-pi.py) and
[update-pi.py](test/update-pi.py) try the cable of a 3 A+, the Wi-Fi stick and the new system over ssh in an emulated Pi: they are parts of `./prove`, and each can
be started alone. `test/update-pi.py 3a+ cuts` switches the power off after each single write to the card; that takes long, so `./prove` leaves it out. [test/ssh.py](test/ssh.py) lets OpenSSH's
client, and others if they are there, talk with the same `ssh.c` on your computer.

## Licence

GPL-3.0-or-later. The parts of the image, where their sources are, and one open question: [LICENCES.md](LICENCES.md). Not a product of Raspberry Pi
Ltd., Samson Technologies or Seeed Studio.
