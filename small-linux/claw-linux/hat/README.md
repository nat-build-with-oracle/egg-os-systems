# The HAT under Linux: ears, mouth and orb

For the ReSpeaker 2-Mics Pi HAT **V2.0** (TLV320AIC3104). Step 5 of #155. **In the emulator only.**

    microphones -> hat -> listen -> words, a line each
         voice  -> hat -> loudspeaker
                   hat -> the newest sound -> orb

| | |
|---|---|
| `hat.c` | the only program that has the sound chip |
| `listen.c` | cuts what is heard into sentences and writes them down: `phrase.c` and `ears.c` of Flow OS as they are |
| `orb.c` | the orb in a rectangle of the monitor: `flow.c` and the springs of claw-pi as they are |
| `hat.dts` | the sound of the HAT in the tree of devices |
| `modules` | the drivers, of the same kernel as the others, with their checksums |

## Speaking to it: `talk`

`direct/src/bin/talk.rs`, started by init. It joins all of the above with thClaws in its cage: what is said becomes an order, and the answer is spoken sentence by sentence while it is still being written.

- **Whatever anybody in the room says becomes an order.** So thClaws runs in the same cage as in the desk, and here it is offered only `Ls,Read,Grep,Glob`. The cage is what holds, not that list.
- **No word of question or answer goes into a log.** Only the newest ones stand in `/run/talk/page`, in the memory.
- **The words stand there while somebody still speaks,** with `…` behind them. `listen` hears the whole sentence so far anew each time, never when a finished one waits, and with a pause of one and
  a half times as long as that took. A sentence that is over gives such a draft up at once. Drafts are for the eyes only: no order comes of them.
- While it speaks it does not listen, as it would hear itself. `หยุด` or `stop` ends an order that runs.
- A letter in `/run/talk/button`: no more of this answer. It never mutes. The keeper writes it as soon as the button of the HAT is down.
- If one of its programs ends, all of them begin again.

**The voice** is a program of its own, `/usr/bin/voice`, and there is none yet: then the answer can only be read. Its form: text on stdin, a line each; 48000 Hz, 16 bit, one channel on stdout, the first
of it as early as possible; SIGTERM means quiet; no word of the text on stderr.

## The limit for the loudspeaker

Behind the left line output sits an amplifier that nothing can switch off. So:

- **The kernel never touches the chip.** Its driver for it would let every program with the sound card turn up the volume. Here the kernel only carries samples, and the "codec" that it knows has no registers.
- `hat` writes the limit (register 82), reads it back, and only then opens the output. If it does not hold, the output stays shut.
- `-12.5` dB if nobody says otherwise, `-6.5` is the most that is taken. For a board that may be louder: `./build pack --words claw.limit=-6.5`. The word stands in the plan, which is signed. Louder is refused, by `hat` itself.

## The overlay of Raspberry Pi for this kind of HAT is of no use here

`wm8960-soundcard` is for another chip (version 1 of the HAT), and for a crystal of 12.288 MHz; that HAT has 24.

## The model for the ears

`.work/in/ears.bin` and `words.bin`, those of Flow OS, not in git. Without them the system is built without ears. With them it is 156 MB, and the kernel would stop unpacking it at half of the
free memory (143 MB): it says `write error` in its log, starts all the same, and the last files are missing. That is why `rootfstype=ramfs` stands in `card/cmdline.txt`.

## Proof

    just claw-linux build root && ./run up && test/hat.py        # and test/talk.py, with a false model and a false voice; test/no-hat.py needs no ./run up

`listen ears.bin words.bin 16000 < SOUND` tells two checksums at its end. They are those of `bench ears` of Flow OS for the same sound: `aeb14441 a47184f1` for `moon.wav`.
