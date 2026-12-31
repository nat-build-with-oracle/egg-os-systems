# A speech model for the Pi's card

The Pi writes down what it hears if `ears.bin`, a network, is on its card. A second file, `words.bin`, says which words follow each other: with it
a small network may take a shorter way and makes no more mistakes. These tools make both out of what others have published. The Pi itself needs
none of them.

## Make them

You need Linux, [uv](https://docs.astral.sh/uv/) (it fetches the Python packages by itself, PyTorch too), 700 MB of free memory and 5 GB on the
disk. In the folder of this repository:

```
tools/ears/get.sh openthai                                             # 133 MB
uv run tools/ears/convert.py openthai .work/models .work/ears.bin      # 34 MB, in half a minute

tools/ears/get.sh texts                                                # 900 MB: Wikipedia, web pages, subtitles
uv run tools/ears/make-words.py .work/models/OpenThai2.1-ASR-Edge-20261205.nemo .work/ears.bin .work/words.bin \
  .work/texts/{wikipedia,web,subtitles}.txt                            # 28 MB, in 20 minutes

./build card                                                           # puts both onto the card
```

For another model write `edge` (Typhoon) or `pathumma` in place of `openthai`. For Typhoon, make-words.py takes `.work/models/typhoon_asr_edge.nemo`
and `--like edge`. `words.bin` saves
OpenThai a sixth to a third of the time, and Typhoon some mistakes as well. Both work without it, and Pathumma has no use for it. It
belongs to one model: the Pi refuses that of another one and says so. The same input always gives the same bytes.

## Which model

**For a real Pi 4: Pathumma.** It makes the fewest mistakes, and by our count it needs half a second for five seconds of sound.
**For the emulator, or if the Pi has much else to do: OpenThai.** It does a quarter of the work.

| in the Pi's arithmetic | on the card | wrong letters: FLEURS | Common Voice | 5 s of sound on a Pi 4, estimated | licence of the model |
|---|---|---|---|---|---|
| **OpenThai2.1 ASR Edge** with `words.bin` | 34 + 28 MB | 9.0 % | 2.8 % | 0.10 to 0.16 s | OpenThai Community License 1.1 |
| the same without `words.bin` | 34 MB | 8.9 % | 2.7 % | 0.12 to 0.23 s | |
| Typhoon ASR Edge with `words.bin` | 34 + 29 MB | 9.3 % | 4.7 % | 0.10 to 0.16 s | CC-BY-SA-4.0 |
| **Pathumma** (NECTEC) | 118 MB | 7.6 % | 2.2 % | 0.31 to 0.53 s | CC-BY-4.0 |

- *Wrong letters*: letters, marks and digits to change, add or take away, in percent of the right text. Numbers are written the same way on both
  sides. FLEURS: 120 sentences read aloud, with many names. Common Voice: 500 short sentences by 500 people.
- *Estimated*: the processor's instructions, counted, at 1.5 GHz, while the orb moves: one core writes the text, the others help when they have
  time. In a good and in a bad case. Nobody has measured it on a real Pi yet.
- *Heard before?* OpenThai's makers trained it with the training parts of FLEURS and Common Voice and took out all clips of the test parts.
  Typhoon's makers used the same collections and do not say whether they did that; Pathumma's name none. So only of OpenThai do we know that
  these sentences were new to it.
- What the list of words and the rules for numbers do, wrong letters against the text as it was written (digits and all):

| | FLEURS | with `words.bin` | and numbers in digits | Common Voice | with `words.bin` | and numbers in digits |
|---|---|---|---|---|---|---|
| OpenThai | 11.5 % | 11.0 % | 9.0 % | 3.6 % | 2.9 % | 3.0 % |
| Typhoon | 13.6 % | 11.8 % | 9.2 % | 6.8 % | 4.7 % | 4.9 % |

If you pass a converted file on, its licence goes with it. For OpenThai: `LICENSE` and `NOTICE` (get.sh lays them beside the model) and the line
"Based on OpenThai2.1 ASR Edge made available by iApp Technology Co., Ltd. under the OpenThai Community License 1.1. Modified by ...". Personal
use, research and tests are free for everybody, commercial use up to a revenue of USD 10 million a year. `words.bin` is counted from Wikipedia
(CC-BY-SA-4.0), web pages (CC-100, Common Crawl's terms) and subtitles from http://www.opensubtitles.org/.

## The files here

| | |
|---|---|
| [FORMAT.md](FORMAT.md) | what is in `ears.bin` and `words.bin`, byte for byte, and what the network computes |
| [get.sh](get.sh) | fetches a model and checks that it is the one that was tried here, or the texts |
| [convert.py](convert.py) | makes `ears.bin`. With other options also with floating point numbers, in four bits, or with fewer layers |
| [plain-text.py](plain-text.py), [make-words.py](make-words.py) | from Wikipedia's dump, or any file with a sentence in each line, to `words.bin` |
| [repack.py](repack.py) | `ears.bin` with its numbers in another order, or rounded, without PyTorch |
| [ears.py](ears.py) | the network in PyTorch, as plainly as possible: `uv run tools/ears/ears.py .work/ears.bin a.wav` |
| [golden.py](golden.py) | writes down each step of it, for the test of the C program |
| [hear.c](hear.c) | the Pi's own program on your computer: `gcc -O3 -march=native -o hear tools/ears/hear.c src/core/ears*.c -lm -lpthread`, then `./hear -q -y -w .work/words.bin .work/ears.bin a.wav` |
