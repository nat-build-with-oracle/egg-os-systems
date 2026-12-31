# rtc-pi: a Pi without Linux talks to a browser directly, with WebRTC

One file in C, [src/rtc.c](src/rtc.c), is the Pi's half of WebRTC: **a data channel, a picture and a sound**, from the Pi to a browser and back, encrypted, with no server between them. Packets go in, packets come out. It knows no socket, no clock and no
system, as the ssh server of [Flow OS](../flow-os-pi). So the same file runs on a Mac against a real browser and is meant for [claw-pi](../claw-pi) (#105).

**State, 29 December 2026: it works on a Mac, with a real browser, and in [claw-pi](../claw-pi) on a real Raspberry Pi 3 A+: both ways, picture, sound and voice.**

## Try it

```
./build                 # Mbed TLS, the core, and a program that plays the Pi. Two seconds
./try                   # the page, on port 8905 of this computer
tailscale serve --bg --https=8905 http://127.0.0.1:8905        # so that others in the tailnet get there, and the browser gives its microphone
```

The "Pi" is then this computer: a bar that wanders, a tone of 440 Hz, and what one writes comes back as an echo.

## How they find each other

```
browser                     the page's server                    the Pi
  |  asks for picture, sound, channel   |                           |
  |--- name, password, fingerprint ---->|--- one line ------------->|     about 200 bytes: page/pi.js takes them out of the browser's offer
  |<-- name, password, fingerprint, ----|<-- one line --------------|     and writes the answer for its browser. The Pi never sees SDP
  |    address, port                    |                           |
  |                                                                 |
  |=== UDP, one port: STUN, then DTLS 1.2, then all the rest ======>|     from here on nobody is between them
```

- **Who may look:** whoever gets the answer of the Pi. So the way to the page is what has to be guarded; the core only makes sure that nobody else gets in with it: a password of 32 letters for this one connection, and the key of the browser has to have the
  fingerprint of the offer. A new offer takes the place of the old one.
- **One browser at a time** for each `struct rtc`. Several can share the port (`rtc_mine()`).
- Only in the same network. There is no STUN or TURN server, on purpose: nobody else learns who looks at what.

## What is in it

| Layer | |
|---|---|
| ICE | "lite": the Pi answers, the browser looks for the way. IPv4, one address |
| DTLS 1.2 | Mbed TLS 3.6 as the server, only `ECDHE_ECDSA_WITH_AES_128_GCM_SHA256`, which each browser has to know. A key made anew at each start. Its settings: [src/rtc-mbedtls.h](src/rtc-mbedtls.h) |
| SRTP | AES-128 in counter mode, HMAC-SHA1-80. Reports once a second; lost packets of the picture are sent again, the last 256 are kept |
| picture | H.264, as an encoder writes it. Here [minih264](https://github.com/lieff/minih264) |
| sound | G.722 ([src/g722.h](src/g722.h)): 16000 samples a second, up to 7000 Hz, in as many bits as G.711 takes for a telephone. Chrome and Safari have it. If a browser has not, G.711 µ-law, which each one has to know. Also from the browser's microphone |
| an older Pi and a newer page | a Pi that can do G.722 says so with the last 16 bits of the number of its sound (0x0722). If they are others, the page asks once more without it: else G.711 would come under the wrong name, as a loud hiss |
| data channel | SCTP and DCEP, our own: one channel, in order, messages up to 16 KB from the browser and up to 70 KB at a time to it |

**Memory:** about 520 KB for a connection, most of it for packets that may have to go once more. Mbed TLS takes its own from `calloc`.

## What was tried

On a Mac (M5), 29 December 2026:

| With | What |
|---|---|
| Chrome 160, `./try` over https | picture 640x360 at 15 a second, none lost, none dropped, each decoded 18 ms after its first packet; the tone is 439 Hz; an echo after 7 ms; a message of 16,000 letters |
| Safari of an iPad **simulator** (iOS 26.5), `./try` | the same page: 640x360 at 15 a second, none lost, the data channel is open. It takes G.722. The Mac decodes there, not an iPad |
| [aiortc](https://github.com/aiortc/aiortc) 1.18, `test/peer.py` | 14 of 14: open after 0.1 s; messages of every awkward size; 200 in a row; the pictures by their numbers, none missing; the tone, as on a telephone and with one of 6000 Hz that no telephone brings, and from a Pi that does not know G.722; a microphone, both ways; **with 8 of 100 packets thrown away on both ways**; a wrong password; a wrong key;
  a second browser takes the place of the first; goodbye |
| spoiled bytes, `./build fuzz` | 4 million rounds with the watchdogs of the compiler: nothing |
| ffmpeg's G.722, `test/g722.py` | nine sounds from silence to as loud as it gets, coded by both and decoded by both, and 80,000 bytes that nobody has coded: the same, bit for bit. 0.6 ms for a second of sound on a Mac. Ten faults put in on purpose: each is caught |
| Chrome 160, the wide sound | the tones come as they were sent: 6000 Hz 8 dB below 440 Hz, and at 3000 Hz nothing (-110 dB) |
| the core broken on purpose, `test/bite.py` | each of 10 faults is caught. At first four were not, because the test never got there |

**Not tried:** a real iPad, Firefox, the voice of Safari, Wi-Fi with real losses, more than one browser at once, and hours. A Pi 3 needs 6.1 ms for a picture of 640x360, at most 15.2, and 19.8 for one of 1280x720, at most 44.6, with little that moves; a Mac 0.3 for the small one.

## What a Pi has to bring

`struct rtc_io`: a way to send a packet, real random numbers, and what to do with a message, a sound, and the wish for a whole picture. Then `rtc_packet()` for each packet, `rtc_tick()` every 10 to 50 ms, `rtc_picture()` and `rtc_sound()`. All from one core at a time.
An agreement on keys takes that core for some milliseconds.

## Licences

Mbed TLS 3.6.8: Apache-2.0 or GPL-2.0-or-later. minih264: CC0-1.0. Neither is in this folder, `./build` fetches them with a checksum. `test/peer.py` needs aiortc (BSD-3-Clause), which goes into no image.
