// The page around the monitor: power, buttons, and the visitor's hands as reports of a USB keyboard and a USB tablet.
import create from './viewer.js';
import { Board, Network } from './board.js';
import { Demo } from './demo.js';

const $ = id => document.getElementById(id);
const screen = $('screen'), log = $('log');
const demo = new Demo(), network = new Network(demo);
let machine = null, board = null;                              // the running program, and the hardware around it

// ---- the serial port

function print(line, ours) {
  const low = log.scrollHeight - log.scrollTop - log.clientHeight < 30;
  const one = document.createElement(ours ? 'i' : 'span');
  one.textContent = line + '\n';
  log.append(one);
  if (log.childElementCount > 400) log.firstElementChild.remove();
  if (low) log.scrollTop = log.scrollHeight;
}

network.complain = line => print(line, true);

// ---- power. Each start is a new copy of the program with new memory, as on the Pi

let code;                                                      // compiled once
const program = () => code ??= fetch(new URL('viewer.wasm', import.meta.url)).then(r => {
  if (!r.ok) throw Error(`viewer.wasm: ${r.status}`);
  return r.arrayBuffer();
}).then(b => WebAssembly.compile(b));

const START = 0, DESKTOP = 1, REMOTE = 2;                      // as in pi.h
let shows = START;                                             // what is on the monitor
let starts = 0;
async function powerOn() {
  const start = ++starts, compiled = await program();
  if (start !== starts) return;                                // somebody was faster with the button
  const card = new TextEncoder().encode($('file').value).subarray(0, 65536);
  network.restart();
  const parts = new Board(screen, line => print(line), network);
  const made = await create({
    board: parts,
    instantiateWasm(imports, done) { WebAssembly.instantiate(compiled, imports).then(i => done(i, compiled)); return {}; },
  });
  if (start !== starts) return;
  made.HEAPU8.set(card, Number(made._card_at()));
  made._power_on(card.length);
  hands.forget();
  board = parts;
  machine = made;
  $('off').hidden = true;
  $('power').textContent = 'Power off';
  tell();
}

function powerOff() {
  starts++;
  machine = board = null;
  shows = START;
  screen.classList.remove('pointer');
  if (network.busy) network.hangUp();
  $('off').hidden = false;
  $('power').textContent = 'Power on';
  tell();
}

function frame() {
  requestAnimationFrame(frame);
  if (!machine) return;
  demo.tick();
  board.before();
  try {
    machine._turn();
  } catch (e) {                                                // on the Pi, the watchdog starts it again
    console.error(e);
    powerOff();
    print(`The program has stopped: ${e.message}`, true);
    setTimeout(powerOn, 2000);
    return;
  }
  board.after();
  const now = machine._on_screen();
  // The desktop and the demo computer draw a pointer themselves. Whether a real computer does, nobody knows
  screen.classList.toggle('pointer', now === DESKTOP || (now === REMOTE && demo.watched && !network.relay));
  if (now !== shows) shows = now, tell();
}

// ---- keyboard: the browser's names of the keys, and their numbers in USB's table

const usages = { Enter: 0x28, Backspace: 0x2a, Tab: 0x2b, Space: 0x2c, Minus: 0x2d, Equal: 0x2e, BracketLeft: 0x2f, BracketRight: 0x30,
  Backslash: 0x31, Semicolon: 0x33, Quote: 0x34, Backquote: 0x35, Comma: 0x36, Period: 0x37, Slash: 0x38, PrintScreen: 0x46, ScrollLock: 0x47,
  Pause: 0x48, Insert: 0x49, Home: 0x4a, PageUp: 0x4b, Delete: 0x4c, End: 0x4d, PageDown: 0x4e, ArrowRight: 0x4f, ArrowLeft: 0x50,
  ArrowDown: 0x51, ArrowUp: 0x52, NumpadDivide: 0x54, NumpadMultiply: 0x55, NumpadSubtract: 0x56, NumpadAdd: 0x57, NumpadEnter: 0x58,
  NumpadDecimal: 0x63, IntlBackslash: 0x64, ContextMenu: 0x65 };
for (let i = 0; i < 26; i++) usages['Key' + String.fromCharCode(65 + i)] = 4 + i;
for (let i = 0; i < 10; i++) usages['Digit' + (i + 1) % 10] = 0x1e + i, usages['Numpad' + (i + 1) % 10] = 0x59 + i;
for (let i = 1; i <= 12; i++) if (![5, 11, 12].includes(i)) usages['F' + i] = 0x39 + i;                  // those three stay the browser's
const modifiers = { ControlLeft: 1, ShiftLeft: 2, AltLeft: 4, ControlRight: 16, ShiftRight: 32, AltRight: 64 };
const CAPS = 0x39, NUM = 0x53;

const hands = {
  mods: 0, keys: [], locks: {},
  forget() { this.mods = 0; this.keys = []; this.locks = { [CAPS]: false, [NUM]: true }; },            // as keys.c begins
  report(mods = this.mods, keys = this.keys) {
    const k = i => keys[i] ?? 0;
    machine?._usb_report(1, 8, mods | k(0) << 16 | k(1) << 24, k(2) | k(3) << 8 | k(4) << 16 | k(5) << 24);
  },
  tap(mods, key) { this.report(mods, [key]); this.report(0, []); },
  release() { this.mods = 0; this.keys = []; this.report(); },
  // Num Lock and Caps Lock may have changed while we did not look, and a Mac tells of them in its own way: press ours until it agrees
  lock(key, on) {
    if (this.locks[key] === on) return;
    this.locks[key] = on;
    this.report(this.mods, [...this.keys.slice(0, 5), key]);
    this.report();
  },
  event(e, down) {                                             // true: it was for the screen
    const mod = modifiers[e.code], key = usages[e.code];
    if (!mod && !key) return e.code === 'CapsLock' || e.code === 'NumLock';
    if (e.metaKey) return false;                               // a shortcut of the browser on a Mac, which never says that the key went up
    if (e.repeat) return true;                                 // the viewer repeats keys itself
    this.lock(CAPS, e.getModifierState('CapsLock'));
    if (!/Mac|iP/.test(navigator.platform)) this.lock(NUM, e.getModifierState('NumLock'));
    if (key && !e.shiftKey === !!(this.mods & 0x22)) this.mods = this.mods & ~0x22 | (e.shiftKey ? 2 : 0);    // it went down before the click
    if (mod) this.mods = down ? this.mods | mod : this.mods & ~mod;
    else this.keys = this.keys.filter(k => k !== key).concat(down ? key : []).slice(-6);
    this.report();
    return true;
  },
  // Letters without keys, from the keyboard on a phone: what somebody with a US keyboard would press
  type(text) {
    const plain = "1234567890\n\x1b\b\t -=[]\\\0;'`,./", shifted = '!@#$%^&*()\0\0\0\0\0_+{}|\0:"~<>?';
    for (const c of text) {
      const letter = c.toLowerCase().charCodeAt(0) - 97, at = c === '\0' ? -1 : plain.indexOf(c), high = shifted.indexOf(c);
      if (letter >= 0 && letter < 26) this.tap(c === c.toLowerCase() ? 0 : 2, 4 + letter);
      else if (at >= 0) this.tap(0, 0x1e + at);
      else if (high >= 0) this.tap(2, 0x1e + high);
    }
  },
};

for (const [name, down] of [['keydown', true], ['keyup', false]]) {
  screen.addEventListener(name, e => {
    if (e.code === 'Escape') {                                 // the desktop closes its menu; the remote computer never gets it
      if (down && shows === DESKTOP) hands.tap(0, 0x29);
      if (down) screen.blur();
      return;
    }
    if (hands.event(e, down)) e.preventDefault();
  });
  $('soft').addEventListener(name, e => {
    if (e.code && e.keyCode !== 229 && hands.event(e, down)) e.preventDefault();
  });
}
$('soft').addEventListener('beforeinput', e => {
  if (e.inputType === 'deleteContentBackward') hands.type('\b');
  else if (e.inputType === 'insertLineBreak') hands.type('\n');
  else if (e.data) hands.type(e.data);
  e.preventDefault();
});

function tell() {                                              // who has the keyboard
  const soft = document.activeElement === $('soft'), taken = soft || document.activeElement === screen;
  const touch = matchMedia('(any-pointer: coarse) and (hover: none)').matches;           // a phone opens its keyboard only for a text field: not for the screen
  $('focus').firstElementChild.textContent = !machine ? 'Switch the power on to start.'
    : shows === START ? 'It is starting.'
    : shows === DESKTOP ? `${touch ? 'Tap' : 'Click'} the icons, drag the windows. "Show it" opens the remote screen.`
    : soft ? 'What you type goes to the screen.'
    : touch ? 'Draw with a finger. To type, tap Keyboard.'
    : taken ? 'The screen has your keyboard. Press Esc to get it back.' : 'Click the screen to give it your keyboard.';
  $('release').hidden = !taken || !machine;
  $('desk').textContent = shows === DESKTOP ? 'Remote screen' : 'Desktop';
  $('desk').disabled = shows === START;
}
for (const e of [screen, $('soft')]) {
  e.addEventListener('focus', tell);
  e.addEventListener('blur', () => { hands.release(); tell(); });
}
$('release').onclick = () => document.activeElement?.blur();
$('release').onpointerdown = e => e.preventDefault();          // the focus must not go before the click has come

// ---- mouse, pen and finger: a tablet that points at a place

let turned = 0;                                                // of the wheel: less than one step
function point(e, wheel = 0) {
  const r = screen.getBoundingClientRect();
  const part = (v, size) => Math.round(Math.max(0, Math.min(1, v / size)) * 32767);
  const x = part(e.clientX - r.left, r.width), y = part(e.clientY - r.top, r.height), buttons = e.buttons & 7;
  machine?._usb_report(0, 6, buttons | x << 8 | y << 24, y >> 8 | (wheel & 255) << 8);
}
for (const name of ['pointerdown', 'pointermove', 'pointerup']) {
  screen.addEventListener(name, e => {
    if (!e.isPrimary) return;
    if (name === 'pointerdown') {
      screen.setPointerCapture(e.pointerId);
      if (document.activeElement !== $('soft')) screen.focus({ preventScroll: true });
      e.preventDefault();
    }
    point(e);
  });
}
// Outside of the screen the browser has a pointer of its own: so ours goes, as if the mouse was unplugged. The same when the browser takes
// a finger away from us, to move the page: its button goes up, but that is no click
for (const name of ['pointerleave', 'pointercancel'])
  screen.addEventListener(name, e => { if (e.isPrimary) machine?._usb_report(0, 0, 0, 0); });
screen.addEventListener('contextmenu', e => e.preventDefault());
screen.addEventListener('wheel', e => {
  if (document.activeElement !== screen) return;               // then it moves the page
  e.preventDefault();
  turned -= e.deltaY * [1, 33, 400][e.deltaMode] / 100;
  const steps = Math.trunc(turned);
  turned -= steps;
  if (steps) point(e, Math.max(-20, Math.min(20, steps)));
}, { passive: false });

// ---- the buttons

$('cable').onclick = () => {
  network.cable = !network.cable;
  $('cable').textContent = network.cable ? 'Pull the cable out' : 'Put the cable in';
  print(network.cable ? 'You put the cable in' : 'You pulled the cable out', true);
};
$('server').onclick = () => {
  demo.on = !demo.on;
  $('server').textContent = demo.on ? 'Switch the server off' : 'Switch the server on';
  print(demo.on ? 'You switched the VNC server on' : 'You switched the VNC server off', true);
};
$('desk').onclick = () => {
  if (shows === DESKTOP) machine?._show_remote();
  else hands.tap(1 | 4, usages.KeyD);
};
$('panel').onclick = () => hands.tap(1 | 4, usages.KeyS);      // the panel belongs to the viewer: only it knows whether it is there
$('power').onclick = () => {
  if (machine) {
    powerOff();
    print('You switched the power off', true);
  } else {
    powerOn();
  }
};
$('typing').onclick = () => $('soft').focus({ preventScroll: true });
$('relay').oninput = () => $('relay').setCustomValidity('');
$('card').onsubmit = e => {
  e.preventDefault();
  const relay = $('relay').value.trim();
  if (relay && !/^wss?:\/\/[^\s/]/i.test(relay)) {
    $('relay').setCustomValidity('The address of a WebSocket begins with ws:// or wss://');
    $('relay').reportValidity();
    return;
  }
  if (machine) powerOff();
  network.relay = relay;
  $('server').disabled = !!network.relay;
  print('You saved the card and started again', true);
  if (relay) print(`"Your WebSocket" is ${relay}. The demo computer is not in use`, true);
  powerOn();
  scrollTo({ top: 0 });
};

$('full').onclick = async () => {
  const box = $('monitor');
  try { await box.requestFullscreen(); } catch { box.classList.add('fill'); $('leave').hidden = false; }
  screen.focus();
};
$('leave').onclick = () => { $('monitor').classList.remove('fill'); $('leave').hidden = true; };

// ---- go

window.catlab = { demo, network, get board() { return board; }, get machine() { return machine; } };     // to look inside, and for the tests
$('file').value = await (await fetch('vnc.txt')).text();
hands.forget();
requestAnimationFrame(frame);
await powerOn();
