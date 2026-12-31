# The model file "ears", version 1

One file holds everything that a speech model needs: its numbers, the mel filters, the tokens and all weights. `convert.py` writes it, `ears.py`
reads it and computes with it in PyTorch, `src/core/ears.c` does the same on the Pi. Little-endian throughout. An engine uses the file where it
lies in memory, at an address that is a multiple of 64.

## Head: 256 bytes

| byte | type | what |
|---|---|---|
| 0 | 8 bytes | `65 61 72 73 0d 0a 1a 0a`: "ears", CR LF, 1a, LF |
| 8 | u32 | version: 1 |
| 12 | u32 | CRC-32 of everything from byte 16 to the end (the one of zlib and of the Arm instructions `crc32x`; not `crc32cx`) |
| 16 | u64 | size of the whole file in bytes; always a multiple of 64 |
| 24 | u32 | how many entries the table has |
| 28 | u32 | where the table begins: 256 |
| 32 | u32 | rate: 16000 samples a second |
| 36 | u32 | window: 400 samples (only to know it: the tensor `window` has the zeros around it already) |
| 40 | u32 | hop: 160 samples from one mel frame to the next |
| 44 | u32 | fft: 512 |
| 48 | u32 | mels: 80 |
| 52 | f32 | emphasis: 0.97 |
| 56 | f32 | guard: 2^-24, is added before the logarithm |
| 60 | f32 | spread: 0.00001, is added to the deviation |
| 64 | u32 | channels of the first convolutions: 256 |
| 68 | u32 | width of a frame: 256 (edge) or 512 |
| 72 | u32 | heads of the attention: 4 or 8; width / heads is 64 |
| 76 | u32 | layers: 1 to 99 |
| 80 | u32 | inner: width inside of the feed-forward parts, 4 * width |
| 84 | u32 | taps of the convolutions over time: 9, always odd |
| 88 | u32 | left: how many frames back the attention sees; 0xffffffff: all |
| 92 | u32 | right: the same for frames ahead |
| 96 | u32 | tokens: 2048. The number after the last token, 2048, means "nothing" (blank) |
| 100 | u32 | ways from frames to text: 1 = CTC, 2 = transducer, 3 = the file has both |
| 104 | u32 | blocks of the CTC way before its scores: 2 (ane9, ane17) or 0 (edge) |
| 108 | u32 | memory: width of the LSTM of the transducer, 640; 0 without one |
| 112 | u32 | join: width of its joint, 640; 0 without one |
| 116 | u32 | steps: 0 = RNN-T (pathumma), 5 = TDT with steps of 0, 1, 2, 3 or 4 frames (edge) |
| 120 | u32 | most: so many tokens at most from the same frame, 10; 0 without a transducer |
| 124 | u32 | 0 |
| 128 | 64 bytes | name for people, UTF-8, filled up with zeros |
| 192 | 64 bytes | zeros |

## Table: 64 bytes for each tensor

| byte | type | what |
|---|---|---|
| 0 | 24 bytes | name in ASCII, filled up with zeros, at least one |
| 24 | u32 | format of the values: 0 f32, 1 f16, 2 bf16, 3 i8, 4 i4, 5 bytes, 6 u32 |
| 28 | u32 | flags: 1 = offsets lie before the values. Others: 0 |
| 32 | u32 | rows |
| 36 | u32 | columns |
| 40 | u16 | pack: so many rows lie together; 1 or more |
| 42 | u16 | deep: so many columns of each row lie together; 1 or more |
| 44 | u32 | group: so many columns of a row share a scale; 0 = no scales |
| 48 | u64 | where its block begins, from the start of the file |
| 56 | u64 | size of the block |

**The tensors always come in the same order** (below), and each has the name, the rows and the columns that follow from the head. So a reader does not
search: it walks through the table and compares. The blocks lie in the same order, without gaps: the first begins at the next multiple of 64 after the
table, each next one where the last one ended, and the last one ends with the file.

## A block

Three parts, each filled up with zeros to a multiple of 64 bytes. R = rows rounded up to a multiple of `pack`, C = columns rounded up to a multiple of `deep`,
G = columns / group, rounded up (0 without scales).

1. offsets: R * f32, only with flag 1
2. scales: R * G * f32. For row r and group g: number `(r / pack) * pack * G + g * pack + r % pack`. By row (G = 1) that is simply r.
3. values: R * C of them. Rows lie in bands of `pack` rows; in a band one block of `deep` columns follows the other; in a block first all `deep` columns of
   the first row, then those of the second. So the value (r, c) has the number

       (r / pack) * pack * C  +  (c / deep) * pack * deep  +  (r % pack) * deep  +  c % deep

   With pack = deep = 1 this is row after row. Rows and columns that were only added are zeros (scales of such rows are 0 as well).

The real number is `value * scale`, for formats without scales the value itself.

- **i8**: from -127 to 127, one scale for each row: group = columns.
- **i4**: two values in a byte, from -8 to 7 (two's complement), group = 32 and deep = 32. The 16 bytes of 32 columns: byte i has column i in its low half and
  column i + 16 in its high half.
- **f16**: IEEE half precision. **bf16**: the upper half of an f32.
- **bytes**, **u32**: only for the text tensors; pack and deep are 1, no scales.

Only matrices (marked M below) may have another format than f32, and each may have a different one.

## The tensors, in their order

`d` = width, `c` = channels. M = matrix: `y = W * x + offset` for each frame, W[row][column], rows = numbers that come out. "+" = with offsets (flag 1).

| name | rows x columns | |
|---|---|---|
| about | 1 x any | bytes: where the model comes from, its licence, what was changed. UTF-8 |
| words | 1 x (tokens + 1) | u32: where the text of each token begins in `letters`; the last one is the end |
| letters | 1 x any | bytes: the text of all tokens, UTF-8, each token whole characters. A space is a space. Tokens without text (`<unk>`, `<s>`) are empty |
| window | 1 x fft | f32, Hann, zeros at both ends |
| bands | mels x (fft / 2 + 1) | f32, the mel filters. Most of it is zero: look for the first and the last number of each row that is not |
| sub.0 | 10 x c | f32: rows 0 to 8 are the taps [time][band] of 3 x 3, row 9 the offsets. One channel in, c out |
| sub.1 | 10 x c | the same, but each channel for itself |
| sub.2 | c x c | M+ |
| sub.3, sub.4 | | like sub.1, sub.2 |
| sub.out | d x (mels / 8 * c) | M+ |
| *for each layer 00, 01, ...:* | | |
| 00.ff1.norm | 2 x d | f32: gains, offsets |
| 00.ff1.in | inner x d | M+ |
| 00.ff1.out | d x inner | M+ |
| 00.att.norm | 2 x d | |
| 00.att.q, 00.att.k, 00.att.v | d x d | M+ each |
| 00.att.pos | d x d | M without offsets |
| 00.att.uv | 2 x d | f32: rows u and v; head h has the columns h * 64 to h * 64 + 63 |
| 00.att.out | d x d | M+ |
| 00.conv.norm | 2 x d | |
| 00.conv.in | 2d x d | M+ |
| 00.conv.deep | (taps + 1) x d | f32: a tap in each row, the last row are the offsets |
| 00.conv.out | d x d | M+ |
| 00.ff2.norm, 00.ff2.in, 00.ff2.out | | like ff1 |
| 00.norm | 2 x d | |
| *with CTC, for each block 0, 1, ...:* | | |
| ctc.0.in, ctc.0.deep, ctc.0.out | | like conv.in, conv.deep, conv.out |
| ctc.score | (tokens + 1) x d | M+ |
| *with a transducer:* | | |
| pred.embed | (tokens + 1) x memory | M without offsets, but only one row of it is used at a time |
| pred.x | 4 memory x memory | M+ |
| pred.h | 4 memory x memory | M without offsets |
| join.enc | join x d | M+ |
| join.pred | join x memory | M without offsets |
| join.score | (tokens + 1 + steps) x join | M+ |

## What has to be checked before the first use

The bytes may come from a broken card or from anybody. With these checks nothing outside of the file is ever read:

1. at least 256 bytes, the first 8 bytes, the version, the size in the head = the size of the file, the CRC;
2. every number of the head in a range that the engine can work with; tokens, layers, blocks small enough that the products below do not overflow;
3. as many entries as the head's numbers make, and the table inside of the file;
4. each entry: name, rows and columns as expected, a format that is allowed there, pack and deep not 0 (and combinations that the engine has loops for), group;
5. the size of each block as computed from these, its place = the end of the block before; the last one ends at the end of the file;
6. `words`: begins with 0, never goes down, ends inside of `letters`; `letters` is UTF-8, and no token begins or ends in the middle of a character.

Values themselves can be anything, also infinite or not a number: that must give a wrong text, but no crash. (i8 values of -128 do not come from convert.py, but a stranger can write them.)

## From sound to text

Names of the tensors are in `code`. `norm(x)`: a frame minus its mean, divided by sqrt(mean of the squares + 0.00001), times the gains, plus the offsets.

1. **Emphasis.** x[i] = sample / 32768; y[0] = x[0], y[i] = x[i] - 0.97 x[i - 1].
2. **Spectrum.** frames = samples / 160, rounded down. Frame t takes the 512 numbers y[160 t - 256] to y[160 t + 255] (outside of the sound: 0) times `window`; power[k] =
   |X[k]|^2 for k = 0 to 256.
3. **Mel.** m[t][b] = ln(sum over k of `bands`[b][k] * power[k], + 2^-24). Then for each band b over all frames of the phrase: minus the mean, divided by (deviation + 0.00001);
   deviation = sqrt(sum of squares / (frames - 1)).
4. **First convolutions.** The picture [time][band] with 1 channel. `sub.0`: out[t][b][ch] = offset[ch] + sum over i, j = 0 to 2 of tap[3 i + j][ch] * in[2 t + i - 1][2 b + j - 1]; what lies
   outside is 0; then max(x, 0). `sub.1`: the same with each channel for itself, *no* max; `sub.2` for each [t][b] on its channels, then max(x, 0). `sub.3`, `sub.4` likewise.
   Times and bands are halved each time, rounded up: 80 bands become 40, 20, 10; frames become T = up(up(up(frames / 2) / 2) / 2).
   `sub.out` on the 10 * 256 numbers of a time, channels inside: index b * 256 + ch. From here on: T frames of d numbers.
5. **Each layer.** `x += ff1(norm(x))`, `x += att(norm(x))`, `x += conv(norm(x))`, `x += ff2(norm(x))`, `x = norm(x)`, each norm with its own tensor (the last one is `00.norm`).
   - ff: `in`, then silu(y) = y / (1 + e^-y), then `out`.
   - att: q, k, v from x; for the distance r = i - j (from T - 1 down to -(T - 1)) the vector s[r] with s[2 n] = sin(r * f), s[2 n + 1] = cos(r * f), f = 10000^(-2 n / d), and
     p[r] = `att.pos` * s[r]. It does not depend on the sound. For each head, with the 64 columns that are its own:
     score[i][j] = (q[i] + u) . k[j] + (q[i] + v) . p[i - j]; softmax over j (only the j from i - left to i + right); out[i] = sum over j of softmax * v[j]. All heads side by side
     through `att.out`.
   - conv: `in` makes 2d numbers a, b (first half, second half); y = a / (1 + e^-b); `deep`: out[t][ch] = offset[ch] + sum over n of tap[n][ch] * y[t + n - 4][ch], outside of the phrase 0;
     silu; `out`.
6. **CTC.** For each block `x += conv(x)` (without a norm). `ctc.score`; the best token of each frame; the same token in frames that follow each other counts once; 2048 is left out.
7. **Transducer.** e[t] = `join.enc` * x[t]. h = c = 0, last = 2048 (its embedding is all zeros), t = 0. Until t reaches T:
   - with a new `last`: g = `pred.x` * `pred.embed`[last] + `pred.h` * h, in four parts i, f, z, o of 640. c' = sigmoid(f) c + sigmoid(i) tanh(z); h' = sigmoid(o) tanh(c'); a = `join.pred` * h'.
   - scores = `join.score` * max(e[t] + a, 0). token = the best of the first 2049. TDT: step = the best of the last 5; RNN-T: step = 1 for "nothing", else 0.
   - "nothing": t += max(step, 1); h and c stay the old ones. A token: write it down, last = token, h = h', c = c', t += step. If the frame has given 10 tokens and step is still 0: t += 1.
8. **Text.** The words of the tokens one after the other, without spaces at both ends.

What is in the weights already, so that nobody has to do it again: the factor sqrt(d) after `sub.out`; the half of both feed-forward parts (in `out`); 1 / sqrt(64) of the attention (in
`q` and `uv`); the batch norm after `deep` (in taps and offsets) and those of the CTC head; the two offsets of the LSTM are one, those of `join.enc` and `join.pred` too.

**8-bit inputs.** With i8 weights the inputs of a matrix may be whole numbers as well. The golden values "i8x8" were made so: for each frame scale = largest |x| / 127 (1 if all are 0),
whole = x / scale, rounded to the nearest (to even, as `fcvtns` does); y[row] = (sum of whole * value) * scale * scale[row] + offset[row].

## Golden values

`golden/MODEL-FORMAT/NN.gold` has what `ears.py` made of one phrase. The file is built the same way: head of 256 bytes (its first 4 bytes are "gold", bytes 32 to 191 are zeros), table, blocks;
formats 0 (f32), 5 (bytes), 6 (u32) and 7 (i16, only `pcm`), pack = deep = 1. Entries, always in the order in which they come up; those in brackets are only in 00.gold:

`pcm` 1 x samples | (`log` before the mean is taken away) | `mel` frames x 80 | (`sub.0` ... `sub.4` time x (bands * channels)) | `sub` T x d | for each layer (`00.ff1` `00.att` `00.conv` `00.ff2`: x after each part)
`00` T x d | CTC: `ctc.0` ... T x d, `scores` T x 2049, `best` 1 x T, `tokens` 1 x n, `text` | transducer: `join.0` to `join.3` (the first scores), `trace` k x 3 (each decision: t, token, step), `tokens`, `text`.

With both ways in a file, the CTC entries come first.

# The language file "words", version 1

Which tokens of a speech model follow each other: `make-words.py` makes it from plain text, `src/core/ears-words.c` uses it to follow several texts at the same time in the CTC way.
It fits only to the tokens of one model. It holds n-grams of up to 4 tokens as a tree: n-grams of the same length are sorted, first by their oldest token, and those that go on from the
same n-gram lie together.

| byte | type | what |
|---|---|---|
| 0 | 8 bytes | `77 6f 72 64 0d 0a 1a 0a`: "word", CR LF, 1a, LF |
| 8 | u32 | version: 1 |
| 12 | u32 | CRC-32 of everything from byte 16 to the end, the same kind as above |
| 16 | u64 | size of the whole file in bytes; always a multiple of 64 |
| 24 | u32 | tokens: 2048, like the model |
| 28 | u32 | orders: 2 to 4, the length of the longest n-grams |
| 32 | u32 | CRC-32 over the values of `words` and then of `letters` in the file of the model that it belongs to |
| 36 | f32 | weight of the language against the sound |
| 40 | f32 | bonus for each token |
| 44 | u32 | 0 |
| 48 | 4 x u32 | how many n-grams of 1, 2, 3 and 4 tokens; those of one token are always tokens + 1 |
| 64 | 256 x f32 | the values of `p` |
| 1088 | 256 x f32 | the values of `back` |

After that for n = 1 to orders, each part filled up with zeros to a multiple of 64 bytes:

1. `token`, u16 for each n-gram: its last token. Not for n = 1, where n-gram number i is the token i; the number after the last token stands for the beginning of a text.
2. `begin`, u32, one more than there are n-grams: those of n + 1 tokens that go on from n-gram i have the numbers `begin[i]` to `begin[i + 1] - 1`, in the order of their tokens. Not for the longest.
3. `p`, u8 for each: number of its value, ln(probability of the last token after those before it).
4. `back`, u8 for each: number of what is added when a token was not seen after this n-gram. Not for the longest.

ln p(token | the tokens before it): take the longest history that is in the file, at most orders - 1 tokens. If the token goes on from it: its `p`. If not: `back` of this history plus the
same with the history one token shorter; with no history left: `p` of the token alone. A history that is not in the file adds nothing.
A text gets: ln(sum of all ways of the CTC scores to it) + the sum over its tokens of (weight * ln p + bonus).

To check before the first use: head, size and checksum; the counts against the size; the 512 values and weight and bonus are numbers of a sensible size; each `begin` begins with 0, never
goes down and ends with the number of n-grams of the next length.
