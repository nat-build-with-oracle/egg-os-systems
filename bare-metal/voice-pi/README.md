# voice-pi

A Raspberry Pi 3 A+ **without Linux**: hold the button of its ReSpeaker 2-Mics HAT and speak. The sound arrives on black, a speech model there writes it down, and the text stands on the monitor of the Pi.
[../net-boot-pi](../net-boot-pi) brings the program over the LAN cable; nothing is written to the SD card.

**State:** all of it works in the emulator. **On the real board** the version before (without MQTT) ran on 28 December 2026: four phrases arrived whole. The version with MQTT has not been there yet.

Private: it is built with corrections of Circle that are not released.

## Who can listen

- **The microphones count only while the button is held.** The codec of the HAT runs all the time, because it needs a second to start, but with the button up the program throws away every piece at once. Green lights: it listens.
- **The way from the Pi to black is not encrypted.** Whoever is in the home network and can read its packets can listen to a phrase, and to its text. Only for a network where you trust everybody.
- **The Pi cannot know that black is black.** It sends to the address that was built in. Whoever takes that address in the home network gets the phrases.
- The receiver takes phrases from any private address, unless `--only ADDRESS` names the Pi. It passes sound only to a program on the same computer.
- **Nothing is kept.** On the Pi a phrase is wiped when its text is there, or when it could not be sent for a minute. The text goes after another minute, or with the next phrase. The receiver has the sound in its memory
  until the text is there, and the last text until the next phrase. `--keep FOLDER` writes WAV files, and refuses a folder in a git repository. Logs have lengths and times, never a text.
- **MQTT gets states and counters, never sound and never a text:** the broker on black is open to the whole home network. But whoever reads there sees when somebody holds the button, and how long each phrase was.

## Use

On black, the speech model first, then the receiver:

```
../flow-os-pi/tools/speech/start.sh gpu=MODEL              only for this computer, port 6414
just voice-pi receive --lan --engine http://127.0.0.1:6414/      port 6415, for the Pi. --keep ~/voice-pi writes WAV files
```

Without `--engine` the Pi only gets to know how much has arrived.

The program for the Pi, with the address of black in it. That image stays out of git, like everything in `.work/`:

```
just voice-pi build tools
SERVER=ADDRESS-OF-BLACK just voice-pi build system         .work/out/voice-pi.img
```

Hatcher signs it and serves it. On the Pi: the HAT, a LAN adapter in the USB socket, the cable, power. Then hold the button and speak, 30 s at the most.

```
just voice-pi test                 the way from 48000 to 16000, and the receiver, on this computer
just voice-pi prove          everything below, in the emulator, on the machine white
just voice-pi run up               an emulated Pi to look at; then: run say FILE.wav, run shot, run log, run black, run rm
```

## How the sound goes

One phrase is one HTTP request, `POST /v1/audio/transcriptions?start=..&phrase=..&samples=..&lost=..` with a WAV of 16,000 samples a second in the form that Flow OS uses. The answer has the text.

- `start` is a random number of this start of the Pi, `phrase` counts from 1, `samples` says how many the Pi has, `lost` how many the HAT did not give, by the clock of the Pi (more than 20 ms; less is not noticed).
  So the receiver sees missing phrases and missing samples, and takes a phrase that comes twice only once.
- If it does not arrive, the Pi tries again each second, for a minute. Three phrases can wait; then the button says no.
- With the button up there is no connection to the receiver.

## MQTT

By the broker on black, port 1883, at the same address as the receiver; code of [../hatcher-os](../hatcher-os). ID are the last six digits of the adapter's address, the monitor shows them.

| Below `pi/ID/` | |
|---|---|
| `version`, `hat`, `online`, `address`, `state`, `phrases` | what is so now (retained). `state`: `no HAT`, `starts`, `ready`, `listens`, `sends`. `phrases`: `with a text 4 without 0 sent again 0` |
| `phrase` | once for each phrase: `number 4 samples 21590 lost 0 text yes ms 120` |
| to it: `cmd/reboot` | the loader comes and gets what the server has then. The answer stands in `answer` |

- **It listens to this one order only,** whatever its text is. So the shelf of hatcher-os can change the app; it knows voice-pi by `version`, which stands in the image, too.
- **Whoever is in the home network can restart it.** The loader still takes only what is signed.
- A retained order is refused, or it would restart again and again. An empty one is none: that is how a retained order is taken away from the broker.
- Before a restart it lets a phrase be finished, for 10 s at the most, and wipes the sound out of the memory: the next program could read it.
- Without a broker the sound goes its way all the same.

## What was tried

**In the emulator,** `just voice-pi prove` on 28 December 2026, with made noise into the microphones of the emulated HAT. What black must get is calculated by another program: the codec's gain and filter
from `flow-os-pi/test/hat.py`, the step to 16,000 from [tools/calculated.py](tools/calculated.py).

| What | Seen in the emulator |
|---|---|
| both versions of the HAT, noise of 1, 3 and 12 s | what lies on black is the calculated sound, bit for bit |
| held for 33 s | it ends after 30 s, and all 480,000 samples arrive |
| button up, 8 s of noise | nothing to the receiver, only what a network and the broker need |
| button held for 3 s | nothing goes out before it is let go; then only to the port of the receiver |
| cable out in the middle of a phrase, in again after 3 s | the same phrase arrives whole, counted once |
| receiver gone, three phrases, receiver back | all three arrive whole; a fourth was not taken, and the Pi said so |
| receiver gone for more than a minute | the phrase is thrown away, the next one arrives |
| MQTT | states and counters come in order, nothing of the text; broker gone: phrases arrive, and the counters come when it is back |
| `cmd/reboot` | while the button is held: the phrase arrives, then the loader brings the app anew. Retained: refused. Empty, or another order: nothing |

The speech model in there is a stand-in that only counts. The last samples of a phrase, behind the end of the noise, are not compared: they depend on what the codec still remembers.

**On black, without a Pi:** the real speech model behind the receiver, the `ears.bin` of Flow OS on the Intel GPU, with `flow-os-pi/test/moon.wav`. 7.2 s of sound have their Thai text after 60 ms, three times the same.

**On the real board,** 28 December 2026, a Pi 3 A+ by LAN cable, loader `.1419`, version `.1910`, real microphones:

- 526 KB fetched in 0.7 s. Four phrases of 1.3 to 3.2 s, all samples there by the count of both sides, each with a text after 30 to 60 ms of the speech model.
- Loudness -24 to -30 dB on average, peak -7 to -12 dB.
- Four phrases, four connections to the receiver. Then four minutes without a phrase: the Pi was on the network, and sent black nothing but the answers to our ping. Black sees only what goes to it or to all.

**Not tried:** a HAT that stops in the middle of a phrase (the receiver's counting of `lost` is tested with invented numbers only), MQTT on a real board.

## How it is made

- [src/take.cpp](src/take.cpp) the button and the sound, [send.cpp](src/send.cpp) the way to black, [screen.cpp](src/screen.cpp) the monitor, [shrink.c](src/shrink.c) from 48,000 to 16,000.
- Taken from [../flow-os-pi](../flow-os-pi) at build time, unchanged: the filter in `phrase.c`, `speech.c`, and the Thai letters. `send.cpp` is made from its `listen.cpp`.
- Circle, its patches and the tool box are those of net-boot-pi.
- [tools/receive.py](tools/receive.py) the receiver, Python's own library only; it reads the WAV with `sound.py` of Flow OS.
- `broker.cpp` and `mqtt.c` of [../hatcher-os](../hatcher-os), unchanged.
