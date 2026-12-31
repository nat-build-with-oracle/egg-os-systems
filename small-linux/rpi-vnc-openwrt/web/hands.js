// Keyboard and mouse of whoever looks at the page, for the emulated Pi. pi: the emulator, with the functions of page.c; screen: the canvas;
// over(): the emulator does not run any more; may(): there is something on the screen that wants them; pause: at least so many ms between two keys. Linux
// remembers about ten letters for a program that is busy, and throws all of them away when there are more.
// What it gives back is to be called when the screen of the demo computer has come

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

export function hands(pi, screen, over, may, pause = 0) {
  const KEY = 0, POINT = 1, BUTTON = 2;                        // as in page.c
  const waiting = [], held = new Set(), soft = document.getElementById('soft');
  // For half a second after that the Pi takes no clicks and no keys: a second click on "Show it" was not for the demo computer. Here its half
  // second can take some of ours, so what comes later than ours waits for its end
  let there;                                                   // when that was, by the visitor's clock and by the Pi's
  const wait = at => there && at > there.at + 500 && pi._page_clock() - there.pi < 520;
  // The Pi takes them as fast as it can, and nothing may get lost: a key that never goes up is typed for ever
  let last = 0;
  const give = () => {
    while (waiting.length && !over()) {
      const { event, at } = waiting[0], is_key = event[0] === KEY;
      if (is_key && performance.now() - last < pause || event[0] !== POINT && wait(at) || !pi._page_event(...event)) return;
      waiting.shift();
      if (is_key) last = performance.now();
    }
  };
  const put = (what, a, b, c = 0, d = 0) => {
    if (!may()) return;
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
  const typing = document.getElementById('typing');
  typing.hidden = false;
  typing.onclick = () => soft.focus({ preventScroll: true });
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
  return () => { there = { at: performance.now(), pi: pi._page_clock() }; };
}
