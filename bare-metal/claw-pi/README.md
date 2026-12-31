# claw-pi: thClaws OS

Speak to a Raspberry Pi 3 A+ **without Linux**, and an AI agent answers on its monitor. The agent is meant to be [thClaws](https://github.com/thClaws/thClaws) with GLM. Issue #79.

**State.** The agent is a stand-in so far (`tools/stand-in.py`): it plays an agent with two tools, and opens no file. No thClaws and no GLM behind it yet.

- **On the real board** (Raspberry Pi 3 A+, HAT V2.0, 29 December 2026): cable, Wi-Fi of the board and HAT at once, watched for 150 s without a restart, 60 pictures a second. Orders are heard and answered, seen by Nat.
  - Before, it started anew every 30 seconds with the Wi-Fi in it: a wait for the Wi-Fi chip had no end, and nothing else got a turn. Now each such wait has a limit (`../flow-os-pi/patches/72-wifi-waits.patch`). Which of them it was is not known: with the limits the chip starts, and none of them is reached.
  - Not tried there yet: the cable out in the middle of an order, and a start with Wi-Fi only.
- **In the emulator:** all that is written below. The page Debug and the higher bars are in the version that runs on the board; nobody has said yet how they look there.

| | |
|---|---|
| ![The terminal after the start](screens/5-terminal-start.png) | ![An order, its tools and the answer](screens/6-terminal-answer.png) |
| ![The page Flow: it listens](screens/1-listening.png) | ![The page Flow: the newest answer](screens/7-orb-with-lines.png) |

## Four pages, one button

The look is Nat's choice: [design/](design/README.md).

- **Terminal** comes first after the start. Orders scroll up. At its side stand the model and the tools, if the bridge knows them, and the small orb, which moves with the voice.
- **Flow** is the large orb with the newest order only: the question, and the answer in large letters. More than three lines get smaller.
- **Every sentence leaves a line, on both pages, from its first sound on.** Its words come while somebody still speaks: about every 0.4 s the bridge writes down anew all that is there so far (`?so-far=NAME`, kept nowhere), as our ESP32 does it. They are paler as long as they can change; the final text takes their
  place in the same line. What is no order stays as one small line that says why: no words in it, too short, a sound of 2 s or more with hardly a word (`ฟังไม่ออก ลองพูดใกล้ขึ้น`), longer than 20 s, its beginning is missing, muted in the middle, three wait already. Several noises in a row share one line, so they do not push an answer away.
- **While the agent works, the terminal shows what it thinks** (the last 200 letters) **and which tools it calls,** if its command tells that (below). **Its answer grows on both pages from its first letters on,** paler until the command has ended: only what it prints then is final.
- **Debug** is for a developer: the newest order step by step. Which address it went to, how much, what came back and how fast, what the ears made of it, the way to the model and its name, how the command ended, and the last line of its error output.
- **herdr** shows our own agents on all computers: who waits for somebody (`!`), who works (`*`), who is done (`+`) or rests (`.`), and below them the last lines of the first one that may be spoken to. It asks every 2 s, and only while it is open.
  - What the Pi has seen itself it says itself. The rest it asks the bridge for (`GET /trace`), only while this page is there. An older bridge does not know that, and the page says so.
  - The bridge has to be told what it cannot know: `--engine "..."` for the ears, `--way "..."` for the way to the model, `--model NAME`. Without a name of the model all three say that nobody has told it.
  - Behind the command stand its requests and tool calls, if it writes them to its error output, at once, one `claw-trace {JSON}` a line: `tools/claw-glm.py` does. Kinds: `request`, `tool`, `thinking`, `answer`; the same `kind` and `id` again adds to what is known. `tools/stand-in.py --trace` plays one.
  - If the last request was refused because the plan is used up (429 with code 1308 or 1310 of Z.ai), the monitor says so: "โควตาของโมเดลหมดชั่วคราว", not "คำสั่งล้มเหลว (รหัส 1)". And when it works again, in the time of the computer with the bridge: "ใช้ได้อีกครั้ง 15:44 น.". Z.ai says the hour without a time zone; it is UTC+8, as an answer on 29 December 2026 showed (`RESETS` in `tools/bridge.py`).
  - **What looks like a key is `***`,** also in addresses. That is a net, not a proof: a key of an unknown form may slip through. The page is gone after five minutes as all the others, and nothing of it is in a log.
- **A short press of the button on the HAT mutes or listens again. Held for a second, it goes to the next page,** and nothing about muting. Muted, the orb is grey on all of them.
- **One exception: a sentence for an agent in herdr waits for a press** (`ถึง hatcher · กดปุ่มเพื่อส่ง · 9 s`, on both pages). Then the press sends it and does not mute. It only counts if the question has stood there for half a second and is still fresh: whoever wants to mute at that very moment does not send by accident. Nobody presses: it is let go after 15 s, and a line says so.
- Without the HAT there is no button, and the terminal stays.
- **The bars around the orb show a voice and not the room** (`src/bars.h`): each bar learns how loud it is when nobody speaks, and shows only what stands out from that. A quiet voice rises as high as a loud one. `gain` in `flow.txt` is not needed for them. Only the picture changes; what is written down stays unfiltered.
- **As soon as Flow OS is sure that it is a voice, its lines are ten times as long,** bent at the top, so that a loud one still moves; back within 0.3 s after it. A noise stays flat. `voice_bars = 10` in `flow.txt`, 1 to 50, and at once in the shell: `voice_bars 15`.
- **The page after the start** is the terminal, or what `page = flow` in `flow.txt` says (Nat, 29 December 2026: he likes the large orb with the large words). `terminal`, `flow`, `debug`, `herdr`. The button and `page NAME` in the shell turn it as before.
- **The orb moves softly** (`src/calm.h`, Nat at the real board, 29 December 2026): a sound that hits is no jolt, and what has risen sinks slowly. The lines, the light and the swirl inside hang on springs that never swing past their aim. Each line has one height, sharp sides and a short glow at its end (`patches/bars.patch`); before, the end of a line was torn, because each angle in it had a height of its own. Four numbers, in `flow.txt` or at once in the shell, where `feel` alone shows them:

  | | is | before |
  |---|---|---|
  | `feel rise MS`: until nine tenths of the way up are done | 220 | about 115 for the lines and the voice, the flash in one picture |
  | `feel fall MS`: the same on the way down | 800 | about 100 to 250 |
  | `feel high PERCENT`: how long the longest line is | 80 | 100 |
  | `feel flames PERCENT`: how fast they are while an order is on its way, 100 is Flow OS | 60 | 350 |

- **While an order is on its way, the orb is in flames** (`src/fire.h`), those of Flow OS that Ctrl shows, too: they rise within 1.2 s, go out within 1.6, and stay until nothing waits for an answer, also in a silent room. Both orbs have them. The small one gets a fifth smaller meanwhile (`patches/fire.patch`), else the edge of its column cuts them off. No ring turns inside any more (Nat, 29 December 2026). To look at them without an order: `power on`. And without the button: `page flow` in the shell brings the page with the large orb, `page terminal`, `page debug` and `page herdr` the others.

```
Raspberry Pi, Flow OS + src/claw.cpp          a computer in the house
each phrase: the sound     ---- POST ---->    tools/bridge.py: "it is there", at once
"thinking, 12 s"           ---- GET ----->    the speech model writes it down, then the command works, for minutes if it has to
question and answer        <--------------    what became of it
```

thClaws needs an operating system: files, processes, TLS. So it cannot run on the bare Pi, and the Pi is its ear and its monitor.

**[Flow OS](../flow-os-pi) is not copied and not changed.** `./build` joins it with `src/` and `patches/` in `.work/tree`, and with the banner of thClaws (`design/banner.txt`, MIT or Apache-2.0). The patch touches `listen.cpp`, `mic.cpp`, `cores.cpp`, `usb.cpp` and `shell.cpp`, and not the Makefile, `pi.h` or
`main.cpp`; `patches/live.patch` and `patches/chip.patch` do touch some of these. Without a line `send_to = claw ...` in `flow.txt` the image is Flow OS as always.

## A keyboard

For a USB hub with a keyboard on it, also beside a network adapter (Nat, 29 December 2026). **In the emulator** so far.

| Key | |
|---|---|
| letters, Enter | a line is an order, just as a sentence is: the same line of those that wait, the same limits, also while the microphones are muted. "หยุด" stops here, too |
| Ctrl and the space bar | Thai (Kedmanee) and back; `ไทย` or `EN` stands at the end of the line |
| Tab, F1 to F4 | the next page; terminal, flow, debug, herdr |
| Esc | hushes the voice, like the button. If it is silent: empties the line |
| F9 | the shell of Flow OS, and back |

What Flow OS had on `v`, `h`, `s`, the space bar, `+`, `-`, `` ` `` and Ctrl is for typing here. A typed line does not go through any ears, so two letters are an order as well. With an adapter the Pi has a second address: the bridge needs both, `--only` twice.

## A mouse

An arrow while it moves, gone 3 s later.

| | |
|---|---|
| left, on a name of the menu | that page |
| left, on the large orb | back to the terminal: there is no menu there |
| left, on the words about the button, below the small orb | what the button of the HAT does |
| right | quiet, if an answer is heard or on its way; else the microphones off or on |
| wheel, on the terminal | older turns. Something new, or a minute, and it is back at the newest |

In the emulator. **Behind a fast hub, on the real board (29 December 2026, a Pi 3 A+):** 99.7 % of the questions to mouse and keyboard were lost, because each step went out
two microframes (0.25 ms) too late and the hub had dropped the answer. With `../flow-os-pi/patches/96-usb-split-in-time.patch` it is 0.1 %, and the network adapter at the same hub
loses nothing (#160). A person has not moved the mouse with it yet. `/state` counts it: `usb_split` = begun, data, nothing new, not ready, ACK, else, given up (this one stays near 0),
least time left; `usb_when`, `usb_every` and `usb_frames` stand in `patches/95-usb-frames.patch`.

## 30 pictures a second when nobody is there

60 pictures a second keep three cores busy for nine tenths of the time: 74 degrees on the real board, with nobody in the room. So (`src/rest.h`, the pages with the large or the small orb):

- **After a minute** without a voice, a key, the mouse, the button, an order or an answer: 30. With the next one of these 60 again, at once. A fan or music alone is not a voice.
- **Above 80 degrees** always 30, whatever happens, until it is below 75.
- The log says each change once, with the temperature.

How much cooler it gets is **not measured yet**: the emulator has no heat.

## The graphics chip draws the large orb

**Not run on a real board yet. It starts off**, and until somebody says `chip on` nothing is different (issue #199).

Three cores draw the large orb, and that keeps a Pi 3 A+ hot. Its graphics chip (VideoCore IV) can draw the same picture, without Linux and without Mesa on the Pi. Core 1 gives it the numbers of a picture, the chip draws it at 768x432 or smaller, and the display hardware
enlarges it and lays the words over it in full size. Cores 2 and 3 are free then.

```
chip            how it goes: off, the chip draws, or the step and the reason why the cores draw
chip on         power, lists, pictures in all three sizes compared with the picture as it is defined, times, a layer. Only if all of it is right the chip draws
chip off        the cores again, with the next picture
chip try        for the first time on a board: each step is said before it is done, also in the log. If the Pi stops, the last line says where. Some minutes, 20 s of them on the monitor
chip try hang   and at the end a list that waits for ever: does the power switch bring the chip back? It also says whether that was a reset
```

- **The cores draw as always** with a pointer, the console, a test bar, somebody in a browser, "core 0 stands still", and on the pages with the small orb.
- **If it gets stuck** (40 ms, or an error bit) the cores make this very picture from the same numbers. Core 0 switches the power off and on, tests all of it again and gives it back. The third time in ten minutes it stays with the cores until `chip on`.
- **Too slow** (more than 13 ms three times in two seconds): a smaller size, 640x360 or 480x270. It never gets larger again by itself.
- **The firmware says yes and shows nothing:** once a second core 1 looks at the list of the display hardware. If our picture is not in it, the cores draw.
- No register of the chip is touched before the firmware says that its power is on. The emulated Pi says nothing, so `chip on` ends there with one line. A Pi 4 has another chip: there the cores draw.
- It takes about 12 MB, at the first `chip on` and for ever, and only if 32 MB stay free.
- **The words come first:** the orb of the chip lies over the picture of the cores, so it waits until all words are in the layer above it. The cores write them in the time they have left.
- A monitor that is not 16:9 gets the picture of the cores.

`src/orb3d.c` has the lists and numbers, `src/v3d-run.c` the registers and the state, `src/chip.cpp` the Pi, `patches/chip.patch` the places where it goes into Flow OS. `just claw-pi chip` runs lists, words and driver on a chip made of memory, but not the part for the Pi: what `src/chip.cpp` does with caches, addresses, power and layers was only read there. `just claw-pi shader` makes the words
again (`src/orb3d-code.h`). Whose what is: [LICENCES.md](LICENCES.md).

## Ears of its own

`ears = own` in `flow.txt`: the model on the card (`ears.bin`, and `words.bin` if it is there) writes down what is said, and **no sound leaves the Pi, only words** (#155, step 3). The default is `ears = bridge`.

**The words come while somebody still speaks,** as with the bridge: the Pi writes down the whole sentence so far, again and again. After each time it waits for 0.6 s, or for one and a half times as long as
that took, so its ears work for two fifths of the time at most. As soon as a sentence is over, a draft that still runs is given up. In the emulator: three times in a sentence of 5.6 s, five times
in a talk of 26 s, and the final words were not later than without. Not yet measured on the real board.

- A sentence gets its words while it waits in the line, one after the other, and the network goes on meanwhile. The pieces of a long talk are joined on the Pi.
- The words go to `POST /v1/orders?phrase=NAME` as text. All that comes after that is as before: names, "หยุด", too short, the button for a long talk, herdr. So the ears of the bridge have nothing to do; the bridge itself still has.
- While somebody speaks there are no words yet: they come when the sentence is over.
- No such file, or one of no use: the bridge writes it down, and the log says so.
- **In the emulator** 5.6 s of sound took 1.5 s. **On the real board (black, 29 December 2026): 5.0 s are written down in 288 ms, 7.2 s in 400 ms, hot and with the orb moving, and the words are those of the emulator.**

## Who can give orders, and what they can do

**Everything that is said near the Pi is an order, whoever says it:** a guest, a phone call, a television. It listens from the start, without a wake word (Nat, 29 December 2026). So the limits of the agent, below, count.

- **One press of the button on the ReSpeaker HAT mutes, the next one listens again.** Muted, all sound is thrown away at once, also a sentence that is only half said. What was said before and waits still runs.
- `ฟังอยู่` or `ปิดเสียงอยู่` stands on the monitor, and the lights of the HAT are green or red. Without the HAT, with a USB microphone, there is no button.
- A second of silence ends an order.
- **Longer than the 20 s that the Pi can keep** (#144): it cuts at the quietest moment, each piece goes to the bridge at once, also while an order runs, and the bridge joins them. The monitor shows how it begins and what was said last; the agent gets all of it.
  - Up to 60 s (`--long` of the bridge): an order like any other. Longer: it may not have been meant for the Pi, so it waits 15 s for the button.
  - Longer than 3 minutes, a piece that does not arrive, or a press in the middle: nothing of it is sent, and the monitor says so once.
  - The pieces have a path of their own, `/v1/audio/pieces`. An older bridge says no to it; at the path of an order it would take each piece for one. So the bridge has to be as new as the Pi.
- Whoever speaks already when it begins to listen is asked to say it again: without its beginning an order may say the opposite. That is so after the button, and while the HAT gets ready, about 1.4 s, or 3.4 s after a USB microphone was pulled out. As long as the monitor says `ไมค์ยังไม่พร้อม`, nothing is heard.
- A stray word is no order: fewer than 6 letters, or a single English word (`--least`). A few short ones count all the same (`--short`): พอแล้ว, ทำต่อ, ต่อไป, อีกครั้ง, continue, again, also with ครับ, ค่ะ or "please".
- **"หยุด" or "ยกเลิก" (also "stop", "cancel") ends the order that runs, at once,** and all that was said before it and still waits. It has to be the only word, also several times or with ครับ, ค่ะ, "please": "หยุดเพลงนี้" is an order as any other. The words: `--stop`.
  - The Pi sends each phrase that waits to the bridge at once, only to hear whether it is that word. So it also works when three wait already. It comes a second of silence after the word, plus the time of the speech model.
  - Nothing that the command has started goes on running, also not what has left its group or lost its parent. On a Mac one that has done both before the end is not found.
  - It works only while the Pi listens. **Muted, nobody hears it.** If the bridge cannot be reached, the word goes there as soon as it can.
  - What the agent has done until then stays done.

**An order never runs twice.** Each has a name of its own. Once all of it has left the Pi it never goes out again: the Pi only asks what became of it, and the bridge runs a name once. If the bridge begins anew meanwhile, the order is lost, and the monitor says so.

- The bridge takes phrases from the addresses in `--only` and hangs up on everybody else. An address is no proof: whoever takes that of the Pi in the home network can give orders.
- The command never goes through a shell. It runs in an empty folder of its own, one at a time, and when its time is over it ends, with what it has started, also when the bridge ends. **That folder is no cage:** the command has all rights of the user who
  runs the bridge.
- **A real agent needs a real cage:** a user of its own or a sandbox, no shell, no place to write, no network but its model. **What an agent promises about its own tools is no protection:**
  thClaws 0.9.4 with `--allowed-tools` ran Bash and wrote files all the same (29 December 2026, on m5). `tools/claw-glm.py` is such a cage for a Mac, held by macOS and not by thClaws, and `test/fence.py` tries the ways out of it.
- The way from the Pi to the bridge is not encrypted. Only for a network where you trust everybody.
- The log has times and lengths, never a question or an answer. Nothing is stored here: the last 8 orders are in the memory of the bridge for ten minutes, the last ones on the monitor for five. What a real agent keeps, or sends to its model, is another matter.

## A word to one of our own agents, over herdr

`tools/herdr_view.py serve` runs beside the bridge, and `--herdr SOCKET` tells the bridge where. Then the Pi can ask who works on which of our computers, and a sentence that **begins with the name** of an agent is for that one and not for thClaws: "hatcher งานถึงไหนแล้ว".

- **It goes out only after a press of the button on the HAT,** within 15 s. The monitor shows for whom it is and what it would get. No press, "ไม่ส่ง" or "ยกเลิก": nothing goes out. These agents can do everything on their computers, and anybody in the room can say a name.
- The agent gets it with a mark: it came from the Pi, sent by the button, and nobody knows who has spoken. It answers with one command, and the answer comes onto the monitor. If it does not, the last thing in its pane is taken. After 120 s the monitor waits no
  longer; a later answer stands on the page.
- Only names in `--talk` can be addressed, and only of those the last lines can be seen. Of all others: name, state, computer, repository. Keys and addresses of the home network are `***`.
- **Names are heard, not read.** Our ears wrote "hatcher" as แฮชเชอร์, แฮชเชอ, แพทย์เชอร์ and ฮาเชอร์ (with a made-up voice): `--talk` takes such forms. A letter may be wrong in the first form and in the name itself, in the others none.
- It is a program of its own because "หยุด" ends everything that the bridge has started, and because the program that hears a room is not to be the one that can write to agents.
- What an agent gets stands in its own history, as everything that one writes to it.

## Use

The speech model first, then the bridge. `MODEL` comes from [../flow-os-pi/tools/ears](../flow-os-pi/tools/ears):

```
../flow-os-pi/tools/speech/start.sh ears=cpu:MODEL --listen unix:/a/folder/ears.sock
tools/bridge.py --ears ears=unix:/a/folder/ears.sock --command "tools/stand-in.py --stream" --stream --only ADDRESS-OF-THE-PI --lan
```

**`--stream`:** the command writes an event as JSON in each line, and the monitor shows its tools while it works, then the tokens. The forms are those of `--output-format stream-json`. **thClaws 0.9.4 does not do it,** although it has this option (tried on m5 with GLM, 29 December 2026): it writes what it thinks in dim letters and then the answer. The bridge sees that no event comes, takes out what is dim and all other codes, and shows the answer, without tools and tokens. What it thinks is not shown, kept or logged. Without `--stream` only the answer counts. `--model` and `--tools` say what stands at the side of the terminal from the start; what is not known is left out.

It prints the line for `flow.txt` on the card. The command gets the question on its standard input, or in the place of the word `{}`; there other users of the computer can read it with `ps`.

## The answer is heard

| `voice =` in `flow.txt` | who speaks | what the bridge needs |
|---|---|---|
| `off` | nobody | |
| `jack`, also without that line | the Pi, at its 3.5 mm socket: headphones, or a loudspeaker with an amplifier | `--voice edge` or `--voice vachana` |
| `hat` | the Pi, at the loudspeaker socket of the ReSpeaker HAT V2.0 | the same |
| `home` | a loudspeaker of the home | `--home COMMAND` |

- **It speaks while the answer is still being written** (`jack`, `hat`). As soon as the model has written a sentence, that one goes to the voice, and the next is made while it plays. Real thClaws with GLM-5.4 and Edge on a Mac, eight questions: the first sound comes 6.8 s after the question in the middle and 10.3 at worst, where it was 10.5 and 17.5; counted from the first letters of the answer, 2.7 s instead of 8.1. The rest is the model, which thinks before it writes. On black, with a stand-in that writes a sentence every 2 s, and three runs each: Edge 3.0 to 4.1 s instead of 8.9 to 11.0, Vachana 3.4 to 3.5 instead of 9.8 to 9.9. A piece ends with a line, or at a space before a new thought (แต่, เพราะ, ซึ่ง ...), and never between a number and its unit or a key and its name. Nor does it end where a secret would be hidden only together with what stands before it. If another voice has to take over in the middle, the monitor names that one from then on.
  - The model turns to something else, a tool for example, or writes nothing for 8 s: the speech ends for a while, and the Pi hears again. What is left is said when it is there, and nothing twice. What the model says before it looks into a file can be heard, too, if it is a whole sentence.
  - The answer breaks off: `พูดไม่จบ: คำตอบขาดกลางทาง`. A press ends all of it, also what is just being made.
  - An agent that writes everything at once is heard sooner as well: its first sentence does not wait for the voice of the others.
- **The Pi does not answer itself:** while it speaks, also between two sentences, and 0.2 s longer (0.5 with `home`), nothing that the microphones hear counts; 2 s longer while the model uses a tool in the middle of its answer. The lights of the HAT are red then, and the monitor says `กำลังพูด`. So "หยุด" does not work meanwhile.
- **Whoever answers it at once is heard:** from 0.3 to 0.4 s after its last word on, in the emulator, with the echo of a room that is 60 dB softer after 0.4 s. Until 29 December it took 1.4 s, and with a voice of Edge 0.25 s more, for the silence at its end: a quick answer was "without its beginning". Whoever begins while it still speaks is asked to say it again. About 3 % of those who begin so are not noticed, when it starts to listen just between two of their words (`src/half.h`).
- **Its own words are no order** (with `ears = own`; `src/ownwords.h`, #92): a sentence that begins within a second of its last word (0.5 s, and the sound that is kept before the first word) and is the end of what it has just said, a third of the letters
  wrong at most, is its own voice in the room. The page says so, and nothing goes out. The log says of each sentence soon after an answer how many ms after its voice it began. In the emulator.
- **A press of the button means quiet for the whole answer** (`jack`, `hat`), and never mutes: before its first sound, in the middle, in the gaps, and while the agent still works on an order whose words are known. The answer stands on the monitor all the same. For 2 s after that, and after the last word, a press does nothing: it came too late, and was not meant to mute. Other code does the same with `claw_quiet()`. With `home` it mutes, as always: the Pi cannot stop another loudspeaker.
- Key S switches it off and on; in the shell `voice off`, `voice jack`, `voice home`. That lasts until the next start. `hat` instead of `jack`, or back, only works in `flow.txt`.
- **The loudspeaker at the HAT** gets 1 V at most, or 1.9 V in an image built with `HAT_LIMIT=-6.5`, as on Nat's board: a limit in the sound chip that no setting changes, for a loudspeaker with 4 ohm at an amplifier that wants 6.4 (../flow-os-pi/README.md). **On the real board** Nat heard two answers there on 29 December 2026, spoken by Edge: the first sound came 2.2 and 3.6 s after the question. The two microphones sit a few centimetres beside it.
- **It lets somebody finish** who is in the middle of a sentence, for 8 s at most: that sentence is an order, and the answer is said right after it. A sound of which no words come gets 2 s. Whoever still speaks after that is no order, and the monitor says so.
- **Only the newest answer is said,** a minute of it at most, and never what an agent thinks or why an order failed. An answer gives way to a newer answer only, not to an order that fails or has no words.
- **An answer that is not heard says why,** in the log (`claw: order 5: its answer is not heard: there is a newer one`) and below it on the monitor (`ไม่ได้พูด: ...`). One that is heard has a line, too: `claw: order 1: its first sound after 7.0 s, 2.1 s after the answer. It let somebody speak for 2.0 s`.
- **What is spoken stands on the monitor, on both pages:** `กำลังพูด 2.1 / 4.4 s · Vachana (ในบ้าน) → 3.5 mm` with a bar, then `พูดจบแล้ว`, or `ไม่มีเสียง:` and why. The Pi cannot know whether a loudspeaker is plugged in. Page Debug names the voice, the time until its sound came, and its length.

**Which voice:** an option of the bridge. First, once: `tools/voices.sh` (into `~/.local/share/claw-voices`, or say where; `--voices FOLDER`).

| | who speaks | the text of the answer | on the monitor |
|---|---|---|---|
| `--voice edge` | `th-TH-NiwatNeural` of Microsoft Edge; no sound after 2.5 s, or another fault: Vachana, also in the middle of an answer | **goes to Microsoft**, over the internet | `Edge Niwat (ผ่าน Microsoft)` |
| `--voice vachana` | `th_f_1` of [VachanaTTS](https://huggingface.co/VIZINTZOR/VachanaTTS) (VITS, Thai, on the processor alone) | stays on this computer | `Vachana (ในบ้าน)` |
| `--voice off`, or nothing | nobody | goes nowhere | `ไม่มีเสียง: bridge เปิดไว้โดยไม่มีเสียงพูด` |
| `--voice "NAME=COMMAND"` | your own: text on its standard input, WAV with 16 bits on its standard output, best 48000 Hz | your business | `NAME` |

**Louder: `--loud DB`,** 0 to 15, for a small loudspeaker. 0, or nothing: the voice as it comes. It makes the soft parts louder, not the loudest: below 180 Hz goes away, then DB more, and a limiter keeps the top. It needs `ffmpeg`, about 40 ms for a sentence. Each sentence
gets the same, so the level does not jump between them. Two sentences of Edge Niwat, measured (LUFS; the highest sample in dB):

| `--loud` | first sentence | second |
|---|---|---|
| 0 | -21.4, top -4.5 | -21.6, top -3.8 |
| 3 | -19.2, top -0.4 | -19.7, top -1.0 |
| 6 | -16.6, top -0.4 | -17.0, top -0.4 |
| 9 | -14.9, top -0.4 | -14.8, top -0.4 |
| 12 | -13.6, top -0.4 | -12.8, top -0.4 |
| 15 | -12.5, top -0.4 | -11.2, top -0.4 |

**The average power in the loudspeaker rises four to five times with 9,** and eight to eleven times with 15 (measured with these two sentences). The limit in the sound chip of the HAT stays what it is: 949 mV.

- Several `--voice`: if one fails, or needs more than 3 s for the first sentence and 7 for another, the next one is asked, and it goes on with all that is left of this answer. One process of each always waits with everything loaded: 0.4 to 0.6 GB for Vachana, 0.05 GB for Edge.
- **What goes to Microsoft** is the text of an answer, and only when a Pi asks for its sound. Never the question. Links and paths are taken out first, and what looks like a key: a net, not a proof. What an agent in herdr replies, its name and its state never go there, also not if Vachana fails: only what the model of `--command` says does. With
  `voice = off` or `home` the Pi does not ask, and nothing goes out.
- The text goes to no log.
- On black, 29 December 2026: Edge, waiting loaded, a sentence of 6 s after 0.6 to 2.4 s, seven of seven. Longer answers go there in pieces: 24 s of speech after 3 to 4 s, 74 s after 5 to 6.5 s, eight of eight (with the start of the program). Vachana: 5 s of speech after 1.1 s, 60 s after 6 s, and 3 s more if it is not loaded yet.
- **Licences:** the card of the model of Vachana says MIT for the voices, and its Python package `vachanatts` names none. **Whose voice `th_f_1` is, or whether it is a real person's, is written nowhere we have looked.** So neither is in this repository. `edge-tts` is LGPL-3.0; it speaks to a service of
  Microsoft that is made for the browser Edge, without a key and without a promise.

**`--home COMMAND`** lets a loudspeaker say the text, for example `--home tools/claw-say.py` (below) or `--home "MY-SAY {}"`: `{}` is the place for it, and without `{}` it comes on the standard input. If the command prints a number, that is for how many seconds the speech still goes on after the
command has ended (`0`: it is over); without one the bridge guesses from the length. So long the Pi does not listen. **Not with `ssh` and `{}`:** a shell over there would read the text as a command, so the bridge refuses that. `--home "ssh THERE claw-say-stdin"`
with the text on the standard input is fine.

## Over the network, without a card of its own

```
echo "send_to = claw http://ADDRESS:6416" > .work/flow/net.txt         the computer with the bridge. This file is not in git
just claw-pi build net small                                          .work/flow/out/flow-net-small.img, 2.2 MB, one file for ../net-boot-pi
EARS=MODEL test/loader.py                                             in the emulator, with 10.0.3.2 as the address
```

- **The address of the bridge is in the image,** so there is one image for each bridge, and one with a real address never goes into git. The name and the password of the Wi-Fi come from `boot.txt` on the card of the loader.
- **It has no speech model in it.** The bridge writes down what was said, and the Pi would not use its own.
- The cable comes first. If it goes out, the next question goes over Wi-Fi, and the other way round. The bridge has to know both addresses: `--only` twice.

**Restart and factory reset over the network,** if the loader has started it: `../net-boot-pi/tools/remote.py ADDRESS status | reboot | factory-reset`, signed with the loader's key
([how](../net-boot-pi/README.md#orders-over-the-network)). `src/door-flow.cpp` and `patches/door.patch` are the hook, the rest comes from `../net-boot-pi/src`. Of the card in the socket only the loader's mark
"forgotten" gets written. In the emulator only.
`test/doors.py` proves both ways in on one Pi, ssh and the signed packets: after the start, a reboot, a factory reset, and an order with a wrong key.

## What fits

| | |
|---|---|
| time | the ears have 25 s, the command 300 s (`--limit`). The Pi asks every 0.7 s |
| length | an answer of 480 letters or 1590 bytes, a question of 160. A longer one ends with `…` |
| at once | one order runs, three more wait, in the order in which they were said. The monitor shows how many wait, and says so if one was not taken |
| on the monitor | the terminal: as many of the last five orders as there is room for, 12 lines of an answer. Flow: the newest one. After five minutes they are gone |
| tools | the last six of an order on the terminal, the last four on the page Flow |

Flow OS without the patch can use the bridge, too, as `send_to = NAME http://ADDRESS:6416` with any name but `claw` (`--name NAME`): it listens all the time, waits 30 s at most, and shows "question → answer" for 20 s.

## Look at it from a browser, and speak to it from there

![The terminal as the other side sees it: 1280x720, H.264 made by the Pi](screens/8-in-a-browser.png)

With `webrtc = on` in `flow.txt` a browser in the same network shows the monitor of the Pi, plays what its microphones hear and what the Pi says, and can take the place of the microphones: **directly**, with WebRTC (`src/live.cpp`, and the core in
[../rtc-pi](../rtc-pi)). Off by default. #105.

- **On the real board** (29 December 2026, Chrome 160 on a Mac, cable, the terminal): 1280x720 with 15 pictures a second, none lost, 2 ms there and back, 287 kbit/s. The Pi needs 19.8 ms for one, at most 44.6, and its own monitor stays at 60; halved,
  as it was before, 6.1 and 15.2. A made-up voice in the browser became an order, and the answer of thClaws stood on the monitor after 4.9 s, and after 7.3 s when it read a file first. What the Pi says came into the browser, too: an answer of 22 s without a gap, still as on a telephone; and whoever spoke into the browser meanwhile gave no order. Not tried there: the large orb, G.722, another browser, a real voice, hours.
- **In the emulator** all that is written below, with aiortc in the place of a browser (`prove browser`, `test/looks.py`).

```
tools/rtc_door.py                                     beside the bridge, on 127.0.0.1:8906
tailscale serve --bg --https=8906 http://127.0.0.1:8906       the page, for who is in the tailnet; never "funnel". With /?look the monitor comes without a press
tools/bridge.py ... --rtc $XDG_RUNTIME_DIR/claw-pi/rtc.sock
```

- **Whoever opens that page sees the monitor and hears the room.** So the monitor says `มีคนดูจออยู่` or `● LIVE` as long as somebody looks, and muted with the button of the HAT nothing is heard there either: the Pi sends silence.
- **Nobody can come into the Pi with it.** It opens no page: it asks its bridge again and again whether somebody wants to look (`GET /rtc`), and says how to be found. Only a browser that got this answer knows the password for this one connection, and it has to
  have the key of the offer. One at a time: who comes later takes the place.
- **"พูดใส่ Pi" on the page:** until it is switched off, the sound of the browser takes the place of what the HAT hears, and the monitor says `ฟังจากเบราว์เซอร์`. Everything behind that is as always: words while one speaks, orders, "หยุด". Muted is muted for the
  browser, too, and a sentence for an agent in herdr still needs the press of the button here. If nothing comes from the browser for 5 s, the HAT has the word again.
- **The sound is G.722 both ways,** 16000 samples a second, if the browser has it (Chrome and Safari do), else as on a telephone. Our ears do not mind the telephone: five sentences (Common Voice), 98 % of the letters right, as with the full sound. Whoever listens to the Pi does.
- **What the Pi plays at its 3.5 mm socket is heard in the browser,** also when nothing is plugged in there.
- **A page with letters goes out in full size,** 1280x720: it hardly moves, and core 3 takes it from the finished page in fast memory. **The large orb is halved,** 640x360, while it is drawn. Core 3 makes H.264 of both, up to 15 a second, core 0 sends it. The monitor comes first: if the encoder is not done, the next picture is
  left out.
- Once a second the Pi says over the data channel how it goes: pictures a second, degrees, the time for a picture.

## The answer from a loudspeaker of the house

`tools/claw-say.py` lets a voice satellite of Home Assistant say something, for example the board with microphone and loudspeaker that stands in the room already (#92, `voice = home`). `echo TEXT | claw-say.py`; `--find` and `--check` make no sound.

**Tried against a false Home Assistant only** (`test/say.py`): nobody has given it a token yet. It needs one that the owner of the house makes and puts into a file (`--help` says how), sends it only to that one address over https, says at most 400 letters at a time, and
60 times an hour.

## When core 0 stands still

Network, microphone, shell and the loader's watchdog all hang on core 0. If one task there does not let the others have their turn for 3 s, core 1 still draws the picture and says so (`src/still.cpp`, #79):

- **A red band at the bottom of the monitor,** while it lasts: for how long, the task, the address and who has called it, the version and the last two lines of the log. The name of the Wi-Fi is taken out, addresses in the network are not.
- **If it goes on,** the band goes away, and one line is in the log.
- **If the watchdog starts the Pi anew,** the next start says the same in the log and for a minute in a brown band. That needs memory that outlives the restart: it does, in the emulator and on the real board (29 December 2026, `stand 40`: the task and all callers were right).

Try it: `stand 9` in the shell, or `stand 9 deaf` without interrupts. More than 12 s and the loader's watchdog starts the Pi again. What an address means says the program of the same build. Which one that is, says the version, there, in the log and in `state`: `v26.12.28-alpha.1522+377cc63` is commit 377cc63, with `.x` behind it there was more than that commit:
`aarch64-none-elf-addr2line -f -C -e kernel8.elf 0x8f0cc` (`.work/flow/kernel/3/` for the card, `.work/flow/net-small/` for the network).

## Less noise before the ears

`src/quiet.h` turns down the fan or the air conditioner in a sentence before it goes to the bridge. `quiet = off` in `flow.txt` leaves the sound as it is; in the shell `quiet off` and `quiet on`, from the next sentence on. The log says for each sentence how long it took (#93). It learns the room from the 400 ms before the voice, which belong to each sentence anyway, and works along with the
sentence, so nobody waits for it. No gain can do that: it lifts voice and noise together.

What our ears (openthai i7 on black) made of five recorded sentences (Common Voice, CC0) beside made-up noise at -44 dBFS, 15 sentences for each number, letters right:

| Voice against the noise | a fan: before | after | hiss: before | after |
|---|---|---|---|---|
| as loud | 53 % | 61 % | 67 % | 73 % |
| 3 dB louder | 63 % | 73 % | 73 % | 87 % |
| 6 dB louder | 73 % | 83 % | 83 % | 93 % |
| 12 dB louder | 90 % | 93 % | 93 % | 94 % |

In the mean 74 to 82 %. Measured on a Mac, 29 December 2026, not on a board and with nobody's voice in a real room. `test/quiet.cpp`: a sentence without noise stays as it is, and whoever speaks from the first moment on is not taken for the room.

**A sentence without words: too faint, or no voice at all?** The log says it in numbers, never in words: `claw: order 5: 5.2 s of sound, -38 dB, loudest -25, the room -47`. In dB below the loudest there is, as the microphones heard it, before the noise is turned down. The room is the quietest 0.4 s in the sentence. The ears need the voice about 12 dB above the room; the first number has the pauses in it, too.

## What was tried

```
just claw-pi test                       the bridge on this computer, with false ears: 68 tests. test/bars.sh: the bars, for a voice from -50 to -2 dB, and half sentences
just claw-pi build                      the image, .work/flow/out/
just claw-pi prove                      more than thirty emulated Pis, three at a time, ten minutes; for "cable" first: build net small. EARS=MODEL in front of it
```

`prove`, on white, 29 December 2026, **in the emulator**: a Pi 3 A+ on its Wi-Fi, with the microphones of a ReSpeaker HAT and a recorded Thai sentence: `../../esp32/thai-stt-esp32/test/speech/3.wav`, from [Common Voice](https://commonvoice.mozilla.org) 22, CC0. The orb's colour is measured in both states, and with the states exchanged on purpose all four checks failed.

- `talk`: nobody has pressed anything. Question, thinking, answer; a very long answer; earlier turns above. The orb goes on moving. No word in the logs.
- `mute`: a press in the middle of a sentence, a sentence while it is muted, the next press, and a press while somebody speaks for 26 s.
- `long`: 40 s without a pause are one order; the next long one while the agent works; 80 s wait for the button; after 3 minutes it says that nothing is sent.
- `line`: two sentences while the agent thinks wait and get their answers one after the other. What is no order leaves a line that says why.
- `bridge`: not there yet; gone while the agent thinks; back without knowing the order; an agent that never ends.
- `network`: the Wi-Fi goes away while the agent thinks and comes back: the same answer comes, and the order has run once.
- `full`: one order runs, three wait, and the next one is not taken. The monitor says so.
- `cable`: a network adapter, the Wi-Fi chip of the board and the HAT at once. The cable goes out in the middle of a sentence, and again while the agent thinks: both orders get their answer, over Wi-Fi. Without Wi-Fi it is the cable again.
- `plain`: without the line for claw it is Flow OS as always.
- `look`: all pictures of the drawing, the button held and pressed, grey on both pages. The emulator needed 5 ms for a picture with the terminal and 13 ms for one with the large orb, both at 30 a second on a busy computer: the terminal is the lighter page. A real board has not been measured.
- `look` also says `chip on` and `chip try`: the emulator has no graphics chip, so both end at the power, before any register, and the cores draw as before (30 December 2026). `test/chip.sh`: lists, words and driver on a chip made of memory. Neither says how fast a real one is, or whether the firmware takes the layers.
- `pages`: tools, a list, no tools, a very long answer, on the terminal and on Flow.
- `small`: a monitor with 640x480. The banner has no room there and is left out.
- `stop`: "หยุด" while nothing runs; while a command with three children runs, two of them on their own; and past a full line. No child is left, none of those that waited has run, and the next order gets its answer. **There is no recording of the word here: false ears hear it in each short sound.** How well the speech model hears a real "หยุด" is not known.
- `hat`: `voice = hat`: four sentences at the loudspeaker of the emulated HAT, each sample at its place and at most 949 mV, as loud as a voice can be; muted before, after and after a press; what somebody says meanwhile is no order.
- `speaks`: a voice that is a tone: all its samples come out of the emulated 3.5 mm socket, each at its place. A sentence meanwhile is no order, the next one is. A bridge without a voice; `voice off`. **No loudspeaker was there, and no real board has done it.**
- `browser`: the monitor in both sizes against what arrives; muted; two browsers after each other that speak, the clock of the second one far away from that of the first: until 29 December that one was never heard, on the real board every second time; a tone of 6000 Hz from the socket; a browser without G.722; ten more in a row; somebody who speaks into it while the Pi speaks.
- `echo`: what the loudspeaker says goes into the microphones, and the voice is a recorded sentence. No order out of its own words, neither in a pause between two sentences nor while a tool runs; somebody who speaks 3 s into a long pause is heard. With the echo of a room: who answers 0.5 s after the last word is heard, who begins before it is asked to say it again. `AFTER=".2 .3 .5"`: only from when on.
- `aloud`: somebody speaks just when an answer is ready, and that order fails: the answer is said all the same. Somebody who does not stop: it waits 8 s, and 2 s if no words come of it. Two answers get ready while a third is said: only the newer one is heard, and the log says why; if the newer order fails, the older answer is.
- `early`: an agent that writes four sentences, 3 s each, and a voice that is a tone of 2 s for each. The first tone comes before the answer is complete; four tones, no crack at the gaps; a sentence that somebody says into a gap is no order. A press in the middle: nothing more is made or heard, though the answer is written to its end. An agent that breaks off. One that is silent for 22 s: the Pi hears meanwhile, and the last sentence comes when it is written.
- `button`: a press at every moment of an answer: before its first sound, twice, in the middle, in a gap, while the agent thinks, just after the last word.
- `hush`: a press while it speaks for 20 s: quiet, without a crack, not muted, and it hears the next sentence.
- `home`: the command gets each answer once, and for the seconds that it says the Pi hears nothing.
- `thinks`: an agent that writes as thClaws 0.9.4 did.
- `debug`: the third page after an order, while one works, for a command that fails with a key in its error output, and without a bridge. The bridge is asked for a trace only while the page is there.
- `test/fire.sh`, on this computer: `flow.c` with `patches/fire.patch` draws the same as without it, to the last pixel, in 360 pictures of three sizes, and how much less time it takes.
- `turns`: the flames around both orbs, eight pictures of them while the agent works and the room is silent, one answered while another waits, and none left at the end; and how long a picture takes with them.
- `starts`: why it started, in the log (`started by: ...`) and in `state` as `started`: `power`, `order: reboot, after 7 s`, or `watchdog, or an order that left no note`. The chip tells power from a reset, through the firmware (tag `0x00040011`); an order leaves a note in the memory at 0x623C0, for one start. **No board of ours has shown yet what its chip answers.** The usual emulator does not answer (`unknown: no note`); that of `../hatcher-os` does: `RPI_FLOW_TOOLS=hatcher-os-tools:... ./prove starts`.
- `herdr`: the page with a false herdr; nobody asks herdr while the page is closed; a sentence for an agent waits, the press sends it without muting, its answer comes back; without a press nothing goes out; after that the button mutes again.
- `sound`: what the bridge gets against the file that was played into the HAT (48000 Hz, two channels), in pieces of 0.1 s, while the bridge is asked for the words so far. Three sentences, one of them 11 s long. The comparison was tried on spoiled sound: 10 ms missing or twice, 0.1 s silent, a byte shifted, every second sample missing: it finds each of them. It says nothing about the microphones of a real board. Then a tone of 330 Hz, quiet and ten times as loud: `noise` in `state` names it and both levels, and forgets it when it is over. And the three numbers in the log are those of the sound.
- `ssh`: the shell over the network answers, twice.
- `still`: core 0 stands still for 9 s, with interrupts and without: the band is there and goes away again; then for ever, and the chip starts anew: the next start names the task and, by the addresses, the chain from the clock over `stand` to the shell.
- `live`: the words while somebody speaks, and an agent that tells what it thinks and calls, on all three pages.
- `own`: `ears = own`, and a bridge that has no ears at all: a sentence and a talk of 26 s get their answers, words stand there while somebody still speaks, and no sound has gone out.
- `keys`: a keyboard and a network adapter behind one hub: pages, a typed order while it is muted, Thai (what reaches the agent is compared letter by letter), Esc while it speaks, F9.
- `clock`, `reset`, `calls`: the Wi-Fi chip gets stuck in its clock, in a reset, or calls without end (`bcm43455.stuck` of our QEMU). The cable, the HAT and the picture go on, orders are answered, and the log names the place. Without the patch it started anew 17 times in 252 s.

`test/bars.sh`, the same day, a calculation with a recorded sentence and a fan that is made of numbers:

- Bars, of 255, in the middle of all moments with a voice: 125 to 192 for a voice from -50 to -2 dB, also only 10 dB above the fan. Never cut off. The fan alone: 0. Without `src/bars.h` the fan alone stood at up to 189, and a loud voice at the end for 92 % of the time. When the fan gets 15 dB louder, the bars
- Once it is known to be a voice (the lines, of 100): the longest one goes from 34 to 94 at -45 dB, from 43 to 97 at -35 dB, from 47 to 98 at -25 dB, and all of them together become 3.5 to 4 times as long. A short line gets ten times as long, a long one cannot. The fan alone: 1.
- A sentence cut by the button at 219 moments: none goes out as a whole one. The rule before (`the voice is there at once`) let 12 pass, when the button came between two words; `prove mute` had found one of them.
  are quiet again after 2 to 6 s.
- The beginning of a sentence needs no filter: Flow OS found it beside the fan at every loudness, from 65 down to 5 dB below the voice, at most 0.02 s later than without a fan, and never took the fan for a voice, also not when it was switched on.

`test/loader.py`, the same day, **in the emulator**: the file below behind the real loader of net-boot-pi, `v26.12.28-alpha.1835`, over a cable. 12 of 12 starts, six with HAT V1 and six with V2: nothing pressed, question and answer on the monitor, no packet of the network in the memory of the system.

- Every word was right with both HATs ([V1](screens/loader-hat-v1.png), [V2](screens/loader-hat-v2.png)). With an earlier, longer sentence V1 had one word wrong each time, because the emulator hands its sound over very quietly. What a real V1 hears is not known.

**What differs from the drawing:** the fonts are those of Flow OS (IBM Plex Sans Thai Looped, half bold, and JetBrains Mono), so the answer on the terminal is bolder than drawn. A tool line with a Thai file name stands in the first of them, because the other has no Thai. The page Flow shows the names of tools without their files, and a list as one text.

**Not known:** how many pictures a second a real board makes, how the button and the lights feel, what a room with people and a television makes of it, and whether the image starts there at all.

| | |
|---|---|
| ![Muted, the page Flow](screens/4-muted.png) | ![Muted, the terminal](screens/muted-terminal.png) |
| ![It thinks](screens/2-thinking.png) | ![An answer without tools](screens/3-answer.png) |
| ![A very long answer](screens/long.png) | ![Three wait, and the next one is not taken](screens/full.png) |
| !["หยุด" past a full line](screens/stopped.png) | |
| ![The cable is out: over Wi-Fi](screens/cable-out.png) | ![The bridge has forgotten the order](screens/lost.png) |
| ![640x480, the terminal](screens/small-terminal.png) | ![640x480, the page Flow](screens/small-flow.png) |
