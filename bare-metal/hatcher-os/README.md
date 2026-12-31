# Hatcher OS

A Raspberry Pi 3 A+ without Linux. It comes over the LAN cable, by [../net-boot-pi](../net-boot-pi), gets an address, connects to an MQTT broker, and sends and receives. All of it stands on the
monitor. Issue #44.

**State: in the emulator only.** Nothing here has run on a real board yet. What was tried is [below](#what-was-tried).

```
just hatcher-os build            .work/out/hatcher-os.img, 0.3 MB, for the server of net-boot-pi
just hatcher-os prove            everything under "What was tried", in emulated Pis, with pictures
just hatcher-os run up                 an emulated Pi with a broker and a shelf, for a look: run say, run button, run keep, run shot, run rm
just hatcher-os record                 on black, for the real board: writes down what the serial port and "log" say, with the time
just hatcher-os board                  on black, for the real board: sends, restarts it, and says what came and how long it took. --shelf changes the app, too
```

It takes the broker from the line `server` in `boot.txt` on the card: the computer that has sent it, port 1883. There is no other setting.

## How to install

Nothing gets installed on the Pi. Its card has the loader, [../net-boot-pi](../net-boot-pi), and black hands out everything else.

1. On black, once for each version: hatcher signs the app, and `./shelf put FOLDER` puts it onto the shelf.
2. `./shelf place hatcher-os`, and the Pi off and on. It stands on the monitor some seconds later.
3. `./shelf keep` runs on black. From now on one order changes the app: `mosquitto_pub -h BLACK -t pi/ID/cmd/install -m chick`, and `-m hatcher-os` brings it back. `ID` stands on the monitor.

`SHELF=FOLDER` in front of `./shelf` is the folder of the server that the card names. More: [another app, by one order](#another-app-by-one-order).

## What it says, and what it listens to

`ID` are the last six digits of the network adapter's address (MAC). Everything is below `pi/ID/`, and it subscribes to `say`, `cmd/+` and `install/state` there and to nothing else.

| Topic | What | Retained |
|---|---|---|
| `online` | `1`, and `0` after a goodbye or as the last will, about 15 s after a cable came out | yes |
| `version` | the app and its version: `hatcher-os v26.12.28-alpha.1900` | yes |
| `address` | its address in the home network | yes |
| `started` | why it has started, in words. `started/chip`: what the chip and the firmware say, as numbers | yes |
| `power` | whether the supply was too weak, how often, and when last | yes |
| `button` | `down 1`, `up 1`, ...: the button of the ReSpeaker HAT | |
| `log` | each line of its log, numbered | |
| `before` | after a restart: the last lines of the run before | |
| to it: `say` | any text. It stands on the monitor and comes back as `echo`, up to 256 bytes. Letters that are not ASCII are a `?` on the monitor | |
| to it: `cmd/reboot` | with any text: the loader comes and gets what the server has then | |
| to it: `cmd/before` | the last lines of the run before, once more | |
| to it: `cmd/install` | the name of an app: [another app](#another-app-by-one-order) comes | |
| `answer` | to each order: what became of it | |
| `install/state` | from black: what became of an order to install | yes, but not a refusal |

- **A retained order is refused.** The broker would give it again at each connection, and the board would never stop restarting.
- **An empty order to restart or to install is refused.** That is what comes when somebody clears a retained one: to a Pi that is connected it looks like a new order.
- An order that it does not know is refused, and answered.
- What could not be sent is not sent later. The button that was pressed without a connection is a line in the log.

**Whoever is in the home network can send it a text and restart it, and can read all of this.** The broker asks for no password. So:

- the log has no addresses (`x.x.x.x`), no names and no keys in it, and nothing that somebody has said. Lines are not retained;
- an order is a name. It never carries an address, a file or a path.

The serial port gets the same lines, with addresses: 115200 baud, 8N1, 3.3 V, pin 8 of the Pi (GPIO 14), ground at pin 6. The HAT sits on these pins. `record` writes them down, and `log` and
`before` from the broker, into `.work/record`, which stays out of git. It does not write down what somebody has said.

## Another app, by one order

```
mosquitto_pub -h BLACK -t pi/ID/cmd/install -m chick
```

About 6 s later, in the emulator, the chick runs on the Pi and reports itself: an egg that hatches at the press of the button. `-m hatcher-os` brings Hatcher OS back. On black, `shelf` does it:

```
../net-boot-pi/build pack file IMAGE --name egg --watchdog on      whoever has the key signs each app beforehand
./shelf put FOLDER                                                 the finished folder goes onto the shelf; ./shelf list
./shelf keep                                                       waits for orders, never sees the key
```

| What comes | What `install/state` says |
|---|---|
| the name of an app on the shelf | `chick: has the place, the Pi restarts`, then `chick: runs, v...` when it has reported and stayed for 20 s |
| any other name; a retained order; one while another is not finished; one for a Pi that is not here; an app that does not report | `refused: ...`, and nothing restarts |
| an app that does not report within 90 s (and 1 s more for each 0.25 MB), or falls over, or loses its connection, in the 20 s after that | `...: did not report in time. hatcher-os has the place again`: **the one that ran last comes back, without a hand** |

- **An order is a name on this shelf.** It carries no address, no file and no path. The loader checks the signature as always.
- **Whoever is in the home network can switch between our signed apps,** and no more.
- **There is one place, `egg`,** for all Pis whose card says `system = egg`. An app for one Pi is what the others get at their next start, too.
- **Only an app that reports can be ordered.** voice-pi does from .2010 on. Flow OS and older voice-pi do not: they would run well and lose the place all the same after 90 s, and they obey no order to
  go. `shelf` knows them by their image, in which nothing says who they are, and refuses. They go by hand: `./shelf put FOLDER --says "voice-pi VERSION"`, `./shelf place voice-pi`, and then the power
  off and on. **What a hand has brought, only a hand takes away:** as long as such an app has the place, every order is refused.
- `./shelf put FOLDER --as voice-pi-next` puts a new version beside the one that is proven. The order is then `voice-pi-next`; it reports as `voice-pi`, as before.
- **Before an app of somebody else gets onto the real shelf,** the emulator tries it there and back: `./run up FOLDER=NAME`, `./run keep`, and in another terminal `./run board --shelf NAME`.
- `put` looks at each length and SHA-256, and that there is a signature. Whether it is ours only the loader can tell. It refuses, asks again every 10 s, and the place goes back like after a crash.
- What was signed lies in `.apps/SHA` and is never changed; the place, the shelf and "ran last" are links to it. So an old version is there when its successor fails.
- **From the first `place` or `keep` on, the place is a link.** What was in it is an app now. `pack --name egg` into this folder stops with an error then and harms nothing; `./shelf put FOLDER` and
  `./shelf place NAME` do it instead. The server needs no restart.
- **What became of an order is said until the broker has it.** If the broker or black itself is too busy for 5 s, `keep` tries again, and only the last word counts. The order to restart is sent once:
  twice would be two orders.
- One `keep` for each folder: a second one does not start. If it is stopped in the middle of an order, the next one goes on with it, unless a hand has given the place to somebody meanwhile.

## Why it started

`started` begins with one word: `power`, `order`, `button`, `crash`, `watchdog`, `stuck` or `unknown`.

- **A note in the memory** says what the run before did last: ran, was told to restart, crashed. It lies at 0x62000, where neither the loader nor Circle writes, with a checksum; so do the last 32
  lines of the log. After a loss of power there is nothing good there, and a line of which only a half was written does not count.
- **An app that leaves no note** (one without `box.c`) does not take the old one away either. So Hatcher OS says after it what became of the app before it, and does not know better.
- **The loader** counts how often it has started something that did not say that it arrived, and leaves the number in the memory, too. An app that hangs at once leaves no note of its own:
  `watchdog: 3 starts failed. Before: ...`.
- **The chip** has a register for it (`PM_RSTS`). It loses its bits when it is read, and the firmware reads it first, but keeps the value and tells it (mailbox tag `0x00040011`). That is what the
  firmware's author says ([here](https://github.com/raspberrypi/linux/issues/932), and [here](https://github.com/raspberrypi/firmware/issues/877)). **No board of ours has shown it yet.** So the
  note counts for more, and if the two do not agree, both are said.
- **The emulator** answers as he says: [tools/chip.patch](tools/chip.patch), ours. So it shows that our program is right if he is, and nothing about the chip.
- Not known on a real board either: whether its memory outlives a restart. The loader relies on the same.
- A crash is said with its address (`PC 0x81AD0`). `./build line 0x81AD0` names the line in the source, for the image that was built last.

## What was tried

In the emulator, with `./prove`: a Pi 3 A+ in QEMU, loaded by net-boot-pi over an emulated USB network adapter, with a Mosquitto 2 beside it.

| What | Seen in the emulator |
|---|---|
| start | signature checked, address by DHCP, connected 0.8 s after its start |
| `say`, `echo`, `button` | there and back, Thai byte for byte; each press arrives once |
| the broker goes for 14 s and comes back with an empty memory | connected again 1 s later, all facts are there again; a press in between is not sent late |
| the cable comes out | seen at once; the others hear `online 0` after 14 s; in again: connected after 1.4 s |
| the cable is out for half a second; the whole adapter comes out | connected again after 2 s, `online` is 1 |
| the cable comes out behind a switch, or the broker stands still | noticed after 8 to 10 s |
| no adapter, no cable, no DHCP, no broker at the start | it says which, and goes on by itself |
| something that is no broker, or says nothing | it says so and tries again |
| five orders that there are not, one for another Pi | refused; no restart |
| `reboot`; the same as a retained message; clearing the retained one | the loader is back and loads it again; restarts once, and then refuses; no restart |
| it starts by power, an order, the button, after a crash, a hang, a hang of the connection only, a loss of power that the memory survives | `started` says each of the seven. A hang ends after 14 s, one of the connection after 30 s |
| the supply gets weak, strong again, and weak for a millisecond | `power` says all three |
| `install` the chick, and Hatcher OS again | the chick reports 6 s after the order |
| ten names that are not on the shelf, among them a path and an address; an app that does not report; a retained order; one for another Pi | refused; no restart |
| an app that crashes, one that hangs, one that never finds the broker | Hatcher OS is back after 24 to 35 s, 137 s and 130 s, and `started` says what was wrong |
| an app whose signature is wrong, and all its sums are right | the loader refuses it and asks again by itself, ten times; Hatcher OS is back after 95 s |
| the program on black is killed before it has told the Pi to restart, or while the Pi restarts; it does not run at all | started again, it brings the app after all; the Pi says that nobody has answered |
| texts of 20 000 and 200 000 letters, none, all 256 bytes | the connection stays |
| 20 000 messages at once | the broker gives it 5000 to 5700 and throws the others away; it answers each of those, in their order |

Its two parts that read other people's bytes, `mqtt.c` and `box.c`, are tried on the computer: `./build test`, with wrong packets, single wrong bits, half written lines and a fuzzer. So are `record` and
`shelf`, without a Pi. `board`, which will judge the real one, is a part of `./prove`, and the proof plays the hands.

## For another program without Linux

The connection is made to be taken: `mqtt.c`, `mqtt.h`, `broker.cpp`, `broker.h`. It wants a network of Circle (cable or Wi-Fi), and five functions from the program around it: `now()`, `say()`,
`let_others()`, `text()`, `text_list()`, as Flow OS and espnow-pi have them.

1. In your Makefile: `hatcher-os/src` at the end of `VPATH`; `-I` for it and for `net-boot-pi/src` (`text.h`) at the end of `INCLUDE`; `broker.o mqtt.o` in `OBJS`; `net` in the libraries. Your own
   `pi.h` stays yours: each file takes the one beside it.
2. `broker_start(net, host, port, filters)`, once; `broker_fact("version", ...)` for what is so, `broker_event("button", true, ...)` for what happens.
3. Write `broker_heard()`: what comes. Refuse a retained order there (`old`).
4. Before a restart: `broker_bye()`.

What `broker_heard()` answers goes out before the next message is read. So in a burst nothing gets lost here, and the broker has to wait.

It has a task of its own and waits nowhere for long. `online` and `address` come from it. An app that has nothing of its own yet can take `base.cpp` as well, which has `main()`, the log, the monitor, the
watchdog, the button and the orders; then an app is one file, like `chick.cpp`.

For an order from the shelf a program needs three things. Without them only a hand can bring it:

1. after its start it says `version` as "NAME VERSION" (`online` comes from `broker.cpp`);
2. the same text stands in its image, behind `@(#)app ` and with a zero byte after it;
3. it obeys `cmd/reboot`, whatever the text is: `shelf` sends `install`. Only a retained one and an empty one do not count.

**Why not Circle's own MQTT client?** From reading its source, not from trying it: a QoS 0 message goes out with two bytes too many in front of the text; a broker that takes the connection and never
answers is waited for without an end; a message longer than its buffer ends the connection, and a retained one does so again each time. Ours is 200 lines.

## Files

| File | What |
|---|---|
| `src/hatcher-os.cpp`, `src/chick.cpp` | the apps |
| `src/base.*` | what all our apps share |
| `src/broker.*`, `src/mqtt.*` | the connection, and the bytes of MQTT 3.1.1 |
| `src/box.*` | the note and the lines for the next start, and what they mean |
| `src/screen.*` | letters on the monitor, from espnow-pi |
| `build`, `run`, `prove`, `tools/`, `test/` | building, an emulated Pi, the proof, the tests on the computer |
| `record` | writes down what a real one says |
| `board` | tries a real one from black. In the emulator: `./run board` |
| `shelf` | the apps, on black |

Licences: [LICENCES.md](LICENCES.md)
