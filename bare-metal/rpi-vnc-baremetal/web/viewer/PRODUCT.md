# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Stack
Static HTML, CSS and JavaScript with WebAssembly built by Emscripten. No framework (chosen by the builder, not asked).

## Users
Curious makers: people from maker groups and readers of the book, mostly on a phone and without a Raspberry Pi at hand. They want to see the system start and to play with it within seconds. Developers who ask how it is built come second.

## Product Purpose
Cat Lab OS (repository rpi-vnc-baremetal) turns a Raspberry Pi 4 into a screen for a remote computer, without Linux: the program is the whole system. The browser version lets people try it before they own the hardware. It succeeds when a visitor sees it start, reaches the picture, and types or draws in it.

## Positioning
The page runs the viewer's own source, compiled to WebAssembly, and not a video or an imitation of it. A second page tries to boot the unchanged Raspberry Pi kernel in an emulated Pi inside the browser (an experiment, not yet shown to work).

## Operating Context
- On a real Pi: a card, a network cable, a monitor, USB keyboard and mouse, and one settings file, vnc.txt.
- The system goes through four steps to a picture: cable, address, server, picture. It says in plain words when one of them fails.
- In the browser, the page itself plays the network, the USB devices and the VNC server. Keys and pointer still go through the system's own code.

## Capabilities and Constraints
- Planned home: GitHub Pages. So: plain files, no server part, no special headers for the viewer page, no requests to other hosts. Nothing is published before the owner says so.
- The real-kernel page uses threads and needs cross-origin isolation headers; where it can live is undecided.
- Must work by touch as well as with keyboard and mouse. The focus of the keyboard needs a visible way out.
- Shown so far in QEMU only. No test on a real Raspberry Pi 4 yet; never claim one.
- Temperature and load in the browser are not those of a Pi and must not look like it.
- Terms: "Cat Lab OS", "the viewer", "vnc.txt", "panel" (Ctrl+Alt+S).

## Brand Commitments
- The name Cat Lab OS and its Siamese kitten.
- A Mac-like desktop is the system's own look.
- Pictures of the kitten are made by AI and are labelled so. Whether they may be public is undecided.

## Evidence on Hand
- The system's own pictures (src/pi/art.S, tools/make-art.py) and its drawn letters and icons (src/core/shapes.c).
- The waiting words for every state (src/core/waiting.c).
- No testimonials, user numbers or speed comparisons with a real Pi exist; do not invent any.

## Product Principles
1. The running system is the show; the page around it stays out of its way.
2. Say what is real and what the page plays, in one plain sentence.
3. Something to see at once, something to do within seconds.
4. A failure is part of the show: pulling the cable must explain itself and recover.

## Accessibility & Inclusion
Usable on small phones and with a keyboard alone. Respect reduced motion in the page around the screen. The state of the system is also available as text (the log).
