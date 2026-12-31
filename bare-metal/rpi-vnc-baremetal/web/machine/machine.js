// Loads QEMU and the files of the SD card, switches the emulated Pi on, and connects it with the page: picture, keys, mouse, serial port,
// network cable. The functions _page_... are in page.c.
import { Demo } from './demo.js';
import { Cable } from './cable.js';
import { come } from './come.js';

const $ = id => document.getElementById(id);
const screen = $('screen'), power = $('power'), state = $('state'), log = $('log'), bar = $('bar');
const measured = window.measured = { pictures: 0 };            // times in ms since the click; tests read this
const size = (new URLSearchParams(location.search).get('size') ?? '1280x720').split('x').map(Number);
let listening = false;                                          // the Pi has found its keyboard and mouse
let ready = false;                                             // the Pi has the whole remote picture, and waits for a click on "Show it"
let over = false;                                              // the emulator has stopped, and does not come back
let shown;                                                     // when the remote screen came, by the visitor's clock and by the Pi's

const CARD = ['kernel8-rpi4.img', 'bcm2711-rpi-4-b.dtb', 'vnc.txt'], EMULATOR = 'qemu-system-aarch64.wasm';

// As tools/power-on.sh does it, but for -icount: the clock of the Pi goes on by 8 ns with each instruction (and by itself while the Pi has nothing
// to do). A busy computer makes the whole Pi slower, not the Pi late: otherwise it gave up on servers that had answered in time.
function command(w, h) {
  return ['-M', 'raspi4b', '-kernel', '/kernel8-rpi4.img', '-dtb', '/bcm2711-rpi-4-b.dtb', '-initrd', '/vnc.txt', '-append', 'socmaxtemp=78 ',
    '-accel', 'tcg,tb-size=64', '-icount', 'shift=3', '-global', `bcm2835-fb.xres=${w}`, '-global', `bcm2835-fb.yres=${h}`,
    '-netdev', 'hubport,id=cable,hubid=0', '-net', 'nic,model=bcm2838-genet,netdev=cable,macaddr=00:00:5e:00:53:01',
    '-device', 'qemu-xhci,id=xhci,bus=pcie.1,msi=off,msix=off,p2=1,p3=0', '-device', 'usb-hub,bus=xhci.0,port=1',
    '-device', 'usb-kbd,id=keyboard,bus=xhci.0,port=1.1', '-device', 'usb-tablet,id=tablet,bus=xhci.0,port=1.2',
    '-serial', 'file:/dev/stdout', '-monitor', 'none', '-display', 'none'];
}

// All files at the same time. All but the settings are packed, and unpacked while they come in
async function load() {
  const names = [EMULATOR, ...CARD], packed = f => f !== 'vnc.txt';
  let done = 0, trouble;
  state.textContent = 'Loading the emulator and the kernel';
  bar.value = 0;
  try {
    const answers = await Promise.all(names.map(f => come(packed(f) ? `${f}.gz` : f, e => { trouble ??= e; })));
    const sizes = answers.map(r => Number(r.headers.get('Content-Length')));
    const all = sizes.includes(0) ? 0 : sizes.reduce((n, size) => n + size);   // 0: nobody knows, a server need not say it
    const count = () => new TransformStream({
      transform(part, to) {
        done += part.length;
        to.enqueue(part);
        if (trouble) return;                                   // another file did not come: the page says why, and that stays
        if (all) bar.value = done / all; else bar.removeAttribute('value');
        state.textContent = `Loading the emulator and the kernel: ${(done / 1e6).toFixed(0)}${all ? ` of ${(all / 1e6).toFixed(0)}` : ''} MB`;
      },
    });
    return Object.fromEntries(await Promise.all(names.map(async (f, i) => {
      const counted = answers[i].body.pipeThrough(count());
      return [f, new Uint8Array(await new Response(packed(f) ? counted.pipeThrough(new DecompressionStream('gzip')) : counted).arrayBuffer())];
    })));
  } catch (e) {
    throw trouble ??= e;
  }
}

function write(line, own) {
  const at_end = log.scrollTop + log.clientHeight > log.scrollHeight - 20;
  const e = document.createElement(own ? 'i' : 'span');
  e.textContent = line + '\n';
  log.append(e);
  while (log.childElementCount > 500) log.firstChild.remove();
  if (at_end) log.scrollTop = log.scrollHeight;
}

async function start() {
  const clicked = performance.now(), since = () => Math.round(performance.now() - clicked);
  const time = name => { measured[name] ??= since(); };
  power.disabled = true;
  bar.hidden = false;
  const files = await load();
  time('loaded');
  bar.hidden = true;
  state.textContent = 'Starting the emulator';
  const { default: qemu } = await import('./qemu-system-aarch64.js');
  $('off').textContent = 'The Pi is starting';
  const pi = await qemu({
    arguments: command(...size),
    wasmBinary: files[EMULATOR],
    print: line => {
      time('serial');
      if (line.includes('PICTURE on the screen')) {
        time('desktop');
        shown = { at: performance.now(), pi: window.pi._page_clock() };
        screen.classList.add('picture');
      }
      if (line.includes('(points at a place)')) listening = true;
      if (line.includes('] the picture of ')) { time('ready'); ready = true; }
      if (line.includes('back to the desktop')) screen.classList.remove('picture');
      if (line.includes('ended after')) { ready = false; screen.classList.remove('picture'); }
      write(line.replace(/\r/g, ''));
    },
    printErr: line => {                                        // our end of the cable gets its plug right after this warning
      if (line.includes('hub 0 is not connected')) return;
      write('emulator: ' + line, true);
      if (line.startsWith('worker sent an error')) stopped();  // one of its threads has crashed
    },
    onAbort: stopped,
    preRun: [m => { for (const f of CARD) m.FS.writeFile('/' + f, files[f]); }],
  });
  time('emulator');
  window.pi = pi;
  if (over) return;
  state.textContent = 'The Pi is on. Its first picture needs a moment.';
  picture(pi, time);
  network(pi);
  hands(pi);
  let ticks = 0, silent = 0;
  setInterval(() => {                                          // QEMU can also end by itself, as with a command line that it does not like
    const now = pi._page_ticks();
    silent = now === ticks ? silent + 1 : 0;
    measured.silent = Math.max(measured.silent ?? 0, silent);
    ticks = now;
    if (silent >= 30) stopped();                               // not by the clock: a computer that slept has not lost its Pi
  }, 1000);
}

function stopped() {
  if (over) return;
  over = true;
  $('off').textContent = 'The emulator has stopped';
  $('off').hidden = false;
  $('typing').hidden = bar.hidden = true;
  state.textContent = 'The emulator has stopped. If it said why, that is below, at the serial port.';
  power.textContent = 'Load the page again';
  power.disabled = false;
}

function picture(pi, time) {
  const context = screen.getContext('2d', { alpha: false }), recent = [];
  let image, most = 0;
  const look = () => {
    if (over) return;
    requestAnimationFrame(look);
    const news = pi._page_look();
    if (news < 1 || news === 1 && !measured.picture) return;   // the Pi begins with a black picture, for seconds: that is not yet one
    const w = pi._page_width(), h = pi._page_height(), at = Number(pi._page_picture());
    if (image?.width !== w || image.height !== h) {
      screen.width = w;
      screen.height = h;
      image = context.createImageData(w, h);
    }
    image.data.set(pi.HEAPU8.subarray(at, at + w * h * 4));    // a canvas does not take memory that is shared with other threads
    context.putImageData(image, 0, 0);
    $('off').hidden = true;
    time('picture');
    measured.pictures++;
    recent.push(performance.now());
  };
  look();
  setInterval(() => {
    if (over) return;
    while (recent.length && recent[0] < performance.now() - 5000) recent.shift();
    measured.rate = recent.length / 5;
    if (!measured.picture) return;
    const there = screen.classList.contains('picture'), left = window.cable.waiting;
    most = there || ready || !left ? 0 : Math.max(most, left);     // when it is ready, that is only what has changed since
    bar.hidden = most < 1e5;                                   // less than that is only the greeting
    bar.value = most ? 1 - left / most : 0;
    state.textContent = there ? `The Pi is on. New pictures: ${measured.rate.toFixed(1)} each second.`
      : !bar.hidden ? `The first picture of the demo computer: ${((most - left) / 1e3).toFixed(0)} of ${(most / 1e3).toFixed(0)} kB have reached the Pi.`
      : ready ? 'Click the icons, drag the windows. "Show it" opens the remote screen. The Pi follows your hand a few seconds late.'
      : 'The Pi is on. It finds the demo computer after about ten seconds, on a slow or busy computer after a minute.';
  }, 1000);
}

function network(pi) {
  const u8 = pi.HEAPU8, length = at => new DataView(u8.buffer, at, 4);
  const cable = new Cable(new Demo(), frame => {
    const at = Number(pi._page_frame_to_pi());
    if (!at) return false;
    length(at).setUint32(0, frame.length, true);
    u8.set(frame, at + 4);
    pi._page_frame_send();
    return true;
  });
  window.cable = cable;
  const ticker = new Worker('ticker.js');
  ticker.onmessage = () => {
    if (over) return;
    ticker.postMessage(0);
    for (let at; (at = Number(pi._page_frame_from_pi()));) {
      const frame = u8.slice(at + 4, at + 4 + length(at).getUint32(0, true));
      pi._page_frame_done();
      cable.take(frame);
    }
    if (cable.waiting < 1e5) cable.demo.tick();
    cable.run();
  };
  ticker.postMessage(0);
}

// The numbers that Linux gives to keys, by the place on the keyboard: rows of neighbours
const CODES = {};
const row = (from, keys) => keys.split(' ').forEach((k, i) => { if (k !== '-') CODES[k] = from + i; });
const letters = s => [...s].map(c => 'Key' + c).join(' ');
row(1, 'Escape Digit1 Digit2 Digit3 Digit4 Digit5 Digit6 Digit7 Digit8 Digit9 Digit0 Minus Equal Backspace Tab');
row(16, letters('QWERTYUIOP') + ' BracketLeft BracketRight Enter ControlLeft ' + letters('ASDFGHJKL') + ' Semicolon Quote Backquote ShiftLeft Backslash');
row(44, letters('ZXCVBNM') + ' Comma Period Slash ShiftRight NumpadMultiply AltLeft Space CapsLock F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 NumLock ScrollLock');
row(71, 'Numpad7 Numpad8 Numpad9 NumpadSubtract Numpad4 Numpad5 Numpad6 NumpadAdd Numpad1 Numpad2 Numpad3 Numpad0 NumpadDecimal - - IntlBackslash F11 F12');
row(96, 'NumpadEnter ControlRight NumpadDivide - AltRight - Home ArrowUp PageUp ArrowLeft ArrowRight End ArrowDown PageDown Insert Delete');
row(125, 'MetaLeft MetaRight ContextMenu');

// Letters without keys, from the keyboard on a phone: the keys that somebody with a US keyboard would press
const TYPED = {};
const typed = (codes, plain, shifted) => codes.split(' ').forEach((c, i) => { TYPED[plain[i]] = [c]; if (shifted) TYPED[shifted[i]] = ['ShiftLeft', c]; });
typed(letters('ABCDEFGHIJKLMNOPQRSTUVWXYZ'), 'abcdefghijklmnopqrstuvwxyz', 'ABCDEFGHIJKLMNOPQRSTUVWXYZ');
typed('Digit1 Digit2 Digit3 Digit4 Digit5 Digit6 Digit7 Digit8 Digit9 Digit0 Minus Equal BracketLeft BracketRight Backslash Semicolon Quote Backquote Comma Period Slash',
  "1234567890-=[]\\;'`,./", '!@#$%^&*()_+{}|:"~<>?');
typed('Space Enter Backspace Tab', ' \n\b\t');

function hands(pi) {
  const KEY = 0, POINT = 1, BUTTON = 2;                        // as in page.c
  const waiting = [], held = new Set(), soft = $('soft');
  // For half a second after the change to the demo computer the Pi takes no clicks and no keys: a second click on "Show it" was not for that
  // one. Here its half second can take some of ours, so what comes later than ours waits for its end
  const wait = at => shown && at > shown.at + 500 && pi._page_clock() - shown.pi < 520;
  // The Pi takes them as fast as it can, and nothing may get lost: a key that never goes up is typed for ever
  const give = () => {
    while (waiting.length && !over && !(waiting[0].event[0] !== POINT && wait(waiting[0].at)) && pi._page_event(...waiting[0].event)) waiting.shift();
  };
  const put = (what, a, b, c = 0, d = 0) => {
    if (!listening) return;                                    // as on a real Pi: nobody has seen it
    if (what === POINT && waiting.at(-1)?.event[0] === POINT) waiting.pop();
    waiting.push({ event: [what, a, b, c, d], at: performance.now() });
    give();
  };
  setInterval(give, 20);
  const key = (code, down) => {
    if (!CODES[code]) return false;
    down ? held.add(code) : held.delete(code);
    put(KEY, CODES[code], down ? 1 : 0);
    return true;
  };
  screen.addEventListener('keydown', e => {
    if (e.code === 'Escape') return screen.blur();
    if (e.repeat || key(e.code, true)) e.preventDefault();
  });
  screen.addEventListener('keyup', e => { if (key(e.code, false)) e.preventDefault(); });
  const release = () => { for (const code of [...held]) key(code, false); };
  screen.addEventListener('blur', release);

  // A phone opens its keyboard only for a text field
  $('typing').hidden = false;
  $('typing').onclick = () => soft.focus({ preventScroll: true });
  const type = text => {
    for (const c of text) {
      const codes = TYPED[c] ?? [];
      for (const code of codes) key(code, true);
      for (const code of codes.toReversed()) key(code, false);
    }
  };
  for (const down of [true, false]) {
    soft.addEventListener(down ? 'keydown' : 'keyup', e => {   // it may be a real keyboard; 229: "the text comes by itself"
      if (e.keyCode !== 229 && (e.repeat || key(e.code, down))) e.preventDefault();
    });
  }
  soft.addEventListener('beforeinput', e => {
    type(e.inputType === 'deleteContentBackward' ? '\b' : e.inputType === 'insertLineBreak' ? '\n' : e.data ?? '');
    e.preventDefault();
  });
  soft.addEventListener('blur', release);
  const point = e => {
    const r = screen.getBoundingClientRect(), at = (v, from, size) => Math.max(0, Math.min(32767, Math.round((v - from) / size * 32767)));
    put(POINT, at(e.clientX, r.left, r.width), at(e.clientY, r.top, r.height), 32767, 32767);
  };
  screen.addEventListener('pointermove', point);
  screen.addEventListener('pointerdown', e => { if (document.activeElement !== soft) screen.focus(); screen.setPointerCapture(e.pointerId); point(e); put(BUTTON, e.button, 1); e.preventDefault(); });
  screen.addEventListener('pointerup', e => { point(e); put(BUTTON, e.button, 0); });
  screen.addEventListener('pointercancel', () => put(BUTTON, 0, 0));
  screen.addEventListener('contextmenu', e => e.preventDefault());
  screen.addEventListener('wheel', e => {
    const button = e.deltaY < 0 ? 3 : 4;
    put(BUTTON, button, 1);
    put(BUTTON, button, 0);
    e.preventDefault();
  }, { passive: false });
}

power.addEventListener('click', () => over ? location.reload() : start().catch(e => {
  bar.hidden = true;
  power.disabled = !!window.pi && !over;
  $('off').textContent = 'The power is off';
  state.textContent = `This did not work: ${e.message ?? e}`;
  console.error(e);
}));
const [w, h] = size;
if (!(size.length === 2 && w >= 640 && h >= 400 && w <= 1920 && h <= 1080 && w % 2 === 0 && h % 2 === 0)) {
  power.disabled = true;
  state.textContent = 'The size in the address of this page must be like ?size=800x450: even numbers, from 640x400 to 1920x1080.';
}
async function threads() {                                      // a browser gives them only to a page with two headers from its server
  if (crossOriginIsolated) return delete sessionStorage.headers;
  power.disabled = true;
  if (!navigator.serviceWorker || sessionStorage.headers) return false;
  sessionStorage.headers = 'asked for';                        // once, not for ever
  await navigator.serviceWorker.register('headers.js');        // its server does not send them: from the next load on, this adds them
  await navigator.serviceWorker.ready;
  location.reload();
  return new Promise(() => {});
}
if (!await threads().catch(() => false)) {
  state.textContent = 'The browser gives this page no threads. Open it over https, or with serve.py on the computer it lies on. If it is open that way already, its server has to send the headers Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy itself.';
}
