# wasi-pi

Runs WebAssembly programs on a Raspberry Pi 3 A+, without Linux. An ordinary program for `wasm32-wasip1`, from Rust or C, runs unchanged; a few functions more give it the monitor, the
button and the network. [../net-boot-pi](../net-boot-pi) brings the system over the network, and the system fetches its programs from the same server.

**State, 28 December 2026: it works in the emulator.** Nothing of this has been on a real board.

## Try it in the emulator

```
just build                                    everything: the kernel .work/out/kernel8.img, a card, and examples/ to .work/out/programs/*.wasm
just up                                       an emulated Pi 3 A+; net-boot-pi, from its card, loads the kernel
just program .work/out/programs/hello.wasm -- you         sends it a program, and shows what that writes until its end
./run shot monitor.png                        the monitor. ./run button down, ./run log: ./run says what there is
just test                                     what needs no Pi: memory, files, the official tests of WASI
just prove                                    everything below, in emulated Pis
```

## A program of your own

```
rustc --target wasm32-wasip1 -O hello.rs
clang --target=wasm32-wasip1 -O2 -o hello.wasm hello.c          the clang of wasi-sdk
tools/program.py SERVE hello.wasm --key KEY.pem -- you          SERVE: the folder that net-boot-pi's server gives out
```

C++ that throws needs four options more, for both, compiling and linking: `-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -lunwind`. Without the second one clang makes the older kind of exceptions, and the Pi refuses
the program. C with `setjmp`: `-mllvm -wasm-enable-sjlj -mllvm -wasm-use-legacy-eh=false -lsetjmp`.

| Option of `tools/program.py` | What |
|---|---|
| `--files FOLDER` | what is in it is the folder `/` of the program, in the memory of the Pi. Without it the program has no folder |
| `--env NAME=VALUE` | its environment. What stands after `--` are its arguments |
| `--memory MB` | so much memory may it have (64) |
| `--seconds S` | it ends after so many seconds, whatever it does (0: never) |
| `--silence S` | it ends when it has asked for nothing for so long: an endless loop (30; 0: never). Whoever sleeps is not silent |
| `--ask HOST:PORT` | a server that it may ask, beside the one that it came from. Up to four |
| `--key KEY.pem` | signs it. Without a signature a Pi with a key in its `boot.txt` refuses it |

The Pi looks every half second whether there is another program, every 2 s while one runs. A new one ends the old one. After a start the last one comes again.

**How it gets to the Pi:** `SYSTEM-program/plan` on the server is a text, one word and its value in each line: `wasi-pi 1`, `system`, `name`, `run` (a number, so that the same program can
run again), `program SIZE SHA256`, `files SIZE SHA256`, `argument`, `environment`, `memory`, `seconds`, `silence`, `ask`, and at the end `signature` (Ed25519, over everything above it).
The `.wasm` is `kernel`, the files are `root`, as net-boot-pi's server knows them. A plan is refused if one line is not understood.

## What a program finds

All 46 functions of WASI preview 1 are there.

| What | How |
|---|---|
| arguments, environment | from the plan |
| clocks | `REALTIME` from the `Date` of the server; `MONOTONIC` since the start of the board; the two for the time of the processor since the start of the program, without the time that it waits |
| random numbers | ChaCha20 with a key from the generator of the chip, a new one for each program |
| input and output | the serial port. What it writes also stands on the monitor, errors in another colour. Ctrl-D ends the input |
| files | one folder, `/`, in the memory: made from the archive for each start, gone at the end |
| `poll_oneoff` | waits for clocks and for input; meanwhile the processor sleeps |
| `proc_exit` | the code stands on the monitor |

| Different from Linux | |
|---|---|
| `proc_raise` | `ENOSYS`, the only one: there are no signals |
| `sock_accept`, `sock_recv`, `sock_send`, `sock_shutdown` | `ENOTSOCK`, or `EBADF` for a number that is not open: no program ever gets a socket. For the network there is `pi.get` |
| `sched_yield`, `fd_sync`, `fd_datasync`, `fd_advise` | succeed and do nothing: there is nobody else, and no disk |
| a path that begins with `/`, or leaves the folder | `ENOTCAPABLE` |
| `path_remove_directory` of `a/..` | `EINVAL` |
| `fd_pwrite` on a file opened for appending | writes at the place that it says, as POSIX wants it. Linux appends |

## What only this one can

A module of its own, `pi`. A program that does not import it needs nothing of it. [examples/pi.rs](examples/pi.rs) and [examples/pi.h](examples/pi.h) have the functions for Rust and C.

| Function | What | Example |
|---|---|---|
| `screen` | the size of the monitor | [draw.rs](examples/draw.rs) |
| `show` | a picture, `0x00RRGGBB`. A small one gets larger by a whole number. It comes with the next turn of the monitor, never half | [draw.rs](examples/draw.rs) |
| `frame` | the moment when the next picture will be on the monitor | [frame.c](examples/frame.c) |
| `button` | is the button of the ReSpeaker HAT (GPIO 17) down, and how often was it pressed | [button.c](examples/button.c) |
| `get` | one request over HTTP: `/path` to the server that the program came from, `http://HOST:PORT/path` to one that its plan names. Up to 64 KB | [ask.rs](examples/ask.rs) |

## What a program cannot do to the board

It runs on core 1, without privileges and behind a wall: the MMU shows it only its own memory. The kernel, the network and the monitor are on core 0. So the engine does not have to be
free of faults for the board to go on.

| The program | What the monitor says, and then the board goes on |
|---|---|
| an endless loop | `stopped: for 30 s it has not asked for anything. An endless loop?` |
| takes too long | `stopped: it may run for 10 s, and no longer` |
| asks for more memory than it may have | `memory.grow` says no, and the program decides |
| divides by zero, reads outside of its memory, calls itself without an end, panics | `trap:` and what the engine says about it |
| wants a function or something else that nobody here has | `refused: missing imported function: 'env.x'`, before it begins |
| ends with a code | `ended with code 3` |
| is damaged, or no program at all | `refused:` and what the engine says about it |
| finds a fault in the engine | `a fault in the runner:` and where |

If the kernel itself hangs, the watchdog of the chip starts the Pi again, and net-boot-pi comes from the card.

## The engine

[wasm3](https://github.com/wasm3/wasm3) 0.9.2 at a fixed commit, with three small patches of ours. It interprets. [src/engine.c](src/engine.c) puts it behind [src/engine.h](src/engine.h), and that
is all that an engine has to do: `./build kernel ENGINE.a` puts another one in.

- **It takes** what Rust and clang write today for `wasm32-wasip1`: WebAssembly 2.0 without vectors, also exceptions, tail calls and several memories.
- **It refuses** vectors (`-msimd128`), garbage collection, functions with more than about 8000 variables, and in places code that nothing can reach, if no compiler would write it like that.
- **[patches/](patches)** mend two wrong answers and one crash: a number that changed while it waited, the handler of an exception, and calls without an end. Each has a test in `just prove engine`.
- **How deep calls may go:** a small function 129,000 times, one with 100 variables 4,800 times. A tail call from inside of a loop costs some of that, too: 100,000 of them run, 300,000 do not.
- **It is slow:** a program needs 11 to 35 times as many instructions as native code, 15 times on average.

[compare/README.md](compare/README.md) says how seven engines were compared, why this one comes first, and when another one should: wasmi for vectors, WARP for speed.

## What was tried

**On a real Pi 3 A+: nothing yet.**

**On this computer,** `just test`, 12 s, with wasm3 for x86: the memory of a program (400,000 random steps), its files (371,000 operations, each with the answer of Linux 7.0; before 6.19 `rename` looks at two mistakes in another order), WASI
with 6,000,000 meaningless calls, plans and archives with changed bytes, and the official tests of WASI: 72 of 72.

**In the emulator,** `just prove`, a minute and a half, five Pis at once; also from an empty folder on another computer. net-boot-pi loads the kernel, and the programs come signed over the network. 28 December 2026:

| What | Seen |
|---|---|
| an ordinary program from Rust and one from C | run, with arguments and environment; every line stands on the monitor, compared letter by letter |
| the official tests of WASI | 72 of 72, twelve after another on each Pi, without a new start. None is left out |
| another program | comes without a new kernel. After power off and on the last one comes again |
| what a program cannot do to the board | each line of the table above, and a good program after it. The one with a fault in the engine: `./build cores`, with the engine for tests |
| what we mend in the engine, or look after for it | C++ that throws, `setjmp`, a second memory, two kinds of calls without an end, and five things that nobody has: a function, a table, a memory, a global and a tag |
| 40 programs with changed bytes, and five that are none | 30 refused, 10 ran to their end; the board went on |
| a plan without a signature, with a foreign one, for another system, changed after signing; a damaged program | refused, and the monitor says why |
| the cable and the server away while a program runs; the adapter out and in again between two | the program goes on to its end; then the monitor says what is missing, and it goes on by itself |
| the Wi-Fi stick, WPA2 | a program comes |
| `once`, `draw`, `frame` | a picture just before the end still comes; 120 pictures of 320x180 in 4 s, more or less by what else this computer does; 599 pictures in 10 s, and never more than 33.3 ms from one to the next |
| typing into the serial port | comes to the program line by line, Thai letters too; Ctrl-D ends its input |
| `button`, `ask` | pressed, held, let go; the own server, one that the plan names, one that it does not name, one that is not there |

Measured there: the kernel has 1.34 MB, and a program may have 328 MB. The first program runs 1.2 to 1.8 s after the first line of the kernel; over the
Wi-Fi stick 5.8 s, for to join alone takes it 3.7. The times say nothing about a real board.

One whole run of that day had one BAD: a program saw the button go up 3.7 s late, by its own clock. The same log comes out when somebody stops the whole emulator for 3.7 s
just then (three of three times). What stopped it is not proven. In 11,920 sleeps of 10 ms none ended more than 10 ms late.

## What is open

1. **On a real Pi 3 A+, only with Nat's word:** the monitor, the button, the generator of the chip, both adapters, the watchdog, and how fast a program really is.
2. Only if it is too slow there, or if programs need vectors: another engine. That wants Circle built for a kernel of 3 MB, and net-boot-pi's build has no switch for it.
   [compare/README.md](compare/README.md) says what else it takes.

## How it is made

- **Core 0:** [main.cpp](src/main.cpp) the tasks, [network.cpp](src/network.cpp) and [http.c](src/http.c) the way to the server, [wish.c](src/wish.c) reads the plan,
  [monitor.cpp](src/monitor.cpp) and [terminal.c](src/terminal.c) the text, [program.cpp](src/program.cpp) starts and stops a program and says how it ended.
- **Core 1:** [core1.c](src/core1.c) and [enter.S](src/enter.S), the few lines that have privileges there.
- **The program's side,** a program of its own inside of the kernel, new for each start: [side.c](src/side.c), [wasi.c](src/wasi.c), [files.c](src/files.c), [heap.c](src/heap.c),
  [special.c](src/special.c), and the engine. [shared.h](src/shared.h) is all that both sides have together. The kernel believes nothing that stands there.
- There are two places of 32 MB for programs: one runs while the next one comes.
- Circle, its patches, the Wi-Fi stick, the letters and the tool box come from [../net-boot-pi](../net-boot-pi) and [../flow-os-pi](../flow-os-pi), by reference.
- Compiler and linker avoid two faults of the Cortex-A53 (Arm's errata 835769 and 843419), and `./build` looks with flow-os-pi's `tools/a53.py` whether that worked.
