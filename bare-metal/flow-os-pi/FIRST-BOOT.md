# The first boot on a real Raspberry Pi

A 3 A+ with the ReSpeaker HAT V2.0 started and showed the orb on 28 December 2026. All the rest has only run in QEMU, where the Wi-Fi chip and the
microphone are models that we wrote ourselves. This is the order in which to look, and what each sign means. The same card starts a Raspberry Pi 4 Model B and a Raspberry Pi 3 Model A+.

## Ten minutes: the short way, for a 3 A+ with the HAT

1. Put the card into a computer and open `flow.txt` on it with a plain text editor. Fill in three lines, without quotation marks: `wifi_name = ...`,
   `wifi_password = ...`, `wifi_country = ...` (the two letters of your country, like TH), and for the steps from 7 on a fourth one, `ssh_key = ...`
   ([README.md](README.md#from-another-computer-ssh) says how; `update_key` does it, too). Capital letters count, and it has to be a network with 2.4 GHz. Save, eject the card.
2. With the power off: the HAT on all 40 pins, the monitor, the card. The USB socket stays empty. Then the power, 5 V and 2.5 A.
3. **Look for:** a rainbow for a moment (only if `config.txt` allows it, see "Before"), then the orb.
4. **Read the second line on the screen.** After some seconds: `WI-FI: your-network 192.168.7.50   MIC: ReSpeaker 2-Mics Pi HAT V2.0`. That number is ADDRESS
   from here on. Something else stands there: see the table below. A golden line names the line of `flow.txt` with a mistake.
5. Open `http://ADDRESS/log` in a browser (with `http://`, not `https://`) and load it again until it says `speech: ears.bin, 34.1 MB, is ready`, and if
   `words.bin` is on the card, too, `speech: words.bin, ... MB, helps it`. What somebody says before that waits until then, so its number of seconds is no
   good. Neither line comes without `ears.bin` on the card: [README.md](README.md#speech-to-text) says how to make one, then copy it
   onto the card, beside `flow.txt`.
6. **Say a Thai sentence**, half a metre away, then be quiet. The text comes onto the picture, and next to it stands how many seconds it took: note that number.
   The text comes, but the orb hardly moves: the voice is soft. `gain 18` in step 7 helps, or `gain = 18` in `flow.txt`.
7. On the computer whose key is in `flow.txt`: `ssh ADDRESS`, and `yes` the first time. Type `mem`, `mic`, `times`, then `exit`.
8. There, in the folder of this project: `tools/measure.py ADDRESS 3`. Say the same sentence now and then. After three minutes it prints a table and what to try next.
9. `ssh ADDRESS log > log.txt` keeps the log. Without a network: a photo of the screen after F1 on a USB keyboard.
10. To switch it off, pull the plug. If there is more time: be quiet, and `tools/board-numbers.py first-run ssh ADDRESS` asks for all other numbers. How long that
    takes on a real board nobody knows yet: some minutes, perhaps ten.

| The second line says | Means |
|---|---|
| `NEEDS wifi_name IN flow.txt` | the line is empty, or the file was not saved on the card |
| `NEEDS wifi_country IN flow.txt` | the two letters are missing |
| `LOOKS FOR IT`, for longer than a minute | there is no network with exactly this name: capital letters, or it has only 5 GHz |
| `REFUSED THE PASSWORD` | `wifi_password` is wrong |
| `ASKS FOR AN ADDRESS`, for longer than a minute | the router gives none: start that one again |
| `MIC: NONE` | the HAT does not sit right. Power off first, then push it down |

**If the screen stays black,** wait a minute, and then in this order:

- The red LED of the Pi is off or flickers: another power supply or cable.
- Clap close to the HAT. If its lights glow, the system runs, and the fault is between it and the monitor: is the right input chosen, does another cable or monitor
  work? Then write `hdmi_group=1` and `hdmi_mode=4` as two lines at the end of `config.txt` on the card: 1280x720, which nearly every monitor knows.
- The green LED blinks in a pattern: see the table under "If there is no picture". It never blinks: the Pi does not read the card. Push it in again, or write it again.
- There was a rainbow, and nothing after it: the firmware runs and our program does not. Then only a serial cable tells more. Does a card with an
  older version still start, if you have kept one?

**If ssh says no:** `Connection refused` means that `flow.txt` has neither an `ssh_key` nor an `update_key`, and `Permission denied` that this computer's key is not in it.
`REMOTE HOST IDENTIFICATION HAS CHANGED` comes after each new card, because the Pi makes itself a new key: `ssh-keygen -R ADDRESS`, then again.

## Before

- **Only for a Pi 4: update the boot EEPROM** with Raspberry Pi Imager (Misc utility images, Bootloader). USB chips with firmware older than `0138C0`
  sometimes lose a hub. Linux works around that, we do not. **And the monitor goes into the HDMI socket next to the power socket.** The other one stays
  dark.
- **Only for a 3 A+: write your Wi-Fi into `flow.txt`**, name, password and country. Or take a USB network adapter and a cable, which
  need no lines. Without either there is no page and no log in a browser. Its one USB socket takes the microphone alone, or a hub with keyboard and microphone.
- **A heat sink or a small fan.** Three cores draw all the time. Without one a Pi 4 reaches 80 degrees, gets slower, and the picture gets coarser. A 3 A+
  goes from 1400 to 1200 MHz at 60 degrees, and that is normal.
- A serial cable on GPIO 14 and 15 (115200 baud, 8N1) shows the log and the shell. F1 on a USB keyboard shows the same on the screen.
  As soon as it has an address, a browser shows the log at `http://ADDRESS/log`.
- For the first try, change `config.txt` on the card, if nobody has done it for you: put a `#` before `disable_splash=1`, and take away the one before `uart_2ndstage=1`.
  A rainbow on the screen then means that the firmware runs, and the serial port shows what it says.

## If there is no picture

| Green LED | Means |
|---|---|
| 3 short | it cannot start from this card |
| 4 short | `start4.elf` (Pi 4) or `start.elf` (3 A+) not found |
| 7 short | the kernel is not found |
| 2 long, 1 short | the partition is not FAT |

A red LED that is off or flickers: the power supply is too weak. Then the processor stays at 600 MHz as well.

A rainbow, but no line `rpi-flow-baremetal on a Raspberry Pi ..., ... MB, version ...` on the serial port: our program or the serial cable.

The monitor stays black, and the log ends with the line `loops, us as always ...`: the Pi hangs where it asks the monitor, before the first picture. Please copy
the log. If another line comes after it, the log goes on, and the last line says where to look.

## Step by step

1. **Log: `screen: 1280x720, 3 pages, monitor with 60 Hz`.** "1 pages" means that it will flicker. Black bars at the sides are normal. Blue and gold
   exchanged: the order of the colours is wrong.
   Before it `screen: 16683 us for a turn of the monitor. Line counter 1 says when one begins, 750 lines each`: the Pi sees where the monitor is. If it says `The clock says when
   one begins`, all goes well, too, but about once a minute a picture may stay one turn too long: the Pi counts a little too slowly, on purpose.
   `firmware: No answer to question 0x...`: the firmware left a question open. The Pi waits 3 seconds for it and goes on; please copy the line. `screen: the
   firmware does not show another page`: the picture goes on, but it may look torn.
2. **`ps` and `mem` in the shell**, at once and again after 10 minutes. Coarse and below 1500 MHz (3 A+: 1200): too warm, or a weak power supply; the
   log says which. Coarse from the start: normal on a 3 A+; on a Pi 4 the memory is slower than we thought.
3. **`usb`** shows hub, microphone, keyboard and mouse. Something is missing after power-on, but not after plugging it in again: write
   `usbpowerdelay=1000` into a file `cmdline.txt` on the card. Then **`mic` twice, 10 seconds apart**: the number of frames must grow by about
   480,000. Fewer means lost packets.
4. **`record 60 x.wav`**, and listen to it on another computer: the file lies on the card, and only the card brings it there. Ctrl-C ends it earlier. Regular clicks would be a fault of ours. Then pull the microphone out, plug it in
   again, and press its volume buttons. What the microphone's own volume is after power-on, nobody sets: is the level in `mic` fine for a voice?
   **The ReSpeaker HAT:** the log says `hat: ReSpeaker 2-Mics Pi HAT V1 (WM8960)` or `V2.0 (TLV320AIC3104)`, or why there is none. Pull the USB
   microphone out: after some seconds `mic` shows the HAT. Tap on one of its two microphones, then on the other, while `record 10 y.wav` runs:
   on the left you must hear the one that is marked MIC1 (or L). Its button changes the look. The lights stay dark in silence, and with a soft voice.
   **Speech to text**, if `ears.bin` is on the card, and perhaps `words.bin`: the log says how big they are and when they are ready. Say a
   sentence, and look at the time that stands next to its text: that is the number that no emulator could tell us. While it writes there may be fewer
   pictures, on purpose. Are there as many as before as soon as the text is there? Then `ps`, and the temperature in `mem`, after ten sentences in a
   row. The same with the HAT, from two metres away.
5. **A mouse or a keyboard** that stands still for about 2 seconds now and then is known from this USB chip. One that stays dead is a fault of ours.
   `Over-current condition on port N` or `Hub over-current condition` in the log: something draws more than the sockets give. They go off, and
   come back half a second after it is over, with everything on them. If they stay dead, that is a fault of ours.
6. **The card:** its size stands in the log. Record once more while a computer loads the Pi's page again and again, over cable and Wi-Fi. On a 3 A+ the
   card and the Wi-Fi chip hang on two controllers of the same kind: does the one go on while the other works?
7. **Cable:** an address by DHCP, and a `ping` from another computer that goes on while the Wi-Fi starts. On a 3 A+ with a USB network adapter, in a hub beside
   the microphone: does the microphone go on without gaps (`mic` twice, step 3)? Pull the adapter out and put it in again: the screen must say
   `ETHERNET: NO ADAPTER`, and some seconds later its address. The same with the network cable alone: `ETHERNET: NO CABLE`. All USB runs at 12 Mbit/s there; `usb = fast` in `flow.txt` tries more.
8. **Wi-Fi:** `wifi` shows the state. `NEEDS wifi_country IN flow.txt`: write your country there, in two letters. `THE CHIP DOES NOT START`
   comes after half a minute, if the files of the chip on the card are missing or damaged, or it does not answer. The Pi tries that only once, so switch it
   off and on. If it says so again, look at the log. `can't find brcmfmac43456-sdio.bin` there means that this board has the other Wi-Fi chip, whose files are not on the card. `does not know the country`: the chip
   has no rules for this one and takes those that hold everywhere. The emulated chip takes any two letters, so please tell us which one it was.
   **A stick with an RT3070** (`148f:3070`; `usb` in the shell names it) uses the same lines of `flow.txt` and takes over from the chip on the board,
   if it is there when the Pi starts.
   It has only ever met an emulated chip. A stick may need more power than the Pi gives: use a hub with its own supply if the Pi restarts.
9. **ssh**, with a line `ssh_key` in `flow.txt` ([README.md](README.md) says how). The log says `ssh: on. The key of this Pi is SHA256:...`. If it says
   `ssh: off, because the hardware gives no random numbers`, or neither of the two after a minute, it is the generator in the chip: that one was only
   tried in the emulator. `ssh ADDRESS log` from another computer, over cable and Wi-Fi: how long does it take? In the emulator it is about half a
   second. Then `ssh ADDRESS`, and speak a sentence while you type: does the orb go on as before? After `reboot` your computer must not complain that
   the Pi has another key.
    **A new system over ssh,** with a line `update_key` in `flow.txt`: `TRY=1 tools/update.sh ADDRESS` starts it from the memory. Does the picture come back, and do
    microphone, Wi-Fi and USB work as before? Then switch the power off and on: the old one must be there again. Then once more, and `ssh ADDRESS crash` in
    the new one: the monitor shows the last lines of the log (take a photo, they are gone afterwards), and after 15 seconds the old one must come back by itself. That is the watchdog of the chip. Without `TRY=1` the new one stays: that takes a
    minute longer. `ssh ADDRESS back` and then `reboot` take the one before it. So far
    only the emulator has shown that everything is found again without the power going off.
10. **The monitor switched on after the Pi**, and another one, for example with 4K. If the picture is only 640x480, set `hdmi_group` and `hdmi_mode`
    in `config.txt`.
11. **`reboot`, and power off and on, 5 times each** with everything plugged in. Is everything found each time? Then `crash`: the monitor must show
    the last lines of the log with the reason, and stay like that until you switch the power off and on.
12. **Numbers.** With `ssh`, or on the serial port, so that they are safe: `ssh ADDRESS times > times.txt` after some minutes, then `bench flow`, and `bench ears
    x.wav` with a file of yours from the card. The last line of each says whether the run counts. While they work the picture on the
    monitor stands still for some seconds up to minutes: that is no crash. Ctrl-C in `ssh ADDRESS` ends them. `loops` shows which loops the Pi has taken. `bar on`, and
    film the monitor in slow motion: uneven steps are late pictures. `bar on 50` asks for each new picture in the middle of a turn: if the bar breaks into two,
    the firmware does not wait for the end of a picture. `bar off` ends it.
13. **Hardware that no emulator has,** at the very end, one after the other, and please copy all that they say. `layer`: does a small moving picture with
    sharp letters lie over ours? `layer off`, or a minute, takes it away. `gpu` (3 A+): the 3D part fills a page and draws a triangle. `pmu`: if the firmware
    forbids the counters inside of the processor, the system stops at that moment, and only the power switch helps.
14. **A 3 A+ without its card, but on the USB cable of a computer** that runs Raspberry Pi's `rpiboot`: does the computer see it? And does it still with
    a card that has the model, but no `bootcode.bin` and no `start.elf`? Then a new system needs no card in a computer. Take every other power supply away
    first: whether a computer and a power supply may feed the Pi at the same time, we do not know. `config.txt` says which line never to add.
15. **One night.** Does the orb still move with the voice in the morning, and does it answer in the network?

Please note what the log says at each step that goes wrong: `log` in the shell shows the last 256 lines, and `ssh ADDRESS log > log.txt` puts them into a file.
