// Loads QEMU and the SD card, wakes the saved Pi up (or starts one from zero), and connects it with the page: picture, keys, mouse, serial
// port, network cable. The functions _page_... are in page.c of the bare-metal version, which this QEMU is made from.
import { command, more } from './command.js';
import { come } from './come.js';
import { hands } from './hands.js';
import { network } from './network.js';
import { Unpack } from './unpack.js';

const $ = id => document.getElementById(id);
const screen = $('screen'), power = $('power'), state = $('state'), log = $('log'), bar = $('bar');
const measured = window.measured = { pictures: 0 };            // times in ms since the start; tests read this
const zero = new URLSearchParams(location.search).get('start') === 'zero';
const w = 1280, h = 720;                                       // the state is that of a Pi with this monitor
let started = false;
let desk = !zero;                                              // the desktop of the Pi is on its screen, and it has a keyboard and a mouse
let ready = false;                                             // it has the whole picture of the demo computer, and waits for a click on "Show it"
let over = false;                                              // the emulator has stopped or could not start, and does not come back
let arrived = () => {};                                        // see hands.js
let trouble;                                                   // why a file did not come

const CARD = 64 << 20;                                         // the size of the SD card. pi.gz has the card, and behind it the state
const FILES = ['qemu-system-aarch64.wasm.gz', ...zero ? ['card.gz', 'kernel8.img.gz', 'tree.dtb.gz', 'words.txt'] : ['pi.gz', 'start.txt']];

// All files at the same time. Each is unpacked while it comes in
async function load() {
  const answers = await Promise.all(FILES.map(f => come(f, e => { trouble ??= e; })));
  const sizes = answers.map(r => Number(r.headers.get('Content-Length')));
  const all = sizes.includes(0) ? 0 : sizes.reduce((n, size) => n + size);     // 0: nobody knows, a server need not say it
  let done = 0;
  const streams = answers.map((r, i) => {
    const counted = r.body.pipeThrough(new TransformStream({
      transform(part, to) {
        done += part.length;
        to.enqueue(part);
        if (over) return;                                      // another file did not come: the page says why, and that stays
        progress(all ? done / all : null);
        state.textContent = `Loading a whole Raspberry Pi: ${(done / 1e6).toFixed(0)}${all ? ` of ${(all / 1e6).toFixed(0)}` : ''} MB`;
      },
    }));
    return FILES[i].endsWith('.gz') ? counted.pipeThrough(new DecompressionStream('gzip')) : counted;
  });
  const whole = async stream => new Uint8Array(await new Response(stream).arrayBuffer());
  const [program, pi, ...rest] = await Promise.all([
    WebAssembly.compileStreaming(new Response(streams[0], { headers: { 'Content-Type': 'application/wasm' } })), unpack(streams[1]), ...streams.slice(2).map(whole)]);
  return { program, card: sparse(pi, CARD), state: pi.subarray(CARD), rest };
}

async function unpack(stream) {
  const file = new Unpack();
  for (const reader = stream.getReader();;) {
    const { value, done } = await reader.read();
    if (done) return file.whole;
    file.give(value);
  }
}

function sparse(from, size) {                                  // a copy of its own: most of the card is empty, and what nobody writes costs no memory
  const to = new Uint8Array(size), there = new Uint32Array(from.buffer, 0, size / 4);
  for (let i = 0; i < there.length; i += 1024) {
    let k = i;
    while (k < i + 1024 && !there[k]) k++;
    if (k < i + 1024) to.set(from.subarray(i * 4, i * 4 + 4096), i * 4);
  }
  return to;
}

const progress = part => { $('first').firstElementChild.style.setProperty('--done', part === null ? '' : `${Math.round(part * 100)}%`); };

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
  power.hidden = started = true;
  state.textContent = 'Loading a whole Raspberry Pi';
  let [{ program, card, state: saved, rest }, { default: qemu }] = await Promise.all([load(), import('./qemu-system-aarch64.js')]);
  time('loaded');
  progress(null);                                              // from now on the bar only moves: nobody knows how long it takes here
  state.textContent = zero ? 'The Pi starts from zero. That takes a minute or two; below you can read what it does.' : 'The Pi wakes up, with its desktop.';
  const text = new TextDecoder().decode(rest.at(-1)).trimEnd(), words = `${text} ${more(w, h)}`;
  if (!zero) for (const line of [...text.split('\n'), '---- here it was saved, and here it goes on ----']) write(line, true);
  const pi = await qemu({
    arguments: [...command({ w, h, card: '/card.img', ...zero && { kernel: '/kernel8.img', tree: '/tree.dtb', words } }),
      '-serial', 'file:/dev/stdout', ...zero ? [] : ['-incoming', 'file:/state']],
    instantiateWasm: (imports, take) => { WebAssembly.instantiate(program, imports).then(it => take(it, program)); return {}; },
    print: line => {
      time('serial');
      if (line.includes('] on the screen: ')) time('desktop'), desk = true;
      if (line.includes('PICTURE on the screen')) { time('shown'); arrived(); screen.classList.add('picture'); }
      if (line.includes('] the picture of ')) { time('ready'); ready = true; }
      if (line.includes('back to the desktop')) screen.classList.remove('picture');
      if (line.includes(' ended after ')) { ready = false; screen.classList.remove('picture'); }
      write(line.replace(/\r/g, ''));
    },
    printErr: line => {                                        // our end of the cable gets its plug right after this warning
      if (line.includes('hub 0 is not connected')) return;
      write('emulator: ' + line, true);
      if (line.startsWith('worker sent an error')) stopped();  // one of its threads has crashed
    },
    onAbort: stopped,
    preRun: [m => {
      m.FS.writeFile('/card.img', card, { canOwn: true });
      if (zero) { m.FS.writeFile('/kernel8.img', rest[0]); m.FS.writeFile('/tree.dtb', rest[1]); }
      else m.FS.writeFile('/state', saved, { canOwn: true });
    }],
  });
  saved = null;
  time('emulator');
  window.pi = pi;
  if (over) return;
  picture(pi, time);
  window.cable = network(pi, () => over);
  arrived = hands(pi, screen, () => over, () => desk);         // a visitor has to see the desktop first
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
  power.hidden = false;
}

function picture(pi, time) {
  const context = screen.getContext('2d', { alpha: false }), recent = [];
  let image, most = 0;
  const look = () => {
    if (over) return;
    requestAnimationFrame(look);
    const news = pi._page_look();
    if (news < 1 || news === 1 && !measured.picture) return;   // a new Pi begins with a black picture, for seconds: that is not yet one
    const width = pi._page_width(), height = pi._page_height(), at = Number(pi._page_picture());
    if (image?.width !== width || image.height !== height) {
      screen.width = width;
      screen.height = height;
      image = context.createImageData(width, height);
    }
    image.data.set(pi.HEAPU8.subarray(at, at + width * height * 4));     // a canvas does not take memory that is shared with other threads
    context.putImageData(image, 0, 0);
    $('first').hidden = true;
    time('picture');
    if (!zero && !measured.pictures) {                         // that is its desktop
      time('desktop');
      pi.FS.unlink('/state');                                  // it is in the memory of the Pi now
    }
    measured.pictures++;
    recent.push(performance.now());
  };
  look();
  setInterval(() => {
    if (over) return;
    while (recent.length && recent[0] < performance.now() - 5000) recent.shift();
    measured.rate = recent.length / 5;
    if (!measured.picture || !desk) return;
    const there = screen.classList.contains('picture'), left = window.cable.waiting;
    most = there || ready || !left ? 0 : Math.max(most, left);     // when it is ready, that is only what has changed since
    bar.hidden = most < 1e5;                                   // less than that is only the greeting
    bar.value = most ? 1 - left / most : 0;
    state.textContent = there ? `The screen of the demo computer. Click it and type. New pictures: ${measured.rate.toFixed(1)} each second.`
      : !bar.hidden ? `The first picture of the demo computer: ${((most - left) / 1e3).toFixed(0)} of ${(most / 1e3).toFixed(0)} kB have reached the Pi.`
      : ready ? 'Click the icons, drag the windows. "Show it" opens the screen of the demo computer. The Pi follows your hand a little late.'
      : 'The desktop of the Pi. It looks for other computers on its network.';
  }, 1000);
}

const go = () => start().catch(e => {
  e = trouble ?? e;                                            // for every trouble in a download the browser only says "Failed to fetch"
  over = bar.hidden = true;
  $('off').textContent = 'The Pi is off';
  $('off').hidden = false;
  state.textContent = `This did not work: ${e.message ?? e}`;
  power.textContent = 'Load the page again';
  power.hidden = false;
  console.error(e);
});
power.addEventListener('click', () => started ? location.reload() : go());
if (zero) {
  $('how').textContent = 'Started from zero';
  $('how-long').innerHTML = 'This Pi starts like a real one: first Linux, then OpenWrt, then the viewer. In here that takes a minute or two. The page can also <a href="./">wake a Pi up that was started before</a>, which is much faster.';
}
async function threads() {                                      // a browser gives them only to a page with two headers from its server
  if (crossOriginIsolated) return delete sessionStorage.headers;
  if (!navigator.serviceWorker || sessionStorage.headers) return false;
  sessionStorage.headers = 'asked for';                        // once, not for ever
  await navigator.serviceWorker.register('headers.js');        // its server does not send them: from the next load on, this adds them
  await navigator.serviceWorker.ready;
  location.reload();
  return new Promise(() => {});
}

if (!await threads().catch(() => false)) {
  state.textContent = 'The browser gives this page no threads. Open it over https, or with serve.py on the computer it lies on. If it is open that way already, its server has to send the headers Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy itself.';
} else if (!matchMedia('(pointer: coarse)').matches) {
  go();
} else {                                                       // a phone or a tablet: it may be too small, and pay for each MB
  progress(0);
  state.textContent = `This loads about ${zero ? 16 : 25} MB and needs up to 1.4 GB of address space: better on a computer than on a phone.`;
  power.hidden = false;
}
