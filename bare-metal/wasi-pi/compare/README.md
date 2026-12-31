# How the engine was chosen

**The choice, 28 December 2026: wasm3 first.** It is small, it is C that we can mend ourselves, and it runs C++ with exceptions and C with `setjmp`. wasmi and WARP are faster, but refuse those.

**By the numbers it is not the best one.** Two others can take over. Each does its job behind [../src/engine.h](../src/engine.h):

- **wasmi,** if programs need vectors, or if wasm3 shows more faults. It needs 28 % fewer instructions, and we found no wrong answer in it. It ran in our kernel, too, as a trial.
- **WARP,** from BMW, if wasm3 is too slow on the real board. It compiles a program on the Pi itself, and then needs 5.6 times fewer instructions.

**wasm3 gave two wrong answers to valid programs.** We found both on this day and mend them in [../patches](../patches). With them, of 12,108 random programs that it takes each one was right.

**All numbers come from the emulator,** and they count instructions, not time. Nothing of this has been on a real board.

## Side by side

|  | Slower than native code | To load `hello-cpp` | Its code | Memory for itself |
|---|---|---|---|---|
| **wasm3**, interpreter | 15.3 (11.1 to 34.9) | 54 M | 205 KB | 1953 KB |
| **WARP**, compiles on the Pi | 2.7 (1.5 to 7.5) | 127 M | 309 KB | 1096 KB |
| wasmi, interpreter | 11.0 (7.3 to 33.2) | 12 M | 1339 KB | 550 KB |
| Silverfir-nano, compiles on the Pi | 2.9 (1.2 to 9.9) | 1036 M | 1513 KB | 3508 KB |
| Silverfir-nano, interpreter | 9.5 (5.1 to 23.2) | 61 M | 848 KB | 3744 KB |
| WAMR, fast interpreter | 19.2 (13.0 to 51.6) | 61 M | 239 KB | 1950 KB |
| WAMR, classic interpreter | 43.0 (28.4 to 102.4) | 19 M | 156 KB | 1386 KB |
| toywasm, interpreter | 96.9 (56.4 to 221.3) | 15 M | 207 KB | 241 KB |
| Wasmtime, compiled beforehand on another computer | 2.7 (1.6 to 8.3) | 1 M | 479 KB | 1537 KB |

|  | Tests of 2.0 | Vectors | Tail calls | Exceptions | Broken files: crashes |
|---|---|---|---|---|---|
| **wasm3** | 24654 of 24686 | no | all | 35 of 43 | 0 |
| **WARP** | 21889 of 24853 | no | 60 of 110 | no | 0 |
| wasmi | all | all | all | no | 0 |
| Silverfir-nano, compiles on the Pi | all | all | all | all | 2 |
| Silverfir-nano, interpreter | all | no | all | all | 2 |
| WAMR, fast interpreter | 24208 of 24687 | all | no | no | 0 |
| WAMR, classic interpreter | 24208 of 24687 | no | no | no | 0 |
| toywasm | all, 2 files crash it | all | all | 37 of 44 | 0 |
| Wasmtime | all | all | all | all | 0 |

Random programs:

|  | 1.0, as compilers write it | 1.0, everything that is allowed | 2.0, as compilers write it | 2.0 with vectors, as compilers write it | exceptions |
|---|---|---|---|---|---|
| programs that ran | 7774 | 784 | 1875 | 1876 | 1920 |
| **wasm3** | all right | 527 right, 257 refused | all right | 12 right, 1864 refused | all right |
| the same without our patches | 7773 right, 1 wrong | 527 right, 257 refused | all right | 12 right, 1864 refused | 784 right, 1133 wrong, 3 crash or hang |
| **WARP** | 7766 right, 8 another trap | 783 right, 1 another trap | 1 right, 1874 refused | 1 right, 1875 refused | 1920 refused |
| wasmi | all right | all right | all right | all right | 1920 refused |
| Silverfir-nano, compiles on the Pi | 7751 right, 1 another trap, 17 wrong, 5 refused | 782 right, 2 wrong | 1864 right, 9 wrong, 2 refused | 1685 right, 2 another trap, 15 wrong, 1 crash or hang, 173 refused | 426 right, 9 another trap, 1485 wrong |
| Silverfir-nano, interpreter | all right | 783 right, 1 refused | 1871 right, 4 wrong | 13 right, 1863 refused | all right |
| WAMR, fast interpreter | 7771 right, 3 wrong | 779 right, 5 wrong | all right | 1875 right, 1 wrong | 1920 refused |
| WAMR, classic interpreter | all right | all right | all right | 7 right, 1869 refused | 1920 refused |
| toywasm | all right | all right | all right | all right | all right |

- **Slower than native code:** how many instructions the engine needs for each one of the same program compiled by GCC. The mean of six programs, and from the best to the worst.
- **To load:** instructions until `hello-cpp`, a C++ program of 247 KB, can begin. The processor of a Pi 3 A+ has 1400 million clock cycles in a second. wasmi translates a function when it is first
  called; all of them at once would be 44 M and 1040 KB.
- **Memory for itself:** at the most, without the memory of the program.
- **Tests:** the official ones of WebAssembly, those that one module alone can answer. No: the engine refuses such programs. A few tests pass all the same, for they want a faulty one refused.
- **Random programs:** the same calls to each engine, compared with Wasmtime. Another trap: the program ends at the same place with the same memory, but for another reason. Wrong: another value.
  Refused: the engine does not know something in the program.
- wasm3 and WARP are measured with our patches, the others as they come.

## Why wasm3 first

- **Exceptions.** A program that needs them cannot be compiled without them: C++ that throws, or C with `setjmp`, such as Lua. wasmi and WARP refuse it. Vectors a compiler can leave out.
- **It is small, and we can mend it.** 26,000 lines of C that we compile, 0.2 MB of machine code, under the MIT licence. Each of the faults below took a few lines.
- **With our patches it is right,** as far as we have looked. Of the official tests of 2.0 it fails 32: in 31 one bit of a NaN is another one, and one table is larger than it allows. Of those with
  exceptions it fails 8: two faulty modules that it takes, and one module with a type that it does not know, with its five calls.
- **It is proven here:** all of `just prove` runs with it, and 345 KB of the 2 MB that Circle gives a kernel are still free.

What speaks against it:

- **Three faults, found by us on 28 December 2026,** and there may be more. [../patches](../patches) says what each one is:

  | | |
  |---|---|
  | `number` | a wrong number, when a block gets a parameter that also waits further down the stack. One of 7774 random programs found it. No compiler that we tried writes such blocks |
  | `regions` | the wrong handler of an exception ran. Most C++ programs that throw an object failed, and 1136 of 1920 random programs with exceptions |
  | `stack` | two kinds of calls without an end ran against the wall instead of ending as a trap |

- **It is slow.** A picture of 320 x 240, each pixel computed, costs it 22 million instructions; wasmi 14 million, WARP 4 million, native code 1.7 million. Reckoned, not measured: enough for moving
  pictures of that size, not for the whole monitor.
- **No vectors.** A program compiled with `-msimd128` is refused.
- **It refuses some odd code:** 257 of the 784 random programs that may have code after a jump. We have seen none like that from a compiler.
- **One person keeps it.** From September 2024 to June 2026 nothing happened, since then there were 104 changes.
- **Its past.** We know of 19 faults with a CVE number, the last ones from 2025. We ran the 82 public files that once broke it, among them those of all three from 2025: none does any harm to
  this commit, also with AddressSanitizer. Here an engine sits behind a wall: a fault in it ends the program, not the board.

## wasmi, the other good one

**Tried in our kernel, in the emulator only.** [engines/wasmi/kernel.c](engines/wasmi/kernel.c) puts it behind `src/engine.h`, and says how to do it again.

- **It passed** all 72 official tests of WASI, and what we ran of the rest of the proof: ordinary programs, files, traps, 45 damaged programs, the monitor, the button, requests to a server.
- **It takes** programs compiled with `-msimd128`.
- **Calls in each other** end after 1000. That is a setting.

What it takes to change over:

- **A larger kernel:** 2.46 MB instead of 1.34. Circle has to be built for it, with `--kernel-max-size 3`; net-boot-pi's build of Circle, which we use, stops at 2 MB. net-boot-pi itself loads up to
  200 MB. (Until the evening of 28 December 2026 this page said that it does not, and that this speaks against wasmi. That was wrong.)
- **Or a smaller wasmi,** without vectors: 0.8 MB at full speed; 0.6 MB with 12.5 instructions for a native one, still 43 KB too large for 2 MB; 0.5 MB with 25, which fits.
- **No exceptions,** and Rust in the build of the kernel, with the packages that `engines/wasmi/Cargo.lock` names.

## WARP, the fast one

It needs from us: a call into the kernel that makes written pages executable, C++ with exceptions in the program's side, and the patches in [engines/warp](engines/warp). Beside wasm3 it wants the
larger Circle, too: both together would leave only 30 KB.

| Patch | |
|---|---|
| `saturating` | the conversions that Rust and clang use today. It does not have them |
| `unreachable` | a loop or an `if` with parameters in code that nothing can reach, also behind a condition that is a constant: its compiler did not come to an end, or crashed |
| `overlap` | two data segments that overlap: the first one won, not the last |
| `wall` | no check of its own where the MMU does it. Only for a look at the speed: 2.2 instructions for a native one instead of 2.7 |

With them it had no wrong value in the 8,560 random programs that it takes; nine ended with another trap. It refuses vectors, exceptions, passive data and most of what 2.0 can do with tables, but
it took all 72 official WASI programs. What it refuses, wasm3 could take, except vectors.

## Why not another one

| Engine | |
|---|---|
| Wasmtime, compiled beforehand | As fast as WARP, and takes everything. But the Pi shall take a plain `.wasm`. Otherwise the computer that puts a program on the server needs the same Wasmtime with the same settings, the program gets 5 to 8 times as large, and core 1 needs executable pages for it, as with WARP |
| Silverfir-nano | The only other one that is faster than wasm3 and also takes exceptions. Its interpreter gave a wrong number in 4 random programs; in the two that we looked into, a reference that nobody had set was not null. Its compiler gave wrong answers in 1528, most of them with exceptions. There we did not look for the reason. It also loads eight times as long as WARP. Both abort on 2 of the broken files, and have 4 and 7 times as much code as wasm3. One author, public since February 2026 |
| WAMR | Its fast interpreter is slower than wasm3, and gave a wrong number in 9 random programs. The classic one was right, but is nearly three times slower than wasm3, and has no vectors. Compiled beforehand it does not run here yet: none of the eight programs gives its result, three stop with a trap and five write nothing. The reason was not looked for |
| toywasm | Needs the least memory, takes nearly everything, and answered every random program right. But it is six times slower than wasm3 |

About thirty more were left out before: for another processor, only with an operating system, given up, or with a licence that does not fit.

## Licences and care

| | Licence | Who keeps it, on 28 December 2026 | Known faults |
|---|---|---|---|
| [wasm3](https://github.com/wasm3/wasm3) 0.9.2, `28ecb9af` | MIT | one person, last change 29 September 2026 | above |
| [WARP](https://github.com/wasm-ecosystem/wasm-compiler) 5.0.0 and four changes, `25277225` | Apache-2.0 | two people, four have written in it, last change 28 December 2026; public since September 2025 | nothing published; ours, above |
| [wasmi](https://github.com/wasmi-labs/wasmi) 2.0.6, `73043945` | MIT or Apache-2.0 | last change 26 December 2026 | three advisories, one critical, each with a repaired version |
| [Silverfir-nano](https://github.com/mbbill/Silverfir-nano) 0.7.0, `d3e4edec` | MIT or Apache-2.0 | one person, last change 12 November 2026 | nothing published; ours, above |
| [WAMR](https://github.com/wasm-micro-runtime/wasm-micro-runtime) 2.4.6, `0fa42119` | Apache-2.0 with LLVM exceptions | many people; its release is 428 changes behind | 17 advisories, two critical |
| [toywasm](https://github.com/yamt/toywasm) 76.0.0, `0462f000` | BSD-2-Clause | one person, last change 8 October 2026 | nothing published |
| [Wasmtime](https://github.com/bytecodealliance/wasmtime) 52.0.1, `f2806c6e` | Apache-2.0 with LLVM exceptions | the Bytecode Alliance, last change 24 December 2026 | 118 advisories, nine critical |

All of these licences go together with the GPL-3.0 of the kernel. What we found in the engines has been told to nobody: that needs Nat's word.

## Random programs

`just wasi-pi white PATIENCE=20 dice [WAY ...]`, after `compare`. PATIENCE: after so many seconds of silence a program counts as hanging. 4, if nothing is said, are too few for a computer with much to do.

- **The programs:** 12,640 modules from `wasm-tools smith`, always the same ones, and 1,920 from `dice.py` itself: try regions in each other, with throws, branches, loops and calls in them.
- **What happens:** each engine runs them in the emulator. Ten calls to five functions, each in a new module with its memory full of numbers. Afterwards the result, the whole memory and the global
  variables have to be the same as with Wasmtime.
- **What it cannot say:** one program does little. If eleven operations of wasm3 are wrong on purpose, 859 of the 7774 programs of the first set notice it, so a single rare fault can still slip
  through. ([engines/wasm3/wrong.patch](engines/wasm3/wrong.patch) says how to repeat that.) The official tests look at each operation by itself: "it is right" needs both.
- **How deep calls may go** is not laid down. A call in which one of the two engines has a full stack does not count.
- **Code after a jump** is only in "everything that is allowed". Compilers do not write it.

## How it was measured

Every engine runs on the same processor without an operating system, with the same programs, the same host functions and the same official tests:
`just wasi-pi compare [ENGINE ...]`. Tables: `.work/out/compare/results.md`, everything: `results.json`. [tables.py](tables.py) makes those of this page.

- **The processor:** QEMU's machine `virt` with a Cortex-A53, Arm's compiler for programs without an operating system, newlib for `memcpy` and its like.
- **What gets counted:** instructions (`-icount shift=0`), so it is the same number each time, on every computer. **Not time:** what a wrong guess of the next jump or a
  miss of the cache costs on a real Cortex-A53 is not in it.
- **The programs:** `programs/`, compiled with wasi-sdk or Rust for `wasm32-wasip1` and, for comparison, with GCC for the processor itself. A result counts only if the output is
  the right one.
- **The official tests:** of the WebAssembly specification, at 2.0 and 3.0. `spec.py` says what is left out.
- **Broken files:** 3200 modules with a few changed bytes, always the same ones. Crash: the processor took an exception.

## An engine more

1. A line in `sources`: name, repository, commit. `./build` fetches it into `.work/sources/NAME`, which nobody changes.
2. `engines/NAME/`:
   - `build`: runs in the tool box, without a network, in an empty folder of its own. It leaves one `WAY.a` for each way to run the engine that is worth a column
     (for example the plain and the fast interpreter). In each: the engine, and [engine.h](engine.h) for it. From outside it gets `CC CXX AR FLAGS SOURCES LAB HERE`.
     `FLAGS` have to be in every compilation, for they avoid two faults of the processor; `/flow/tools/a53.py` looks whether it worked.
   - `fetch`, if it needs more, like Rust's crates: runs before, with a network. Only downloads that are fixed by a checksum or a `Cargo.lock`.
   - `prepare WAY IN.wasm OUT`, if a way of running cannot read a module but something made from it beforehand. With a file `prepare-tests` that can be executed the
     official tests go through it, too.
   - `*.patch`, if the engine needs a change. Into a copy, never into `.work/sources`.
   - `virt.ld`, if its program needs another layout than [virt.ld](virt.ld).
3. As the engine's own people build a release: their options for speed, checks on. Nothing switched off that keeps a program inside of its memory.
4. `just wasi-pi compare NAME`, and then `dice NAME`. Look at each wrong answer before you blame the engine: with toywasm all of them were the fault of our adapter.
