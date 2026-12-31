# browser-linux

A Raspberry Pi 3 A+ that gives AI agents a browser. Switch it on: it gets an address over a USB network adapter or over Wi-Fi, sets its clock, starts
[blood-browser](https://github.com/context-dot-dev/blood-browser) and waits for agents, over MCP. The monitor shows the address, and the page that an agent has open.

It is a small Linux: Raspberry Pi's kernel, busybox, one program of ours, the browser. All of it runs in the memory; the card is only read.

**State: works on a real Pi 3 A+** (28 December 2026), from its own card, with a USB network adapter and a cable. All else that stands here has been seen in the emulator only.

| On the real board | |
|---|---|
| Card in, power on | READY and the address on the monitor, without a hand. The time is not measured |
| An agent (`claude -p`) from another computer | opens a page, reads it, clicks a link, takes a picture: 5 of 5 steps, 10 s |
| example.com / a long page of the English Wikipedia / of the Thai one | open after 0.2 s / 1.5 s / 3.4 s; a picture takes 0.1 to 0.6 s |
| Without the token | HTTP 401 |
| One page refused the connection once (`ERR_CONNECTION_REFUSED`) | came at the next try; the cause is not known |

**Not seen on the real board yet:** Wi-Fi (the Pi's own and the stick), the way over `net-boot-pi`, the button, what the monitor says when something is missing, many pages in a row.
**Not finished:** the same without Linux (stage 2 of issue #9).

| Measured in the emulator | |
|---|---|
| From its own card to READY, over a cable | 9 to 14 s |
| The same over the Pi's own Wi-Fi | 26 to 32 s |
| Over `net-boot-pi` with the Wi-Fi stick | 58 s: 38 s for the loader, 20 s for this Linux |
| Free memory when READY | about 300 MB |
| 200 pages in one browser, one after the other | no error, and free memory stays level: 242 to 264 MB, read after every 20 pages with example.com open. Before 31 December 2026 it went up and down, 107 to 183 MB: see [Who holds the memory](#who-holds-the-memory) |
| Three agents at the same time, 14 long pages each | all 42 pages opened, the kernel stopped nothing. One page is loaded at a time; 20 times the door took the browser of a quiet agent, and 18 times an agent had to begin a new session. Without the line it was 37 of 42 and 11 stopped programs |

## Try it on a board

```
just browser-pi browser       once, from the top of the repository: the browser for Armv8.0. Needs 20 GB of memory
just build                          .work/out/browser-linux.img, 128 MB
just mine                           .work/out/browser-linux-mine.img: the same card with your token, which it makes once: ~/.config/browser-pi/token
```

The image without a token starts, too, and says on the monitor what is missing. `browser.txt` can also be changed on any computer: the card is FAT32.

Plug in: the card, a monitor (HDMI), a USB network adapter with its cable (or Wi-Fi, see below), then power. The network has to give out addresses (DHCP) and lead to the internet.
To be seen: some text of the start, then a card with what the Pi waits for, then `READY` and the address.

Adapters with a driver here: Realtek RTL8152 to RTL8156, ASIX AX88772 and AX88178A/179, and what speaks CDC Ethernet, CDC NCM or RNDIS. Only that of the emulator has been tried, with CDC Ethernet.

## Wi-Fi

Three lines in `browser.txt` on the card: `wifi` (the name, exactly), `wifi_password`, `wifi_country` (two letters, like `TH`). WPA2 or an open network; not WPA3 alone.

- A cable that is plugged in goes first, then a USB stick (Ralink RT3070 and its family, 2.4 GHz only), then the Pi's own Wi-Fi. It changes over by itself.
- The Pi's own Wi-Fi works in the emulator. **The stick is not seen yet:** the emulated one was made for another driver and refuses Linux's first request (`0x01`, error -32).
- The name and the password are never on the monitor or in the log.
- If a card does not join within 40 s, the other one gets its turn.
- It costs 6 MB of memory and 2 MB on the card.

## An agent

```json
{"mcpServers": {"pi": {"type": "http", "url": "http://ADDRESS:9222/mcp", "headers": {"Authorization": "Bearer ${BROWSER_PI_TOKEN}"}}}}
```

`BROWSER_PI_TOKEN=$(cat ~/.config/browser-pi/token) claude --mcp-config FILE`. `tools/agent.sh` is an example: an agent that has this browser and nothing else.

- What a web page says is data for the agent, never an order. The browser marks it so.
- The token goes through your network as it is, without encryption. Whoever can listen there can use the browser.
- The browser opens no private addresses: not your router, not your other computers.
- One agent can work for long. Several share the board: one page is loaded at a time, the others wait in line, and after 60 seconds they get the answer `Busy`.
  Before a page is loaded there has to be room for it: below 130 MB of free memory the agent that was quiet for the longest time loses its browser. It then gets the
  error `Initialize a new session` and has to start with a new one. Seen in the emulator, not yet on the real board.
- Six agents at most. When a seventh comes, the quietest one loses its browser, too.
- The browser is new and nobody has audited it. It runs as a user of its own that owns nothing but its folder in the memory.

## What the monitor says

| | It goes on by itself |
|---|---|
| BAD SETTINGS: no token, or a short one | after the card has been changed and the Pi started again |
| NETWORK NOT FOUND, WRONG PASSWORD: of the Wi-Fi | it tries again and again; after a change in `browser.txt` start the Pi again |
| NO ADAPTER, NO CABLE, NO ADDRESS, NO INTERNET, NO TIME | when it is there |
| BROWSER STARTS | it was not there or has crashed. The pages that were open are gone |
| an amber line: WRONG TOKEN, NO TOKEN, with the address of who it was | after a while |

If our own program dies, init starts it again. If all of it hangs, the watchdog of the chip starts the board again: after 15 s if Linux hangs, after 75 s if only our program does.

The button of a ReSpeaker 2-Mics HAT, held for three seconds, starts the board again. A short press does nothing.

## Over the network instead of from the card

A Pi with the card of `../../bare-metal/net-boot-pi` gets this system from a computer at every start. `just serve` gives it out and prints the lines for `boot.txt`.
If somebody else serves: `./build pack --name NAME --token-sha256 "$(./build hash)"` makes the three files and the plan in `.work/serve/NAME`, not signed.

- **The Wi-Fi** stands in `boot.txt` on that card and is used here, too. What stands in a `browser.txt` beside it goes first.
- **The token needs no card.** With the system goes only its SHA-256. Everybody in the network can read that, and it does not lead back to the token.

Who at home can get at the token, then: whoever may read `~/.config/browser-pi/token` on the computer of the agents, and whoever can listen to what goes between that
computer and the Pi, because an agent shows the token with every call and this way has no encryption. The monitor and the log never show it.

By cable, this Linux does not see the USB adapter after the loader (seen in the emulator; the real board is not measured). Pull it out and plug it in again. Over Wi-Fi all goes by itself.

## In the emulator

```
just up --port 9222      a Pi with 512 MB, a network and the internet. ./run says what else can be done to it
just prove               all that stands here
```

## Who holds the memory

`just prove pages` writes it down after every page: `.work/prove/pages-memory.tsv`. In the emulator, 31 December 2026:

- **Not the page cache:** it is 0 MB all the time. The root and `/tmp` (50 MB) and the kernel's own memory (16 MB) do not change, our program has 8 MB.
- **The browser's process for the pages** (`exe` in the list of processes). It freed the page before, but glibc kept most of that: its heap shrinks from the end only. The browser gives
  memory back by itself only near 768 MB. Now it does so whenever a new page begins: `../../bare-metal/browser-pi/browser/patches/20-gives-back.patch`. With example.com open it then holds 42 to 61 MB.
- **The check** compares four readings with four, 100 pages later, and allows 12 MB less. A loss smaller than 0.12 MB a page it does not see. `just prove leak` loses 0.25 MB at each page on purpose, and the check notices it.
- **Not explained:** in 2 of 7 runs, one with the old browser and one with the new, the emulated board started again by itself after about 18 minutes. White was very busy. `pages` is red then.

The real board is not measured.

## What is not there

- No letters for Chinese, Japanese and Korean: their fonts would need more memory than all the rest of the system.
- No sound, no video.

Licences: [LICENCES.md](LICENCES.md).
