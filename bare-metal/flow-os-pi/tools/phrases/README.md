# Where a phrase begins and ends

[src/core/phrase.c](../../src/core/phrase.c) cuts what the microphone hears into phrases. Here is what belongs to it but not onto the card.

| | |
|---|---|
| [net.py](net.py), [train.c](train.c), [look.c](look.c) | make `phrase-net.h`, the small net that knows a voice when it hears one |
| [rooms.py](rooms.py), [rooms.c](rooms.c) | soft voices, and rooms that are not silent: which words get lost, and is it the cutter or the model? |

## rooms.py

The real cutter and the real model on this computer, fed as [src/pi/listen.cpp](../../src/pi/listen.cpp) does it: every 20 ms, with the early start 0.3 s after
the last word, which is thrown away if somebody goes on. Each sentence is said at four loudnesses in five kinds of rooms: digital silence, a quiet
room, a fan, a hum of 50 Hz, other people who talk. The room goes on for 3 s before the sentence and 4 s behind it.

```
tools/phrases/rooms.py run FOLDER rows.tsv -j 6 -n 20                  # 20 sentences in all rooms: 1,360 of them
tools/phrases/rooms.py run FOLDER fan.tsv -j 6 -r fan                  # all 120, only with a fan. "table" puts such pieces together
tools/phrases/rooms.py run FOLDER after.tsv -j 4 -c                    # only the cutter, without the model: 8,160 in one or two minutes
tools/phrases/rooms.py change before.tsv after.tsv                     # which groups have become better, or worse
```

FOLDER has WAV files (16000 Hz, mono). We took the first 120 of the Thai test set of [FLEURS](https://huggingface.co/datasets/google/fleurs) (Google, CC-BY-4.0). No sound
is in git. It needs `.work/ears.bin` and `.work/words.bin` ([tools/ears/](../ears)) and clang or gcc.

How to read its table: *whole* is the noisy sentence as it is, given to the model without the cutter. If a word is missing there as well, the model is to
blame; if it is missing only after the cut, that is *by the cutter*. *0.3 s missing* does not need the model at all: so much voice is in no phrase. *early
differs* has to be 0. What came out is in [tools/ears/RESULTS.md](../ears/RESULTS.md).
