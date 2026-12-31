# A computer that writes down what the Pi hears

The Raspberry Pi with the orb can send each phrase that is spoken near it to a computer in the same network. This folder is the program
for that computer: it gets the sound, a speech model finds the words, and the text goes back to the Pi's screen.

```
 Raspberry Pi            your computer
┌───────────┐  a phrase  ┌───────────┐     ┌──────────────────────────────────────┐
│ the orb   │ ─────────> │ server.py │ ──> │ an engine: the model on a GPU here,  │
│           │ <───────── │           │ <── │ or on another computer, through ssh  │
└───────────┘  its text  └───────────┘     └──────────────────────────────────────┘
```

The Pi can also do it alone, with a smaller model on its card. With both you can compare.

## Start it

You need Linux with docker (23 or newer), Python 3.11 or newer, and an Intel GPU: one inside a Core processor of the 11th generation or
newer, or an Arc card. Only the UHD 770 of a Core i5-12600K was tried.

1. Get a model file. [tools/ears/](../ears) makes it. The `ears.bin` from the Pi's card works, too, but this computer can carry a larger
   model than the Pi: Pathumma. Take it in `i8`, which needs less memory than `f32` and makes no more mistakes:
   ```
   tools/ears/get.sh pathumma
   uv run tools/ears/convert.py pathumma .work/models .work/pathumma-i8.ears --format i8
   ```
2. Start everything with one line:
   ```
   tools/speech/start.sh gpu=MODEL --lan
   ```
   The first time it builds a box for the model (it downloads about 250 MB) and compiles the model for your GPU: a minute or two. After that
   it is ready within half a minute.
3. It prints a line like `send_to = gpu http://192.168.7.20:6414/v1/audio/transcriptions`. Write that into `flow.txt` on the Pi's card, and
   start the Pi.

Ctrl-C ends all of it. What stays behind is the box (`docker rmi $(docker images -q rpi-flow-speech)`, and `docker builder prune` for
docker's copies of the downloads) and the compiled model in `~/.cache/rpi-flow-speech`.

Without `--lan` only your own computer can reach it. Try it there with any WAV of 16,000 samples a second, 16 bits, one channel:

```
curl -F model=gpu -F file=@hello.wav http://127.0.0.1:6414/v1/audio/transcriptions
```

## What happens to the sound

- It goes from the Pi to this computer **without encryption**. Whoever is in the same network could listen. So: only at home, where you
  trust everybody.
- It stays in memory until the text is there. No file, no history; the log has times and lengths, never a text.
- It does not leave your network. An engine with an address outside is not even contacted, unless you add `--outside`.
- The model runs in a box that has no network at all.

## Other engines

Each engine has a name, and the Pi asks for it by that name. You can start several at once; the first one is for those who do not say which.

| | |
|---|---|
| `gpu=MODEL` | on this computer's Intel GPU |
| `cpu=cpu:MODEL` | on its processor: to compare, or if there is no such GPU |
| `mac=me@my-mac:50065` | a speech server that already runs on another computer, at its port 50065, and listens only to that computer: through an ssh tunnel. It must take a WAV in the form field `file` at `/v1/audio/transcriptions` and answer `{"text": "..."}` |
| `other=http://192.168.7.30:8080/inference` | any program in your network that takes a phrase in the form that OpenAI made common, for example the server of whisper.cpp |
| `name=https://HOST/PATH#MODEL --outside` | a service on the internet. Its key comes from the environment: `SPEECH_KEY_NAME`. **Then your sound leaves the house.** This was only tried up to the first packet, never with a real service |

`http://ADDRESS:6414/health` says how the engines are.

## How good, how fast

The first 120 sentences of the Thai part of FLEURS, public recordings by volunteers; half of them take longer than 11 seconds. One after the
other, on a computer with far too much other work: 55 to 80 programs wanted its 16 threads all the time. Without that it is faster.

| engine | model | wrong letters | the same, numbers written in one way | half of the texts after | nine of ten after |
|---|---|---|---|---|---|
| `gpu`, an Intel UHD 770 | Pathumma, 114 million numbers | 7.5 % | 7.2 % | 0.35 s | 0.62 s |
| the same | Typhoon ASR Edge, 33 million: one that the Pi can carry, too | 12.4 % | 10.0 % | 0.28 s | 0.65 s |
| `cpu`, 3 threads of a Core i5-12600K | Pathumma | as on the GPU | | 1.5 s | 2.7 s |
| `mac`, the Neural Engine of an M5 Max, through ssh | Pathumma | 8.3 % | 7.5 % | 0.15 s | 0.25 s |
| whisper.cpp on the same GPU (40 sentences) | Whisper small, for many languages | 27 % | 27 % | 6.0 s | 7.4 s |

- **Wrong letters** are also those of a foreign name or a number that is written in another way: "พีเอช" for "pH". The next column writes the
  numbers on both sides by the Pi's own rules (`src/core/ears-tidy.c`), so that only hearing counts. Of 300 short everyday sentences Pathumma has
  2 % wrong (Common Voice; it may know some of them from its training).
- **The way** through the network comes on top. With Linux at both ends 10 s of sound take 13 ms through a gigabit cable, 37 ms with
  100 Mbit, 83 ms through a Wi-Fi of 40 Mbit. How long the Pi needs for its end was not measured on a real one.
- **The GPU does the work**, not the processor: 95 % of the model's arithmetic with Pathumma. The kernel's driver counts how long the GPU
  has worked for the engine. `/health` shows it as `gpu_busy_ms`, and it grows by about 110 with each sentence.
- **How loud** somebody speaks makes little difference, because a quiet phrase is made louder first. With a microphone that is 40 dB too quiet
  8.2 % are wrong on the GPU and on the Neural Engine. Without this it would be 12.3 % on the GPU, and 93 % on the Neural Engine: most texts
  came back empty.

`compare.py` does the same comparison with your engines and your clips.

## If it does not work

| what you see | what it means |
|---|---|
| nothing comes back to the Pi | Did you start it with `--lan`? Is a firewall in the way (`sudo ufw allow from 192.168.7.0/24 to any port 6414 proto tcp`)? Has this computer got another address since? |
| `there is no engine 'x' here, only gpu` | the name in `flow.txt` is another one than at the start |
| `gpu has too much to do` | it has four phrases already: it works on one, three wait |
| `at most 30 seconds at a time` | longer phrases are refused, and so is everything that is no WAV of 16,000 Hz, 16 bits, one channel |
| `there is no /dev/dri/renderD128` | Linux has no driver for a GPU here. `cpu=cpu:MODEL` works without one |
| `the model has failed, and starts again` | the GPU's driver has given up. The engine is there again after half a minute |
| `it needs more than 1000m of memory` | take an `i8` file, or `SPEECH_MEMORY=1500m tools/speech/start.sh ...` |

Without a terminal: `systemd-run --user --unit=rpi-flow-speech $PWD/tools/speech/start.sh gpu=$PWD/MODEL --lan` runs it until
`systemctl --user stop rpi-flow-speech`, or until you log out (`loginctl enable-linger` changes that) or switch the computer off.

## Read the code

| | |
|---|---|
| [server.py](server.py) | takes phrases and gives them to the engines. Python's own library, nothing else |
| [sound.py](sound.py) | the form and the WAV file, from strangers |
| [gpu/engine.py](gpu/engine.py) | **the model on the GPU**: reads the file, builds the network for OpenVINO, finds the words |
| [gpu/Dockerfile](gpu/Dockerfile) | the box for it, with Intel's driver |
| [start.sh](start.sh) | engines, tunnels and server in one line |
| [compare.py](compare.py) | the same clips through several engines: how many letters are wrong, and how long you wait |
| [test/speech-api.py](../../test/speech-api.py), [speech-server.py](../../test/speech-server.py) | tests, and a server for them that answers right, late, broken or never |
