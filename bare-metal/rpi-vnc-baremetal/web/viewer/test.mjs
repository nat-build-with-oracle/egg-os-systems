// Looks at the page as a visitor would, in a headless Chrome of its own: node --experimental-websocket test.mjs [SECONDS]
// The pictures land in .work/viewer/shots/. SECONDS: how long the last step watches the memory (20)
import { execFileSync, spawn } from 'node:child_process';
import { readFileSync, mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { createServer } from 'node:net';

const work = fileURLToPath(new URL('../../.work/', import.meta.url)), shots = work + 'viewer/shots/';
// A free port each time: with a fixed one, a second test on this computer looked at the build of the first
const port = await new Promise(r => { const s = createServer().listen(0, '127.0.0.1', () => { const { port } = s.address(); s.close(() => r(port)); }); });
const page = `http://127.0.0.1:${port}/`, watch = Number(process.argv[2] ?? 20);
mkdirSync(shots, { recursive: true });
const server = spawn('python3', ['-I', '-m', 'http.server', '-b', '127.0.0.1', '-d', work + 'web-out/viewer', port], { stdio: 'ignore' });
const profile = mkdtempSync(work + 'viewer/chrome-');
const chrome = spawn('google-chrome', ['--headless=new', '--no-first-run', '--window-size=1280,1100', '--remote-debugging-port=0',
  '--enable-precise-memory-info', '--js-flags=--expose-gc', `--user-data-dir=${profile}`, 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
process.on('exit', () => { chrome.kill(); server.kill(); });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let served;
for (let i = 0; i < 100 && !served; i++) served = await fetch(page + 'viewer.wasm').then(r => r.arrayBuffer(), () => sleep(100));
if (!served || !Buffer.from(served).equals(readFileSync(work + 'web-out/viewer/viewer.wasm'))) throw Error('this is not the build in ' + work);

const address = await new Promise(found => {
  let said = '';
  chrome.stderr.on('data', d => { said += d; const m = said.match(/ws:\/\/\S+/); if (m) found(m[0]); });
});
const socket = new WebSocket(address), waiting = new Map(), problems = [], requests = [];
await new Promise(r => { socket.onopen = r; });
let count = 0, session;
const send = (method, params = {}) => new Promise((good, bad) => {
  waiting.set(++count, m => m.error ? bad(Error(`${method}: ${m.error.message}`)) : good(m.result));
  socket.send(JSON.stringify({ id: count, method, params, sessionId: session }));
});
socket.onmessage = e => {
  const m = JSON.parse(e.data);
  if (m.id) return waiting.get(m.id)(m);
  if (m.method === 'Runtime.exceptionThrown') problems.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
  if (m.method === 'Log.entryAdded' && !/willReadFrequently|ws:\/\/127\.0\.0\.1:1\//.test(m.params.entry.text))  // those are this test's: it reads the canvas, and calls where nobody is
    problems.push(m.params.entry.text);
  if (m.method === 'Network.requestWillBeSent') requests.push(m.params.request.url);
};
const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
session = (await send('Target.attachToTarget', { targetId, flatten: true })).sessionId;
for (const part of ['Page', 'Runtime', 'Log', 'Network']) await send(part + '.enable');

const run = async expression => {
  const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true });
  if (r.exceptionDetails) throw Error(r.exceptionDetails.exception?.description);
  return r.result.value;
};
const shot = async name => { writeFileSync(`${shots}${name}.png`, Buffer.from((await send('Page.captureScreenshot')).data, 'base64')); };
const log = () => run(`window.lines ?? document.getElementById('log')?.textContent ?? ''`);           // the page itself keeps only the last 400 lines
const until = async (text, seconds = 20, from = 0) => {        // it is on the serial port
  for (let i = 0; i < seconds * 10; i++, await sleep(100)) if ((await log()).slice(from).includes(text)) return;
  throw Error(`"${text}" never came. The log:\n${await log()}`);
};
let bad = 0;
const check = (what, good, more = '') => { console.log(`${good ? 'ok  ' : 'BAD '} ${what} ${more}`); bad += !good; };
const click = async id => run(`document.getElementById('${id}').click()`);
const place = (x, y) => run(`(() => { const r = document.getElementById('screen').getBoundingClientRect(); return [r.left + ${x} / 1280 * r.width, r.top + ${y} / 720 * r.height]; })()`);
const mouse = async (type, x, y, buttons = 0, more = {}) => {
  const [px, py] = await place(x, y);
  await send('Input.dispatchMouseEvent', { type, x: px, y: py, buttons, button: type === 'mouseMoved' ? 'none' : 'left', clickCount: type === 'mouseMoved' ? 0 : 1, ...more });
};
const key = async (letter, code, modifiers = 0) => {
  const text = letter.length === 1 ? { text: letter } : {};
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: letter, code, modifiers, ...text });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: letter, code, modifiers });
};
const pixel = (x, y) => run(`Array.from(document.getElementById('screen').getContext('2d').getImageData(${x}, ${y}, 1, 1).data)`);

const shows = () => run('catlab.machine?._on_screen()');       // 0 the start, 1 the desktop, 2 the remote screen
const tap1 = async (x, y) => {                                 // a click with the mouse, as a hand does it
  await mouse('mouseMoved', x, y);
  await mouse('mousePressed', x, y, 1);
  await mouse('mouseReleased', x, y);
  await sleep(250);
};
const drag = async (x, y, to_x, to_y) => {
  await mouse('mouseMoved', x, y);
  await mouse('mousePressed', x, y, 1);
  for (let i = 1; i <= 10; i++) await mouse('mouseMoved', x + (to_x - x) * i / 10, y + (to_y - y) * i / 10, 1);
  await mouse('mouseReleased', to_x, to_y);
  await sleep(250);
};
const red = async (x, y) => (await pixel(x, y)).join() === '255,95,87,255';            // the button that closes a window in the front
const chord = async letter => {                                // Ctrl+Alt+LETTER
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Control', code: 'ControlLeft', modifiers: 2 });
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Alt', code: 'AltLeft', modifiers: 3 });
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: letter, code: 'Key' + letter.toUpperCase(), modifiers: 3 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: letter, code: 'Key' + letter.toUpperCase(), modifiers: 3 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Alt', code: 'AltLeft', modifiers: 2 });
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Control', code: 'ControlLeft' });
  await sleep(250);
};

async function desktop() {                                     // Cat Lab OS under the mouse, with the card as it is: "desktop = yes"
  // All that the demo computer hears from now on: [x, y, buttons] and [key, 1 or 0]
  await run(`(() => {
    const send = catlab.network.send.bind(catlab.network);
    window.heard = [];
    catlab.network.send = b => {
      if (b[0] === 5 && b.length === 6) heard.push([b[2] << 8 | b[3], b[4] << 8 | b[5], b[1]]);
      if (b[0] === 4 && b.length === 8) heard.push([(b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7]) >>> 0, b[1]]);
      send(b);
    }; })()`);
  const heard = async () => { const h = await run('heard.splice(0)'); return h; };
  await until('is ready,');
  await sleep(15000);
  check('the desktop stays, 15 s after the picture is ready', await shows() === 1 && !(await log()).includes('PICTURE'));
  check('the window of the server is there', await red(98, 137));
  await shot('20-desktop');

  const under = await pixel(903, 566), seen = async () => (await pixel(903, 566)).join() !== under.join();
  await mouse('mouseMoved', 700, 540);
  check('one pointer: that of Cat Lab OS, and none of the browser', await run(`getComputedStyle(document.getElementById('screen')).cursor`) === 'none');
  await mouse('mouseMoved', 901, 561);
  await sleep(150);
  const there = await seen();
  await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: 5, y: 5 });
  await sleep(150);
  check('it is where the mouse is, and it goes when the mouse leaves', there && !await seen());

  await drag(346, 137, 446, 187);
  check('a window can be dragged', await red(198, 187) && !await red(98, 137));
  await drag(446, 187, 20, 700);
  await mouse('mouseMoved', 640, 580);
  await sleep(200);
  await shot('21-dragged-to-the-edge');
  await tap1(677, 645);
  await drag(60, 591, 486, 187);                               // held at another place: so it goes back to where it was
  await tap1(219, 187);
  check('yellow puts it into the dock', !await red(198, 187));
  await tap1(677, 645);
  const back = await red(198, 187);
  check('and the dock gives it back', back);
  await tap1(240, 187);
  await shot('22-large');
  check('green makes it large', await red(22, 49) && !await red(198, 187));
  await tap1(64, 49);
  check('and back', await red(198, 187));
  await tap1(198, 187);
  check('red closes it', !await red(198, 187));
  for (const x of [525, 601, 753, 677]) await tap1(x, 645);
  check('the dock opens all four, the last one is in front', await red(98, 137));
  await mouse('mouseMoved', 119, 137);
  await sleep(200);
  await shot('23-four-windows');
  await tap1(200, 600);
  check('a click brings another one to the front', await red(46, 499) && !await red(98, 137));

  await tap1(80, 15);
  const blue = async () => { const p = await pixel(20, 85); return p[2] > 200 && p[0] < 60; };
  await mouse('mouseMoved', 120, 85);
  await sleep(200);
  check('the menu', await blue());
  await shot('24-menu');
  await run(`document.getElementById('screen').focus()`);
  await key('Escape', 'Escape');
  await sleep(200);
  check('Esc closes it', !await blue());
  await tap1(80, 15);
  await tap1(120, 55);
  check('About Cat Lab OS', await red(422, 169));
  await shot('25-about');
  await tap1(422, 169);
  const wall = (await pixel(1258, 100)).join();
  await tap1(80, 15);
  await tap1(120, 115);
  const panel = await pixel(1258, 100);
  check('the panel, from the menu', panel[0] < 90 && panel.join() !== wall, `${wall} ${panel}`);
  await tap1(80, 15);
  await tap1(120, 115);
  check('and off again', (await pixel(1258, 100)).join() === wall);

  await run(`document.getElementById('screen').focus()`);
  for (const c of 'secret') await key(c, 'Key' + c.toUpperCase());
  await key('Enter', 'Enter');
  await sleep(200);
  const leaked = await heard();
  check('nothing of all that has reached the demo computer', !leaked.length && await run('catlab.demo.desktop.text') === '', JSON.stringify(leaked));

  await tap1(677, 645);                                        // the window of the server, and in it the only one that there is
  await mouse('mouseMoved', 300, 365);
  await sleep(200);
  await shot('26-over-a-server');
  await tap1(300, 365);
  await until('PICTURE on the screen', 5);
  check('a click on a server shows its screen', await shows() === 2);
  let h = await heard();
  check('that click is not one there', h.length > 0 && h.every(e => e.length === 3 && !e[2]), JSON.stringify(h));

  // To the desktop while a button and a key are down. What goes down in the first half second does not count, see go_on_with() in view.cpp
  await sleep(600);
  await mouse('mouseMoved', 400, 550);
  await mouse('mousePressed', 400, 550, 1);
  await mouse('mouseMoved', 420, 560, 1);
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'x', code: 'KeyX', text: 'x' });
  await sleep(100);
  await chord('d');
  check('Ctrl+Alt+D goes back to the desktop', await shows() === 1);
  h = await heard();
  const down = {};
  for (const e of h) if (e.length === 2) down[e[0]] = e[1];
  const mice = h.filter(e => e.length === 3);
  check('the button and all keys are let go there', mice.some(e => e[2] === 1) && mice.at(-1)[2] === 0 && down[0x78] === 0 && down[0xffe3] === 0 && down[0xffe9] === 0, JSON.stringify(h));
  check('the D is not sent', !(0x64 in down) && await run('catlab.demo.desktop.text') === 'x');
  await mouse('mouseMoved', 500, 400, 1);
  await sleep(900);                                            // long enough for a key to repeat
  await mouse('mouseReleased', 500, 400);
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'x', code: 'KeyX' });
  await sleep(200);
  h = await heard();
  check('and what the hand still does is not heard there', !h.length && await run('catlab.demo.desktop.text') === 'x', JSON.stringify(h));
  await run('catlab.demo.desktop.text = ""');

  let from = (await log()).length;
  await mouse('mouseMoved', 284, 296);
  await Promise.all([1, 0, 1, 0].map(down => mouse(down ? 'mousePressed' : 'mouseReleased', 284, 296, down)));       // a double-click
  await sleep(250);
  check('"Show it" is there at once', (await log()).slice(from).includes('PICTURE') && await shows() === 2);
  h = await heard();
  check('and a second click on it is not one there', h.length > 0 && h.every(e => e.length === 3 && !e[2]), JSON.stringify(h));
  await click('desk');
  await sleep(300);
  check('the button Desktop', await shows() === 1 && await run(`document.getElementById('desk').textContent`) === 'Remote screen');
  await shot('27-back-on-the-desktop');
  await click('desk');
  await sleep(300);
  check('the button Remote screen', await shows() === 2 && await run(`document.getElementById('desk').textContent`) === 'Desktop');
  await click('desk');
  await sleep(300);
  await tap1(753, 645);
  await tap1(80, 15);
  await tap1(120, 85);
  check('the menu shows the remote screen, too', await shows() === 2);
  await click('desk');
  await sleep(300);

  // A second computer in the network, and from one to the other. Behind both of them is the demo
  await run(`(async () => {
    const { names } = await import('./demo.js'), n = catlab.network, { ask, answer, connect } = n, waiting = [];
    window.other = true;
    n.ask = function (...a) { if (other) setTimeout(() => waiting.push(names('Another computer', 'another', '192.0.2.21')), 100); ask.apply(this, a); };
    n.answer = function (to) { const p = waiting.shift(); if (p) to.set(p); return p ? p.length : answer.call(this, to); };
    n.connect = function (address, port) { connect.call(this, address === '192.0.2.21' && other ? '192.0.2.20' : address, port); };
    window.alone = () => Object.assign(n, { ask, answer, connect }); })()`);
  await tap1(164, 296);
  await sleep(2500);
  await mouse('mouseMoved', 640, 580);
  await sleep(200);
  await shot('31-two-servers');
  from = (await log()).length;
  await run('heard.length = 0');
  await tap1(300, 365);
  const early = await heard();
  await until('PICTURE on the screen: Another computer (192.0.2.21:5900)', 20, from);
  const said = (await log()).slice(from);
  const order = ['connection to Demo computer (192.0.2.20:5900) ended', 'connected to Another computer', 'PICTURE'].map(t => said.indexOf(t));
  check('a click on another server goes there, and shows nothing of the last one before', order[0] >= 0 && said.includes('another server was chosen') && order[1] > order[0] && order[2] > order[1] && !early.length, `${order} ${JSON.stringify(early)}`);
  await chord('d');
  from = (await log()).length;
  await click('server');
  await sleep(1500);
  await click('server');
  await until('is ready,', 30, from);
  check('it stays with that one', (await log()).slice(from).includes('connected to Another computer') && !(await log()).slice(from).includes('connected to Demo'));
  await tap1(164, 296);
  await sleep(2500);
  from = (await log()).length;
  await tap1(300, 399);
  await until('PICTURE on the screen: Demo computer', 20, from);
  await chord('d');

  // The list changes under the hand: the first row is the demo computer when the button goes down, and the other one when it goes up
  await run('other = false');
  await tap1(164, 296);
  await sleep(2500);
  await run('other = true');
  from = (await log()).length;
  await tap1(164, 296);
  await mouse('mouseMoved', 300, 365);
  await mouse('mousePressed', 300, 365, 1);
  await sleep(2500);
  await shot('33-the-list-changed-under-the-hand');
  await mouse('mouseReleased', 300, 365);
  await sleep(1500);
  check('nobody gets to a server that he has not pressed', await shows() === 1 && !(await log()).slice(from).includes('another server was chosen'), (await log()).slice(from));

  // After a new start it takes the first one of the list by itself. That one goes away just before somebody clicks on it
  from = (await log()).length;
  await click('power');
  await click('power');
  await until('the picture of Another computer (192.0.2.21:5900) is ready', 30, from);
  await sleep(1300);
  from = (await log()).length;
  await run('other = false; catlab.demo.on = false; catlab.demo.on = true');
  await sleep(150);
  await tap1(300, 365);
  await until('no picture: Another computer', 20, from);
  await sleep(6000);
  await shot('34-the-chosen-one-is-gone');
  check('a chosen server that is gone: no other one takes its place', await shows() === 1 && !(await log()).slice(from).includes('connected to'), (await log()).slice(from));
  await tap1(164, 296);                                        // "Look again": the list has only the demo computer now
  await sleep(2500);
  await tap1(300, 365);
  await until('PICTURE on the screen: Demo computer', 20, from);
  await chord('d');
  await run('alone()');
  await tap1(164, 296);
  await sleep(2500);

  // What happens to the connection while the desktop is there
  from = (await log()).length;
  await click('cable');
  await until('the network cable is out', 20, from);           // that is the end of the connection, too
  await sleep(300);
  await shot('28-desktop-cable-out');
  await click('cable');
  await until('is ready,', 30, from);
  check('the cable out and in: the desktop stays, and connects again by itself', await shows() === 1 && !(await log()).slice(from).includes('PICTURE'));
  await tap1(677, 645);
  from = (await log()).length;
  await click('server');
  await sleep(300);
  await tap1(300, 365);
  await until('no VNC server runs on it', 20, from);
  await sleep(300);
  await shot('29-the-server-is-gone');
  check('a server that is gone: the desktop says so and stays', await shows() === 1);
  await click('server');
  await until('is ready,', 30, from);
  await sleep(1500);
  check('and it is not pulled away later', await shows() === 1);
  await run('heard.length = 0');
}

try {
  await send('Page.navigate', { url: page });
  await until('monitor:');
  await run(`(() => { const log = document.getElementById('log'); window.lines = log.textContent;
    new MutationObserver(all => { for (const m of all) for (const n of m.addedNodes) lines += n.textContent; }).observe(log, { childList: true }); })()`);
  await sleep(1200);
  await shot('1-start');
  await until('Waiting for the remote screen');
  await shot('2-waiting');
  await desktop();

  // From here on a card with "desktop = no": the remote screen comes by itself
  let from = (await log()).length;
  const boot = async change => {
    from = (await log()).length;
    await run(`(() => { const f = document.getElementById('file'); f.value = f.value${change}; document.getElementById('card').requestSubmit(); })()`);
  };
  await boot(`.replace(/^server =.*$/m, 'server = 192.0.2.20')`);
  await until('is ready,', 20, from);
  await sleep(2500);
  await shot('32-server-by-its-address');
  check('a server with an address in vnc.txt: the desktop stays, too', await shows() === 1);
  await tap1(300, 365);
  await until('PICTURE on the screen', 5, from);
  check('and a click on it shows its screen', await shows() === 2);
  await boot(`.replace(/^server =.*$/m, 'server = find').replace(/^desktop =.*$/m, 'desktop = no')`);
  await until('PICTURE on the screen', 20, from);
  const began = (await log()).slice(from).match(/\[ *([\d.]+)\] PICTURE/)[1];
  check('the picture comes', true, `${began} s after power-on`);
  await sleep(400);
  await shot('3-picture');
  const timing = await run(`performance.getEntriesByType('resource').map(r => [r.name.split('/').pop(), Math.round(r.startTime), Math.round(r.responseEnd)].join(' ')).join(', ')`);
  console.log('     loaded:', timing);

  await mouse('mousePressed', 300, 200, 1);
  await mouse('mouseReleased', 300, 200);
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Shift', code: 'ShiftLeft', modifiers: 8 });
  await key('H', 'KeyH', 8);
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Shift', code: 'ShiftLeft' });
  for (const c of 'ello') await key(c, 'Key' + c.toUpperCase());
  await sleep(300);
  check('typing arrives', await run('catlab.demo.desktop.text') === 'Hello', JSON.stringify(await run('catlab.demo.desktop.text')));

  await mouse('mouseMoved', 80, 560);
  await mouse('mousePressed', 80, 560, 1);
  for (let i = 0; i <= 60; i++) await mouse('mouseMoved', 80 + i * 8, 560 + 70 * Math.sin(i / 6), 1);
  await mouse('mouseReleased', 560, 520);
  await mouse('mouseMoved', 700, 300);
  await sleep(300);
  const ink = await pixel(80 + 8 * 28, 560 + Math.round(70 * Math.sin(28 / 6)));
  check('the mouse draws', ink[0] < 90 && ink[2] < 110, `ink ${ink}`);
  await shot('4-typed-and-drawn');
  const differs = () => run(`(() => {
    const d = catlab.demo.desktop, a = document.getElementById('screen').getContext('2d').getImageData(0, 0, 1280, 720).data;
    const b = new Uint8Array(d.pixels({ x: 0, y: 0, w: 1280, h: 720 }).buffer);
    let n = 0;
    for (let i = 0; i < a.length; i++) n += a[i] !== b[i];
    return n; })()`);
  let same = await differs();                                  // fish and clock move: a new picture may be on its way at this very moment
  for (let i = 0; same >= 1500 && i < 9; i++) { await sleep(70); same = Math.min(same, await differs()); }
  check('the monitor = what the demo computer has', same < 1500, `${same} of ${1280 * 720 * 4} bytes differ (the caret may)`);

  const speed = await run(`(async () => {
    let turns = 0, server = 0;
    const turn = catlab.machine._turn, tick = catlab.demo.tick, u0 = catlab.demo.updates, t0 = performance.now();
    let spent = 0;
    catlab.demo.tick = function () { const a = performance.now(); tick.call(this); server += performance.now() - a; };
    catlab.machine._turn = () => { const a = performance.now(); turn(); spent += performance.now() - a; turns++; };
    await new Promise(r => setTimeout(r, 5000));
    catlab.machine._turn = turn;
    delete catlab.demo.tick;
    const s = (performance.now() - t0) / 1000;
    return { turns: turns / s, updates: (catlab.demo.updates - u0) / s, ms: spent / turns, server: server / turns };
  })()`);
  check('speed', speed.turns > 20, `${speed.turns.toFixed(1)} pictures/s of the browser, ${speed.updates.toFixed(1)} new pictures/s from the server; for each, the program needs ${speed.ms.toFixed(2)} ms and the demo computer ${speed.server.toFixed(2)} ms`);

  from = (await log()).length;
  await click('panel');
  await until('CPU ', 5, from);
  await sleep(1500);
  await shot('5-panel');
  console.log('     ', (await log()).slice(from).trim().split('\n').at(-1));
  await click('panel');

  from = (await log()).length;
  await click('cable');
  await until('No network cable', 20, from);
  await sleep(500);
  await shot('6-cable-out');
  await click('cable');
  await until('PICTURE on the screen', 30, from);
  check('the cable out and in again', true);
  check('what was typed is still there', await run('catlab.demo.desktop.text') === 'Hello');

  from = (await log()).length;
  await run(`(() => { window.hints = []; const f = document.getElementById('focus').firstElementChild;
    new MutationObserver(() => hints.push(f.textContent)).observe(f, { childList: true, characterData: true, subtree: true }); })()`);
  await click('server');
  await until('no VNC server runs on it', 20, from);
  await sleep(500);
  await shot('7-server-off');
  await click('server');
  await until('PICTURE on the screen', 30, from);
  check('the server off and on again', true);
  const hints = await run('hints');
  check('and the page never says that it is starting', hints.length > 1 && !hints.some(t => t.includes('starting')), JSON.stringify(hints));

  // Also with "desktop = no": who has clicked on a server that is gone keeps the desktop when it comes back
  from = (await log()).length;
  await click('server');
  await until('no VNC server runs on it', 20, from);
  await sleep(300);
  await tap1(300, 365);
  await sleep(5000);                                           // time enough for it to fail
  await click('server');
  await until('is ready,', 30, from);
  await sleep(1000);
  check('after a click on a server that was gone, the desktop stays when it is back', await shows() === 1 && !(await log()).slice(from).includes('PICTURE'));
  await click('desk');
  await sleep(300);
  check('and "Remote screen" is there at once', await shows() === 2);

  from = (await log()).length;
  await click('power');
  await sleep(300);
  await shot('8-power-off');
  await click('power');
  await until('PICTURE on the screen', 30, from);
  check('power off and on again', true);
  await sleep(600);                                            // what is typed in the first half second does not count

  // Esc gives the keyboard back; the keyboard of a phone; the wheel; Caps Lock
  await run(`document.getElementById('screen').focus()`);
  await key('Escape', 'Escape');
  check('Esc gives the keyboard back', await run('document.activeElement === document.body'));
  await click('typing');
  await send('Input.insertText', { text: ' Cat? 3!' });
  await sleep(300);
  check('the keyboard of a phone', await run('catlab.demo.desktop.text') === 'Hello Cat? 3!', JSON.stringify(await run('catlab.demo.desktop.text')));

  // Another card: a larger monitor, so the picture is scaled; a second keyboard layout; the panel from the start
  await boot(`.replace(/^resolution =.*$/m, 'resolution = 1920x1080').replace(/^keyboard =.*$/m, 'keyboard = us,th').replace(/^stats =.*$/m, 'stats = yes')`);
  await until('shown as 1920x1080', 30, from);
  await sleep(600);
  await run(`document.getElementById('screen').focus()`);
  await key('Enter', 'Enter');
  await send('Input.dispatchKeyEvent', { type: 'keyDown', key: 'Alt', code: 'AltLeft', modifiers: 1 });
  await key('Shift', 'ShiftLeft', 9);
  await send('Input.dispatchKeyEvent', { type: 'keyUp', key: 'Alt', code: 'AltLeft' });
  await key('d', 'KeyD');
  await sleep(1300);
  check('a Thai letter after Alt+Shift', (await run('catlab.demo.desktop.text')).endsWith('\n\u0e01'), JSON.stringify(await run('catlab.demo.desktop.text')));
  await send('Runtime.evaluate', { expression: `document.getElementById('full').click()`, userGesture: true });
  await sleep(700);
  check('full screen', await run('document.fullscreenElement?.id') === 'monitor');
  await shot('9-full-screen');
  await run('document.exitFullscreen()');
  await boot(`.replace(/^keyboard =.*$/m, 'keyboard = cat')`);
  await until('there is no keyboard', 10, from);
  await sleep(6000);
  await shot('10-mistake-on-the-card');
  await boot(`.replace(/^keyboard =.*$/m, 'keyboard = us').replace(/^resolution =.*$/m, 'resolution =').replace(/^stats =.*$/m, 'stats = no')`);
  await until('PICTURE on the screen', 30, from);

  // A WebSocket: an address that is none, then one where nobody is
  await run(`(() => { document.getElementById('relay').value = 'nonsense'; document.getElementById('card').requestSubmit(); })()`);
  check('an address that is none is refused', !await run(`document.getElementById('relay').checkValidity()`) && await run('catlab.network.relay') === '');
  from = (await log()).length;
  await run(`(() => { const r = document.getElementById('relay'); r.value = 'ws://127.0.0.1:1'; r.dispatchEvent(new Event('input')); document.getElementById('card').requestSubmit(); })()`);
  await until('did not open. Does websockify run there?', 20, from);
  await until(') Nothing answers', 10, from);
  await sleep(200);
  await shot('13-dead-websocket');
  let said = (await log()).slice(from);
  check('a dead WebSocket is said to be one, and nothing of the demo computer', said.includes('Your WebSocket (192.0.2.30:5900)') && !said.includes('192.0.2.20') && !said.includes('no VNC server runs on it'),
    said.split('\n').filter(l => /WebSocket|answers/.test(l)).slice(0, 4).join(' / '));
  from = (await log()).length;
  await run(`(() => { document.getElementById('relay').value = ''; document.getElementById('card').requestSubmit(); })()`);
  await until('PICTURE on the screen', 30, from);

  // Monitors that are not 16:9 keep their form, in the page and in full screen
  const form = `(() => { const c = document.getElementById('screen'), r = c.getBoundingClientRect(); return [r.width / r.height / (c.width / c.height), r.width, r.height]; })()`;
  for (const size of ['1024x768', '800x600']) {
    await boot(`.replace(/^resolution =.*$/m, 'resolution = ${size}')`);
    await until('PICTURE on the screen', 30, from);
    const inPage = await run(form);
    await send('Runtime.evaluate', { expression: `document.getElementById('full').click()`, userGesture: true });
    await sleep(700);
    const full = await run(form);
    if (size === '1024x768') await shot('14-full-screen-4-3');
    await run('document.exitFullscreen()');
    await sleep(300);
    await run(`document.getElementById('monitor').classList.add('fill')`);
    const fill = await run(form);
    await run(`document.getElementById('monitor').classList.remove('fill')`);
    check(`${size} is not stretched`, [inPage, full, fill].every(f => Math.abs(f[0] - 1) < 0.005), [inPage, full, fill].map(f => f.slice(1).map(Math.round).join('x')).join(', ') + ' in the page, full screen, without full screen');
  }
  await boot(`.replace(/^resolution =.*$/m, 'resolution =')`);
  await until('PICTURE on the screen', 30, from);

  // An ordinary monitor: each pixel of the canvas is one pixel of the window. The title of the demo desktop stands still, so it can be compared
  for (const [width, height] of [[1920, 950], [2560, 1300]]) {
    await send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false });
    await sleep(500);
    const picture = (await send('Page.captureScreenshot')).data;
    if (width === 1920) writeFileSync(shots + '15-pixel-for-pixel.png', Buffer.from(picture, 'base64'));
    const differ = await run(`(async () => {
      const c = document.getElementById('screen'), r = c.getBoundingClientRect(), i = new Image(), page = new OffscreenCanvas(${width}, ${height}).getContext('2d');
      i.src = 'data:image/png;base64,${picture}';
      await i.decode();
      page.drawImage(i, 0, 0);
      const a = page.getImageData(Math.round(r.left) + 40, Math.round(r.top) + 24, 420, 66).data, b = c.getContext('2d').getImageData(40, 24, 420, 66).data;
      return [r.width, a.reduce((n, v, i) => n + (v !== b[i]), 0)]; })()`);
    check(`pixel for pixel in a window of ${width}x${height}`, differ[0] === 1280 && !differ[1], `width ${differ[0]}, ${differ[1]} of ${420 * 66 * 4} bytes differ`);
  }
  await send('Emulation.clearDeviceMetricsOverride');

  // A phone, with real touches: the first tap after touching the screen must hit the button
  const tap = async (x, y) => {
    await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x, y }] });
    await sleep(60);
    await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    await sleep(400);
  };
  const box = id => run(`(() => { const r = document.getElementById('${id}').getBoundingClientRect(); return { x: r.x + r.width / 2, y: r.y, h: r.height, below: r.bottom }; })()`);
  const label = id => run(`document.getElementById('${id}').textContent`);
  const words = () => run(`document.getElementById('focus').firstElementChild.textContent`);
  await send('Emulation.setTouchEmulationEnabled', { enabled: true });
  await run(`addEventListener('click', e => { window.hit = e.target.id; }, true)`);
  for (const width of [390, 320]) {
    await send('Emulation.setDeviceMetricsOverride', { width, height: 844, deviceScaleFactor: 2, mobile: true });
    await run('scrollTo(0, 0); document.activeElement.blur()');
    await sleep(500);
    if (width === 390) await shot('11-phone');
    check(`nothing is wider than a phone of ${width}`, await run('document.documentElement.scrollWidth') <= width);
    const missed = [];
    for (const id of ['cable', 'server', 'panel', 'power']) for (const part of [0.1, 0.5, 0.9]) for (const again of [0, 1]) {        // twice: on and off
      const s = await box('screen');
      await tap(s.x, s.y + s.h / 2);
      if (await run('!!catlab.machine && document.activeElement.id !== "screen"')) missed.push('focus');
      const b = await box(id), old = await label(id);
      await run('window.hit = null');
      await tap(b.x, b.y + b.h * part);
      if (await run('window.hit') !== id || (id !== 'panel' && await label(id) === old)) missed.push(`${id} at ${part}`);
    }
    check(`${width} wide: the first tap on a button works`, !missed.length, missed.join(', ') || '24 of 24');
  }
  await send('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  await sleep(300);
  // The power has just come on. With "desktop = no" the picture would come by itself, but not to a finger that is busy with the desktop
  from = (await log()).length;
  for (let i = 0; i < 100 && await shows() !== 1; i++) await sleep(50);
  check('the desktop on a phone', (await words()).startsWith('Tap the icons') && await shows() === 1, await words());
  const spot = async (x, y) => { const [px, py] = await place(x, y); return { x: px, y: py }; };
  await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [await spot(346, 137)] });
  for (let i = 1; i <= 5; i++) await send('Input.dispatchTouchEvent', { type: 'touchMove', touchPoints: [await spot(346 + 20 * i, 137 + 10 * i)] });
  await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  await sleep(300);
  check('a finger drags a window', await red(198, 187));
  await shot('30-phone-desktop');
  await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [await spot(753, 645)] });
  await sleep(100);
  await send('Input.dispatchTouchEvent', { type: 'touchCancel', touchPoints: [] });
  await sleep(300);
  const cancelled = !await red(872, 439);
  const icon = await spot(753, 645);
  await tap(icon.x, icon.y);
  check('a finger that the browser takes away opens nothing, a tap does', cancelled && await red(872, 439), `${cancelled}`);
  await run('scrollTo(0, 0)');
  const d = await box('desk');
  await until('is ready,', 20, from);
  await sleep(500);
  check('it stays under the finger that has used it', await shows() === 1);
  await tap(d.x, d.y + d.h / 2);
  await sleep(300);
  check('and the button goes to the remote screen', await shows() === 2);
  let s = await box('screen');
  await tap(s.x, s.y + s.h / 2);
  check('a phone is told how to type', (await words()).includes('tap Keyboard'), await words());
  const k = await box('typing');
  await tap(k.x, k.y + k.h / 2);
  check('and Keyboard is a text field, which opens one', await run('document.activeElement.id') === 'soft', await words());
  await run('document.activeElement.blur(); catlab.demo.desktop.text = ""');
  for (let i = 0; i < 200 && !await run('catlab.demo.watched'); i++) await sleep(100);
  await sleep(2500);
  await shot('16-phone-hint');

  await send('Emulation.setDeviceMetricsOverride', { width: 844, height: 390, deviceScaleFactor: 2, mobile: true });
  await sleep(500);
  await run(`document.getElementById('monitor').scrollIntoView({ block: 'center' })`);
  await sleep(300);
  await shot('17-phone-sideways');
  const m = await run(`(() => { const r = document.getElementById('monitor').getBoundingClientRect(); return [r.top, r.bottom, r.left, innerWidth - r.right].map(Math.round); })()`);
  check('held sideways, the whole monitor fits', m[0] >= 0 && m[1] <= 390 && m[2] >= 40 && m[3] >= 40, `from ${m[0]} to ${m[1]} of 390, ${m[2]} free on its left`);
  await run('scrollTo(0, 0)');

  // What a visitor may do with it, and who made the pictures
  const licences = await run(`fetch('licences.txt').then(r => r.text())`);
  check('licences', ['GNU GENERAL PUBLIC LICENSE', 'SIL OPEN FONT LICENSE Version 1.1', 'Joseph Moss', 'Jean-loup Gailly', 'Emscripten authors', 'musl as a whole', 'LLVM Exceptions', 'Made from commit']
    .every(t => licences.includes(t)) && await run(`!!document.querySelector('a[href="licences.txt"]') && document.body.innerText.includes('GNU General Public License')`), licences.match(/Made from.*/)?.[0]);
  check('the kittens are labelled', await run(`/is AI-drawn after the logo of Cat Lab\\. The large pictures are AI-generated/.test(document.body.innerText)`));
  check('the logo at the top is loaded', await run(`document.querySelector('header img').naturalWidth > 0`));
  await send('Page.captureScreenshot', { captureBeyondViewport: true }).then(p => writeFileSync(shots + '18-phone-whole-page.png', Buffer.from(p.data, 'base64')));
  await send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-color-scheme', value: 'dark' }] });
  await send('Emulation.clearDeviceMetricsOverride');
  await send('Emulation.setTouchEmulationEnabled', { enabled: false });
  await sleep(500);
  await shot('12-dark');

  // A page in the background gets no turns. Its clock stands still, so nothing has "stopped answering" when it is back
  from = (await log()).length;
  await run('(() => { const t = performance.now(); while (performance.now() - t < 15000); })()');
  const seen = await run('catlab.demo.updates');
  await sleep(3000);
  check('after 15 s without a turn it goes on', await run('catlab.demo.updates') > seen && !(await log()).slice(from).includes('stopped'));

  const resident = () => Math.max(...execFileSync('ps', ['-eo', 'rss=,args='], { encoding: 'utf8' }).split('\n')
    .filter(l => l.includes(profile) && l.includes('--type=renderer')).map(l => parseInt(l) / 1000));
  console.log(`     process of the page: ${resident().toFixed(0)} MB`);
  for (let i = 0; i < 6; i++) {
    await click('power');
    await click('power');
    await sleep(1500);
  }
  await run('gc()');
  await sleep(1000);
  console.log(`     after 6 more starts: ${resident().toFixed(0)} MB`);
  await until('PICTURE on the screen', 30, (await log()).length - 1500);

  const memory = () => run(`(gc(), { js: performance.memory.usedJSHeapSize / 1e6, wasm: catlab.machine.HEAPU8.length / 1e6 })`);
  const used = async () => {                                   // as the panel's line in the log has it
    const at = (await log()).length;
    await click('panel');
    await until('KB used', 5, at);
    await click('panel');
    return Number((await log()).slice(at).match(/(\d+) KB used/)[1]);
  };
  for (let t = 0; t <= watch; t += Math.max(1, watch / 6)) {
    const m = await memory();
    console.log(`     after ${Math.round(t)} s: page ${m.js.toFixed(1)} MB, program ${await used()} KB used of ${m.wasm.toFixed(0)} MB, process ${resident().toFixed(0)} MB`);
    await sleep(watch / 6 * 1000);
  }
  check('no problem in the console', !problems.length, problems.join('\n'));
  check('only our own files', requests.every(r => r.startsWith(page) || r.startsWith('data:')), [...new Set(requests)].filter(r => !r.startsWith('data:')).map(r => r.replace(page, '/')).join(' '));
} catch (e) {
  bad++;
  console.log('BAD ', e.message, '\n', problems.join('\n'));
  await shot('failed').catch(() => { });
}
process.exit(bad ? 1 : 0);
