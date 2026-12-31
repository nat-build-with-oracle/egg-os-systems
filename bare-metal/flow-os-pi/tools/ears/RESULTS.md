# What we tried

More than 800 measurements in the night of 26 to 27 December 2026. Here are the ones that decided something, and those that failed.

**How to read the numbers**

- *Wrong letters* is the character error rate: how many letters, marks and digits one would have to change, add or take away, in percent of the right text.
- *FLEURS*: 120 sentences from its Thai test set, read aloud, full of names and numbers. *Common Voice*: 500 clips by 500 people with microphones of
  their own, short everyday sentences (version 17, test set). Settings were chosen with other clips of both.
- The computer: an Intel Core i5-12600K with its built-in GPU (UHD Graphics 770). It had 3 to 5 times as much to do as it has cores, so its times are
  upper limits. The Neural Engine is that of an Apple M5 Max.
- **Nothing here was measured on a real Raspberry Pi.** Times "on a Pi 4" are estimates: every instruction counted in the emulator, and Arm's guide to
  what each of them costs on a Cortex-A72 at 1.5 GHz.

## The model on the card

| in the arithmetic of the Pi | MB | wrong letters: FLEURS | Common Voice | 5 s of sound on a Pi 4 while the orb moves, by our count |
|---|---|---|---|---|
| **OpenThai2.1 ASR Edge** by iApp, with `words.bin` | 34 + 28 | 9.0 % | 2.8 % | 0.10 to 0.16 s |
| the same without `words.bin` | 34 | 8.9 % | 2.7 % | 0.12 to 0.23 s |
| Typhoon ASR Edge by SCB 10X, with `words.bin` | 34 + 29 | 9.3 % | 4.7 % | 0.10 to 0.16 s |
| **Pathumma** by NECTEC | 118 | **7.6 %** | **2.2 %** | 0.31 to 0.53 s |
| ours, 17 layers, with a list of words (not public) | 113 + 16 | 8.1 % | 3.2 % | 0.28 to 0.45 s |

- Numbers are written the same way on both sides here, so that only hearing counts.
- The times are for the whole system: one core writes the text, two draw 43 to 60 pictures a second and help in between, and so does the first one. The
  longer time: every instruction takes as long as the guide allows, and pictures take twice as long.
- Of OpenThai we know that it had never heard these sentences: its makers say which clips they took out. The makers of the other two do not say.
- For a real Pi we would take Pathumma, for the emulator OpenThai: there a sentence takes 8 to 15 s, and 11 to 28 s with Pathumma, on a busy computer.

## Smaller numbers for the same model

Typhoon ASR Edge, FLEURS:

| weights | wrong letters | |
|---|---|---|
| floating point, 32 bits | 12.4 % | 133 MB |
| 8 bits | 12.4 % | 34 MB; 5 s of sound: 284 ms on one core of a Pi 4 |
| **7 bits** | 12.5 % | 34 MB; 233 ms, because sums of two products fit into 16 bits. This is what `convert.py` makes |
| 6 bits | 12.4 to 12.6 % | not faster than 7 |
| 5 bits | 12.9 % | |
| 4 bits, one scale for 32 numbers | 12.8 to 13.8 % | a loop for them would be five times slower: this processor has to look each product up in a table. The engine has none, and turns them into floating point numbers |
| 3 bits | 32.0 % | |

Pathumma does not bear 7 bits everywhere: 9.7 % instead of 8.3 %. One small matrix alone is to blame, the one that hands the sound over to the transducer
(`join.enc`): a few of its inputs are far larger than all the others. With that one in 32 bits it is 8.4 %, and the file has one megabyte more.

Over many sentences that is as good as the original (120 sentences: 8.41 % with 7 bits, 8.07 % with 8, 8.31 % with 32, 8.27 % in PyTorch; differences within
chance), but not the same text: 7 bits write 52 of the 120 sentences in another way than the original, 8 bits 31. And one sentence can have bad luck.
We made 20 copies of [test/moon.wav](../../test/moon.wav) that differ by at most 1 of 32,768 in each sample, which nobody can hear:

| Pathumma | copies with all words |
|---|---|
| 7 bits | 0 of 20: "พื้นผิว", or more, is missing, in four different ways |
| 8 bits, 32 bits | 20 of 20 |

The two small models have all words in all 20 with 7 bits. So Pathumma gets 7 bits only where they save time, on the Pi; a computer that helps gets 8.

## Which words follow each other

`words.bin` knows which pieces of words follow each other in Wikipedia, on web pages and in subtitles.

- Typhoon: the quick way through the model (CTC) gets better with it, 13.6 to 11.8 % on FLEURS and 6.8 to 4.7 % on Common Voice. So it is both faster
  and better than the transducer without a list (12.4 and 4.8 %).
- OpenThai gains less, 11.5 to 11.0 % and 3.6 to 2.9 %. That makes the quick way as good as its transducer (10.9 and 2.8 %) in two thirds of the time.
- The list has to be written the way in which the model writes. OpenThai puts no space between Thai words, Typhoon writes a doubled word twice.
- The transducer hardly gains: 12.2 to 11.8 %. It has learned which words follow each other by itself.
- 3.3 million entries out of Wikipedia are enough: 7.6 million are no better, and 0.8 million cost 0.4 points. All three kinds of text together make
  4.3 million, a file of 28 MB. One of 51 MB is no better.
- The texts of the three sources help with different sentences: Wikipedia with FLEURS, subtitles with Common Voice, all three together with both.
- None of the test sentences is in these texts. We looked for every run of 24 letters: only set phrases like "member of the House of Representatives".

## Numbers

The right texts have digits, the small models write words. Rules that turn "สองพันสิบเก้า" into 2019 and a doubled word into ๆ bring OpenThai with its list
from 11.0 to 9.0 %, and Typhoon from 11.8 to 9.2 %. That is a matter of spelling, not of hearing, so all tables name it separately.

## A computer that helps

One phrase after the other, from the question to the answer. Numbers are written the same way on both sides, as in the first table; in brackets the
texts as they come:

| model | on | wrong letters, FLEURS | median | slowest tenth |
|---|---|---|---|---|
| **Pathumma, 8 bits** | GPU | **7.2 %** (7.5) | 350 ms | over 624 ms |
| Pathumma, 16 bits | Neural Engine, through an ssh tunnel | 7.5 % (8.3) | 146 ms | over 245 ms |
| Typhoon ASR Edge, 8 bits | GPU | 10.0 % (12.4) | 276 ms | over 645 ms |
| Pathumma, 8 bits | the processor of the same computer | 7.5 % (8.3) | 1,454 ms | over 2,651 ms |
| Whisper small | GPU | 27.0 % (27.1), 40 sentences; Pathumma on them: 7.3 % | 6,011 ms | over 7,377 ms |
| Whisper large-v3-turbo | GPU | 13.0 % (13.3), 12 sentences; Pathumma on them: 5.5 % | 15,078 ms | over 16,322 ms |

- **The same model hears equally well everywhere**, on the Pi itself (7.6 %), on a processor, a GPU and a Neural Engine. The GPU's server is a little ahead
  because it makes every phrase equally loud first.
- **Does the GPU do the work?** Yes. Three counters that know nothing of each other agree: about 106 ms of GPU time for a phrase, none while nobody
  asks. 95 of 100 multiplications happen there.
- 8-bit weights only save memory on this GPU. It has no unit for them and calculates with 16 bits either way.
- A length that it has never seen costs 500 ms, because its programs are compiled for each length. Five fixed lengths, all tried at the start, never do.
- **A microphone that is much too quiet** left the Neural Engine's server without a word. At 20, 30 and 40 dB too quiet 17, 77 and 93 % of the letters were
  wrong, because more and more texts came back empty. Now a quiet phrase is made louder first, to 46 dB below the loudest that there is: 7.2, 6.9 and 7.9 %
  (numbers written the same way on both sides).
  The GPU's engine did that already (at 40 dB 8.0 % instead of 12.1), and so does the Pi itself.
- **Loud phrases stay as they are**, on the Pi and on their way to a server; only the GPU's engine makes all of them equally loud. That way Pathumma
  seemed much better with sentences read aloud, 6.2 to 5.7 % on the GPU. But most of it was only that it writes more numbers in digits: written the
  same way it is 5.8 to 5.6 %. And short everyday sentences got no better:
  Pathumma 2.2 to 2.3 %, OpenThai 2.8 to 2.9 %, Typhoon 4.7 to 4.9 %, ours 3.2 to 3.7 % (Common Voice, numbers written the same way). Of these four only
  the last is more than chance, and it is a loss.
- The way there: 15 to 74 ms by cable (100 Mbit/s) for a phrase of 3 to 20 s, 31 to 156 ms by good Wi-Fi.

## All the way, from the microphone to the text

40 sentences of FLEURS, played into the emulated microphone one after the other, 17 minutes without a break:

- They became 51 phrases. The Pi, the GPU and the Neural Engine wrote all 51, and nothing was lost on the way.
- **Every phrase leaves the Pi exactly as the microphone sent it**, sample for sample: 51 of 51, and 15 of 15 with a microphone that only knows 44,100 Hz.
- Cutting the sound into phrases does no harm:

  | wrong letters | the sentences as files | cut into phrases by the Pi's own code |
  |---|---|---|
  | OpenThai with `words.bin` | 7.0 % | 7.1 % |
  | Pathumma, as on the Pi | 5.7 % | 5.1 % |
  | Pathumma on the GPU | 5.6 % | 4.8 % |
  | Pathumma on the Neural Engine | 5.9 % | 5.2 % |

- **What the yellow letters tell.** Where the Pi's text differs from the GPU's, it is yellow: 3.5 % of its letters. 71 % of those are wrong. Where both agree
  4.8 % are.
- **A bad line**, where one packet of ten gets lost in both directions: 40 of 45 phrases reach the server, in 8 s as a rule and 35 s at worst. The other five
  end with "it takes too long". The Pi's own text comes all the same.
- **The GPU's time for a phrase**, from the log of 2,456 of them: 75 ms if it is shorter than 3 s, 207 ms for 16 to 20 s, and never more than 420 ms.
- 257 s of noises from a home, without a voice: not one phrase.

## Where a phrase begins and ends

- **What tells a voice from a noise?** In 4.5 hours of noises without a voice:

  | | phrases an hour that nobody has said |
  |---|---|
  | rules made by hand (how loud, how much tone) | 569 |
  | WebRTC's detector | 415 to 538 |
  | Silero VAD 6.3 | 18 |
  | **ours**, a net of 18,000 numbers that has learned from 20 hours of voices and noises | 32 |

  Those are 144 phrases in the 4.5 hours: 49 are animals, 22 are coughs, sneezes and snoring, 12 are music, 3 are fans, none is typing. With the net
  before this one there were 37 an hour, and 8 of those gave a word.
- **How long does a pause have to be?** 0.3 s: 9.1 % wrong letters, 0.4 s: 9.3 %, 0.5 s: 8.4 %, **0.6 s: 8.2 %**, 0.8 s: 8.1 %, 1 s: 8.3 %.
- **Short words.** Of 31 recordings of a single word, like "seven" or "building", five began no phrase. Now a sound that stands out from a quiet room needs to
  be a little less sure to be a voice, and it is one of 31. In ten places without a speaker, from kitchen to metro, that gives no phrase more: 23 in 50
  minutes, before and after. Of 1,600 single sounds, such as doors, 22 begin one, and not 16.
- **How long may a phrase get?** 20 s at most. If it were 12 s, somebody who hardly pauses would get 8.9 % wrong letters on the GPU and not 10.3 %, but somebody who
  pauses 7.8 % and not 7.6 %. We left it at 20: what it does to the small models on the card is not measured.
- **People who talk in the background**, 10 dB quieter than you, made a phrase end 7 s too late. Now it also ends when what goes on is clearly quieter
  than you were and less like a voice: after 2.1 s, and after 1 s if they are 15 dB quieter. In one of ten cases it still takes 10 to 12 s. Three simpler
  rules helped little or cut more sentences in two.
- All 1,021 sentences of FLEURS in long recordings: none is lost, and 6.8 % wrong letters instead of 6.6 % with sentences cut by hand.
- One hour without a restart, with a fan that goes on and off: 60 of 60 sentences.
- **Soft voices, and rooms that are not silent.** The 120 sentences of FLEURS at four loudnesses in 17 kinds of room, 8,160 in all, on a PC
  ([tools/phrases/](../phrases)). A voice of -26 dB is somebody near the microphone, one of -62 dB is hardly there:

  | 1,560 sentences for each loudness, without other people | -26 dB | -38 dB | -50 dB | -62 dB |
  |---|---|---|---|---|
  | begins no phrase | 4 | 4 | 5 | 17 |
  | more than 0.3 s of the voice is in no phrase | 32 | 32 | 37 | 90 |
  | the last word is missing: model alone, and behind the cutter | 29, 38 | 32, 37 | 30, 42 | 30, 84 |
  | cut into more pieces than the clean one, before and after the change below | 98, 65 | 102, 70 | 124, 90 | 192, 143 |
  | wrong letters against the clean text: model alone, and behind the cutter | 4.4, 5.1 % | 4.5, 5.1 % | 4.6, 5.4 % | 4.6, 6.8 % |

  - **The early start in the pause never changed a letter**: 0 of 8,160 sentences, 20,693 starts, 12,003 of them in vain.
  - Down to -50 dB, and with the room 20 dB or more below the voice, no voice is missing: 0 of 2,520 sentences. The losses are in louder rooms, where the net
    is not sure any more (a hum of 50 Hz 5 dB below the voice: 7 of 120 at -26 dB), and at -62 dB.
  - In a room 20 dB below the voice a last word that is said softly was taken for somebody else further away, and cut off. Now the cutter compares
    with the room as well: 45 of 1,080 sentences are cut into more pieces there, and not 128. With other people in the room nearly nothing changes: at most 0.3
    points more wrong letters in one group, 0.1 as a rule.
  - **Other people who talk 10 dB below the voice, or less, stay the hard case**: 114 of 120 phrases were not over 4 s after the sentence (-26 dB, 10 dB).
  - At -62 dB the reason is a number in `look()`: what is below 1000 counts as silence, and that hides much of such a voice. With 250 nothing
    is missing any more in a silent room (last word lost: 0 and not 8 of 120), but then people in the background are heard better, too: 24.6 %
    wrong letters and not 20.1 % if they are 10 dB below such a voice. We left it.
- **From 48,000 to 16,000 numbers a second**, in a room with a strong hiss: taking each third number gives 29.1 % wrong letters, our filter 15.9 %, a perfect
  one 15.8 %.

## Thai letters over the orb

- 33,123 combinations of a letter with its signs, compared with HarfBuzz and FreeType: none in another place, no pixel more than 3 % off.
- Thai has no spaces between words. Lines that end in the middle of a word: 47 % with rules for syllables, 6 % with BudouX, 3 % with ours. Ours is a table
  of 64 kB; a dictionary makes none of these mistakes and needs 1.5 MB.

## What failed

- **4-bit weights, fewer tokens.** Half of the 2,048 tokens hardly ever occur, but without them 22.6 % of the letters are wrong.
- **Following several texts at the same time** with the transducer: 0.2 points for four times the work.
- **Asking several engines and letting them vote**, letter by letter: 10.2 % with all five against 10.3 % for the GPU alone, over 19 kinds of rooms and
  microphones.
- **A relative of the small model that was trained for streaming**: as good (12.5 %) if it may hear the whole phrase, 13.2 to 14.1 % if not.
- **Our own fastest model** (9 layers, made for the Neural Engine): third best on FLEURS, worst on Common Voice with 9.9 %.

## What we do not know

- How long a real Pi needs, and whether it stays cool enough.
- How well it understands you: all of these are recordings that others have published.
- What the Pi's own GPU could do. It does nothing here, and the emulator has no model of it.
