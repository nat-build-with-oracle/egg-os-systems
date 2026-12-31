# claw-linux

A Raspberry Pi 3 A+ that gets a small Linux over the network, from `net-boot-pi`. On the monitor stands [herdr](https://github.com/herdrdev/herdr); in its left pane runs the real
[thClaws](https://github.com/thClaws/thClaws) (0.161.0), on the Pi itself, in a cage. The right pane looks at a herdr session of another computer, and can only look.

**State: all of it works in the emulator only.** On the real board, 29 December 2026, 14:21, Linux lived, on trial, with all its drivers, but nothing came over the network. Most likely everybody who
wrote to the serial port stood still there for ever, the keeper first of all. Nobody waits for that port any more (`./prove trial-deaf`). Whether that was it, only the board can say.
thClaws has only ever spoken to a false model here (`tools/model.py`).

![The desk](screens/desk.png)

## What is where

| Program | As whom | What it does |
|---|---|---|
| `recorder` | root | the first of all: writes down the kernel's log and our steps, in the memory, on the monitor and over the network |
| `keeper` | root | reads the card once and lets go of it; cable or Wi-Fi, address, time, watchdog, the button of the HAT, orders over the network; the only two ways out |
| `direct` | key | the only one that has the key of the model: asks it over TLS, if the door in `claw.txt` begins with `https://`. In Rust |
| `term` | screen | the monitor: 1280x720 is 128 columns and 35 rows, with Thai; the keyboard, Ctrl+Space changes to Thai (Kedmanee) |
| `herdr` | pi | the panes |
| `cage` | claw | thClaws, and all that it starts |
| `look`, `frames` | pi | the session `pi` of the other computer, by ssh |

## The cage

The limits of thClaws are not what we rely on. Whatever the model talks it into:

- **Network:** it has one of its own with nothing in it but `127.0.0.1:4000`. There the keeper takes `POST /v1/chat/completions`, puts the token in and passes it to the door. No other
  computer can be reached, not by a mistake in a firewall either: there is no network card. The kernel of Raspberry Pi has the firewall only as modules, and none is needed.
- **Token:** it stays with the keeper. thClaws never sees it, and neither does the desk.
- **Files:** `/claw` only, in the memory: empty after a restart. The system is read-only; the card, `/run`, `/sys` and the home of the desk are not there.
- **Rights:** user 101, no capabilities, `no_new_privs`, processes of its own only.
- **Size:** 96 MB and 96 processes, all of it together. More than that is stopped, and the desk goes on.

The pane starts it with `--permission-mode ask`: a tool waits for `y`. By itself this version would run every tool without a question.

| Do the flags of thClaws 0.161.0 (`341b5a7`) hold? Tried with a model that calls Bash whatever it is offered | |
|---|---|
| `-p --allowed-tools Read` | yes: one tool offered, Bash refused |
| `-p --disallowed-tools Bash` | yes: Bash refused |
| `--permission-mode ask` in the pane | yes: waits; after `n` it has not run, after `y` it has |
| `-p --permission-mode ask`, with nobody to ask | **no: it runs the tool** |

## The way to the model

There are two. The line `door` in `claw.txt` picks one.

### Straight to it: `door = https://NAME/PATH`

    thClaws -> direct on the Pi -> TLS -> the model

No other computer of ours is needed (#155). In the emulator only, and with a false model (`test/far.py`): no real key has been on a Pi.

- **The key** lies on the card, in `model.key`, one line, beside `boot.txt`. No tool of ours writes it, and it is in no image. A process that does nothing else reads it from there and gives it to
  `direct` through a pipe; then it is only in the memory of `direct`, which runs as a user of its own and lets nobody look in. The proof searches the memory of every process for it.
  **Whoever has the card has the key:** take one of its own for this Pi, which can be taken back.
- **What goes through:** `POST /v1/chat/completions` with the model from `claw.txt`, 240 in an hour at most. Nothing else, and to nobody else. The cage is the same as before.
- **The certificate** has to be right for that name, and signed by one of the usual authorities (`webpki-roots`, built in). If it is not, nothing is sent, neither the question nor the key.
- **The time:** a Pi has no clock, and a certificate has dates. So `direct` asks for it by NTP (`time` in `claw.txt`). That answer is not signed: whoever forges it can make an old certificate of the
  right computer look good, and needs its key as well.
- **When it does not work,** the line and thClaws say why: no key on the card, the key refused (401), the plan used up and until what hour (Z.ai counts in UTC+8, here stands Thai time), too many
  questions at once, a wrong certificate, no time, nobody knows the name, no network. While the plan is used up nobody is asked again.
  The page Flow says it in Thai. The same for the hour: 240 questions with the key on the Pi, 120 through `tools/pass-on.py`, and the line says until when ("enough for this hour, until 14:05").

`./build pack --emulator --test-authority FILE` makes a system that trusts one authority more, for the proof. Without `--emulator` it refuses, and the proof looks whether a usual system refuses that authority.

**Can the proof see a fault at all?** The part `direct-broken` asks the same questions of a system whose walls are open on purpose (`test/broken.sh`): the cage has the network of the Pi and sees `/run`, and `direct` takes every certificate. There each check of a wall has to be red. These three programs are made from changed copies of the sources; the sources themselves have no switch for it.

### Over a computer that has the key: `door = http://ADDRESS:PORT/PATH`

    thClaws -> keeper on the Pi -> tools/pass-on.py on another computer -> claw-glm on the computer that has the key

Here the key of the model is never on the Pi. What the Pi has is a token of its own that opens `pass-on.py` and nothing else. From the Pi to there it is HTTP: whoever can listen in the home network
reads the questions and the token. `--only` takes the address of the Pi; **over Wi-Fi it is another one than over the adapter.**

## Looking at another computer

`tools/pi-look` is the only command that the key of the Pi can run there. One line in `authorized_keys`:

    restrict,from="ADDRESS-OF-THE-PI",command="/PATH/pi-look" ssh-ed25519 ... claw-linux

It knows `list` and `see PANE`, for one herdr session with the name `pi`. With `pi-look --agents` the list also has name, state and folder of the agents in the usual session; never what stands in
their panes. Nothing typed on the Pi gets there. A pane there keeps its size.

## On a board

The board has the card of `net-boot-pi`. Build on white, the rest on the computer that serves:

    just claw-linux build
    just claw-linux mine "door = http://ADDRESS:PORT/api/coding/paas/v4" "token_file = FILE" "model = NAME" "look = NAME@ADDRESS" "look_host_key = ssh-ed25519 ..."
    just claw-linux build pack --sign

1. The card into the reader, then `tools/add-to-card.sh /dev/sdX`. It checks that this is the card of `net-boot-pi` (id `4e455442`), adds `claw.txt` and `claw.key` beside `boot.txt`, and reads
   them back. `boot.txt` is not opened. Whoever has the card can read all three.
2. `boot.txt` names the system. If it stays as it is, see "Under another name". The Wi-Fi comes from there, too.
3. Give out `.work/serve/claw-linux` with the server of `net-boot-pi` (`just claw-linux serve` does both, on port 6480).
4. Plug in: monitor, and a hub with a network adapter and a USB keyboard (the 3 A+ has one socket), then power.

### Under another name

The loader takes a plan only if it was made and signed for the name in `boot.txt`; another folder name alone is refused. For a card that says `system = egg`:

    just claw-linux build pack --sign --name egg          makes .work/serve/egg
    cp -r .work/serve/egg SERVED/egg.claw-linux           beside the folder that is given out now
    mv SERVED/egg SERVED/egg.before && mv SERVED/egg.claw-linux SERVED/egg

The server needs no restart. The Pi takes the other system at its next start. Back again: the same two `mv` the other way round.

A loader that keeps the system on the card starts the kept one, whatever the server has. After the two `mv` it needs a factory reset, see below.

### The computer to look at may come later

With `look` in `claw.txt` but without the line in `authorized_keys`, the right pane says so and asks again every 5 minutes, or when a key is pressed. So the card does not have to come out again.

### Which tools

The pane gives thClaws seven of its 45 tools: `Ls,Read,Write,Edit,Grep,Glob,Bash`. That makes a question a third as long. `tools = all` in `claw.txt` brings the others back; names with commas make
a list of your own. It is for the speed: what may be done is decided by the cage.

The line at the bottom says what is missing: the address, the door, the other computer. Button of the HAT for 3 s: starts again.

## Restart it from another computer

    ../../bare-metal/net-boot-pi/tools/remote.py ADDRESS-OF-THE-PI status | reboot | factory-reset

UDP, port 6481: the only thing here that listens in the network. The words and the tool are those of `net-boot-pi`, `src/orders.h` is the Linux side. An order counts only with a signature of the key
whose other half stands in `boot.txt`, for this address, once, within 30 s. A process without rights reads what comes in; it can ask the keeper for a restart or a factory reset, nothing else.

| In the emulator | reboot | factory-reset |
|---|---|---|
| a loader that keeps the system on the card | the same system from the card, also with the server off | forgets it: anew from the server |
| a loader from before, which keeps nothing | anew from the server | the same |
| the loader's note is gone from the memory, but the card has a place for a system | works | refused: nobody knows what is to be forgotten |

Power off right after `resetting`: it stays forgotten.

`checksum` in the answer is that of the kernel, and all versions of claw-linux have the same one. The line `runs` says which version it is.

## On trial

    just claw-linux build pack --sign --name egg --try 300

This system then restarts by itself 300 s after the start of Linux, unless somebody with the key has said by then that it stays:

    tools/order.py ADDRESS-OF-THE-PI stay

So a first start on a board that nobody can reach afterwards needs no hand: put the system from before back on the server while it runs, and the Pi finds home. **Not before the server has sent the
kernel:** the loader fetches the plan, the tree, the root, and the kernel last. With another system there too early it gets the wrong kernel, and refuses it by its checksum.
`tools/order.py ADDRESS status` says how many seconds are left. "stay" holds until the next start; the plan is still one for a trial.

| What goes wrong (loader v26.12.28-alpha.1835, which keeps nothing, if nothing else is said) | Who restarts it |
|---|---|
| no network, no adapter, herdr or the terminal dead | the keeper, in time |
| the keeper is dead and does not come back | `trial`, a program of its own, 10 s later |
| the whole keeper stands still, or a restart hangs | the watchdog of the chip, 15 s after its last food |
| the keeper waits for something that does not come, the card for example | `trial`, in time: on trial the watchdog gets its food all the same |
| a driver does not come back | the keeper, in time: the drivers load beside it, and the monitor names the one that hangs. After ten seconds the others go on |
| Linux comes up, and the keeper never does | the kernel stops to feed the watchdog after 60 s (`watchdog.open_timeout`) |
| a loader that keeps the system on the card | the keeper lets the card forget it first, so that the loader asks the server |

What it cannot help against: a server that still gives out the same system, or none. Then the Pi goes round, or waits for the server.

## The first look at a real board, with a false model

    ./build root
    ./build pack --name board --try 1800 --words "claw.limit=-6.5 cma=24M" --false-model

**Nothing that somebody says leaves the Pi:** the model is a small program in it (`tools/false-model.c`) that knows three answers and gives them in turn. No key, no `claw.txt`, no other computer but the server of the loader. A
`claw.txt` or a `model.key` that is on the card all the same is left alone. The root is that of `./build root`, byte for byte, with three files behind it (`tools/with-false-model.sh`).

`test/alone.py NAME [card]` looks at it in the emulator, with the loader of 28 December 2026; `card`: with a `claw.txt` and a key on the card. For that a second package with `--emulator` and another name: its root has the same SHA-256.

- **Memory, in the emulator:** while Linux unpacks, 86 MB packed and 206 MB unpacked are there at the same time. With the usual 64 MB for the graphics side it started with `mem=416M` and not with 386; the board has 446. With `cma=24M` it still starts with 366, and not with 346: the orb is drawn on the cores and does not need the rest.
- **The watchdog:** its driver comes after the unpacking, on the real board too (seen with `../openwrt-gpu`, 84 MB in 2.4 s). Until then the 15 s of the loader count.
- **In the log:** `FALSE MODEL: answer N: first word after ...`, `TALK: order N: an answer after ...`, `orb: large, ... pictures a second`, `hat: ... has stopped (N)`, `FALSE MODEL: memory:` once a minute. When the first sound comes out of the loudspeaker does not stand there: somebody has to listen.

## Is all of it there?

The system is unpacked into the memory. With `rootfstype=ramfs` it may use as much as there is; before, the kernel stopped at half of the free memory, and nobody on the monitor heard about it (found by
white, #155). So the last file of the root is `/unpacked`, with the version. If it is not there, the first program says so on the monitor and in the log, and the line under the desk says it for as long
as the system runs. A ramfs has no limit: whatever grows lies in a place that has one, `/run` 8 MB, `/tmp` 16, the desk 48, thClaws 64.

## What a start leaves behind

`recorder` is the first program. It writes down all that the kernel says, from its first line on, and our own steps, each driver among them. In three places:

- **On the monitor,** on trial: the kernel's log in small letters from its first second, then our steps in large ones, with the time. The last step counts its seconds and gets red after five.
  Below the clock stands how far the run before came. The desk comes when there is an address, or after a minute.
- **Over the network,** as soon as there is an address, to the computer that `server` in `boot.txt` names, UDP 6483. There: `tools/hear.py FOLDER --only ADDRESS-OF-THE-PI`.
- **In the memory,** in the last two of the 448 MB, which Linux is not told about (`mem=446M`). It outlives a restart, also with claw-pi in between, **but not a pulled plug.** The next claw-linux
  finds the log of the run before and sends that, too.

Not in it: a run that ends before the first program does. Then the next one says that nothing is there, or tells of an older run. A panic of the kernel is on the monitor only, for 5 s.

The log goes in clear over the network. The proof looks for the token, the key and the Wi-Fi password in it, and they are not there.

Each of these places has a process of its own, and so has the serial port: one that gets stuck takes nobody along.

## The card gets a new loader while it lies in the Pi

**Not for a real card in this state:** a review has found places where a cut in the power would leave the card without a way back. `./build card-upgrade` works for the emulator only until that is mended (#91).

    just claw-linux build card-upgrade --name egg --try 300      signed; it needs .work/in/new-loader.img, tools/LOADER has its checksum

A second system from the same parts, without herdr and thClaws. It starts, says so on the monitor, and waits. By itself it writes nothing, at no start. Then, on the computer with the key:

    tools/order.py ADDRESS-OF-THE-PI look [--claw .work/mine/claw.txt]       every write that it would make, and the SHA-256 of that list
    tools/order.py ADDRESS-OF-THE-PI go LIST                                 makes these writes and no others
    ../../bare-metal/net-boot-pi/tools/remote.py ADDRESS-OF-THE-PI reboot

The card is then as after `net-boot-pi/tools/upgrade-card.sh`: the old loader is `kernel8.old`, and there is a partition for the system that the new one keeps. Besides, `mbr.old` is the MBR of before, and `claw.txt` if wanted.
Nothing is mounted, `boot.txt` is not opened, and each sector is read back. The key for the orders comes with the signed plan. `src/card.c` knows the card, `src/upgrade.c` is the Linux around it.

`claw.txt` goes over the network in clear, as its token does with each question. The computer gives it to the address of the Pi only, once, and the signed order names its SHA-256. `claw.key` does not go this way.

| Step | If the power goes off then |
|---|---|
| 1 new files into free room, 2 their chains, in sectors of the FAT that nobody uses, 3 2 MB of nothing where the kept system will be | the old loader starts, as before |
| all of it and every old file read once more | the same |
| 4 the MBR, one sector | the old loader starts, and does not look at the new partition |
| 5 the sector of the root with `kernel8.img`: new loader, `kernel8.old`, `mbr.old`, `claw.txt`, all at once | the new loader starts |

**Not safe are two moments: the writes of 4 and 5.** If the power goes off while the card writes one of these two sectors, and the card does not finish it, the Pi may not start, and the card needs a reader. No order of writes
takes that away, and no maker promises that a cut leaves the neighbours of a sector alone. So nobody touches the plug from `go` until the new loader is there. If one of the two reads back wrong while Linux still runs, the old
sector is written back; if that does not hold either, it says `DO NOT RESTART`, goes on trying, and nothing restarts the Pi. While it writes, no order, no button and no end of a trial restarts the Pi, for ten minutes at most.

After it, under the old loader, `reboot` is the right order: a `factory-reset` is refused, because the note of the loader is missing and there is a partition now. Let the server give out another system before that
restart: the new loader keeps what it gets, and a trial of this one would come anew each time.

It says `STOP` and why, and has written nothing: another card, another first partition, something behind it, a card under 332 MB, a FAT32 that is damaged, no `boot.txt`, a `kernel8.img` other than the two that it knows, a
`kernel8.old`, too little room, no free line beside that of `kernel8.img`, less than 30 s left of the trial, a `claw.txt` that does not come or is another one, a list that is not the one of `look`.

## Measured, in the emulator

| | |
|---|---|
| Packed / in the memory | about 28 MB / 91 MB |
| Loader: from power on to the start of this Linux | 43 to 49 s, 40 s of it for the download |
| From there until door and other computer answer | 12 s |
| One short question from the pane: with the seven tools / with `tools = all` | 21,183 / about 61,400 bytes. 16 KB of both are thClaws's own instructions |
| Free memory with herdr, thClaws and the look running | 265 MB |

## Not proven

- **The real board, all of it.** Above all the USB adapter after the loader, see below.
- A real model: its speed, and what it does with its tools. 
- The speed of a real Pi, other adapters than that of the emulator, monitors of another size.
- That the watchdog of the chip ends a hang. Seen is only that it gets fed.
- The loader with a hub between it and the adapter. In the emulator the hub came after the loader.
- Speech and the microphones of the HAT: not begun.

## The USB adapter after the loader

In the emulator Linux does not see the adapter that the loader has used, until somebody pulls it out and puts it in again. **That is a gap of QEMU:** there the USB port never loses its power, whatever
is written into its register, so it never says again that a device is there. The loader cuts the power before it starts Linux, and if that was not enough, the keeper does it again, up to three times.

With `test/port-power.patch`, which gives QEMU's port a power switch, nobody has to touch the plug:

| In the emulator with the patch | Linux has an address |
|---|---|
| as it is | 5 s after its start, the keeper had nothing to do |
| a loader that does not cut the power | after 10 s: the keeper did it once |

Whether the chip of a real Pi does the same is what the first start on the board will show. If the monitor stays at `NO ADAPTER, port 21005`, the port has power and somebody is there, but Linux was not told:
then the adapter has to come out and in again, or Wi-Fi. `port 01000`: power, and nobody there.

To repeat it: copy the patch to `../../bare-metal/flow-os-pi/tools/qemu/95-port-power.patch`, `just claw-linux prove usb`, and take it away again. It is not in the emulator for all, because the
proofs of other systems wait for the missing adapter.

## Prove it

    just claw-linux prove            all parts, about 12 minutes: card size egg orders desk keyboard hub cage flags look faults empty wifi button direct direct-broken direct-empty torn trial trial-stay trial-stuck
    trial-driver trial-deaf trial-kept images upgrade upgrade-cuts upgrade-stops

Each part has a Pi, a door, a false model and a computer to look at of its own, in a container without a network. Pictures and logs: `.work/prove`.

`tools/pass-on.py` has its own test: `test/pass-on.py`. thClaws itself is built by the script in issue #91 and put to `.work/in/thclaws-cli`; `tools/SHA256SUMS` has its checksum.

## The three pages, with a HAT

In the emulator so far. The page after the start is **Flow**: the large orb, the question and the answer in large letters, as in `../../bare-metal/claw-pi`. Then the **terminal** with the small orb, and **Debug**, for a developer: the newest order step by step, with its times.

| | |
|---|---|
| the button, short, while it thinks or speaks | quiet for the whole answer |
| the button, short, else | the microphones off or on |
| the button, held for a second | the next page: Flow, terminal, Debug. For three seconds: a restart |
| F1, F2, F3 | the terminal, Flow, Debug |
| typed on Flow, then Enter | an order, also a short one, and also while the microphones are off. Ctrl and the space bar: Thai and back |
| Esc on Flow | quiet, if it thinks or speaks. Else it empties the line |

**Every sentence leaves a line in the log that says what became of it,** never its words: an order; too short; hardly a word in it; it spoke itself; the microphones were off; too many wait. Sounds without a word share one line. Flow shows the reason in Thai for 6 s, as a small note.
**A long talk:** up to 60 s is an order like any other. Longer, and it may not have been meant for the Pi: it waits 15 s for the button. Longer than 3 minutes, and nothing of it goes out.

**A mouse:** an arrow while it moves, gone 3 s later. Left on a name of the menu (below the small orb): that page. Left anywhere on Flow, which has no menu: the terminal. Right: what the button does, short. The wheel does nothing yet,
and herdr does not get the clicks. `term` reads `/dev/input/mice`; which part of the arrow is drawn by whom stands in `src/arrow.h`.

`hat/orb.c` draws both on the cores, `hat/words.h` the letters. `talk` writes what stands there into `/run/talk/words`, for the user of the monitor only, and never into a log.

**Debug** says how the order came and how long the ears took, each request to the model (where to, how large, when the answer began and when it was all there), each tool with what it was given, how the command ended, and when the voice began.
The requests come from `direct`, by way of the keeper (`/run/state/wire`, for `talk` only); times, sizes, and each tool with the first 90 letters of what it was given. In those a word of somebody can stand, as in the order and the answer on this page: for the monitor only, never for the log. With a `door` that begins with `http://` that part is missing: then the computer behind the door knows it. `talk` writes the rows only while somebody looks at the page.

**How large the system may be.** While Linux unpacks it, 206 MB go into some 266 MB (emulator, `earlycon`). The loader keeps a system of up to 128 MB on the card; with voice and ears it is 113 MB.
