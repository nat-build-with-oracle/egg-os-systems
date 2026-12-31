// Tries the page in a Chrome without a window, as a visitor would: the kitten, the desktop, the screen of the demo computer, the keyboard.
//   node --experimental-websocket test.mjs FOLDER URL [zero | plain | broken]      (web/build test does that; about half a minute)
// zero: only the start from zero, a minute or two. Pictures of what it saw go to FOLDER.
import { spawn } from 'node:child_process';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';

const [folder, url, how] = process.argv.slice(2), zero = how === 'zero';
mkdirSync(folder, { recursive: true });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let bad = 0;
const check = (ok, what, saw = '') => { if (!ok) bad++; console.log(ok ? 'ok   ' : 'WRONG', what, saw === '' ? '' : `| ${saw}`); return ok; };

const profile = mkdtempSync(`${folder}/profile-`);
const chrome = spawn('google-chrome', ['--headless=new', `--user-data-dir=${profile}`, '--remote-debugging-port=0', '--no-first-run',
  '--disable-background-networking', '--disable-gpu', '--window-size=1200,1330', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
process.on('exit', () => chrome.kill());
const end = async code => {
  await new Promise(r => { chrome.once('exit', r); line.send(JSON.stringify({ id: ++id, method: 'Browser.close' })); });
  rmSync(profile, { recursive: true, maxRetries: 10 });        // 100 MB
  process.exit(code);
};
const address = await new Promise(yes => { let said = ''; chrome.stderr.on('data', d => { const m = (said += d).match(/ws:\/\/\S+/); if (m) yes(m[0]); }); });
const line = new WebSocket(address), waiting = new Map(), wrong = new Set(), asked = [];
await new Promise(r => { line.onopen = r; });
let id = 0, session;
const send = (method, params = {}, sessionId = session) => new Promise(r => { waiting.set(++id, r); line.send(JSON.stringify({ id, method, params, sessionId })); });
line.onmessage = e => {
  const m = JSON.parse(e.data);
  if (m.id) return waiting.get(m.id)?.(m.result ?? m.error);
  if (m.method === 'Network.requestWillBeSent') asked.push(m.params.request.url);
  if (m.method === 'Runtime.exceptionThrown') wrong.add((m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text).split('\n')[0]);
  if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') wrong.add(m.params.entry.text);
};
const target = (await send('Target.getTargets')).targetInfos.find(t => t.type === 'page').targetId;
session = (await send('Target.attachToTarget', { targetId: target, flatten: true })).sessionId;
for (const domain of ['Page', 'Network', 'Runtime', 'Log']) await send(`${domain}.enable`);

const ask = async expression => (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true, userGesture: true })).result?.value;
const shot = async name => writeFileSync(`${folder}/${name}.png`, Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64'));
const start = performance.now(), passed = () => `${((performance.now() - start) / 1000).toFixed(1)} s after the visitor came`;
const until = async (what, seconds) => { for (const end = performance.now() + seconds * 1000; performance.now() < end; await sleep(100)) if (await ask(what)) return true; return false; };
const need = async (ok, what, saw) => {                        // without this one the others make no sense
  if (check(ok, what, saw)) return;
  await shot('wrong');
  console.log(`${await ask('state.textContent')}\n${await ask('log.textContent')}\n${[...wrong].join('\n')}`);
  await end(1);
};
const mouse = async (type, x, y) => {                          // x and y: 0 to 1, of the monitor
  const r = JSON.parse(await ask('JSON.stringify(document.getElementById("screen").getBoundingClientRect())'));
  await send('Input.dispatchMouseEvent', { type, x: r.x + x * r.width, y: r.y + y * r.height, button: type === 'mouseMoved' ? 'none' : 'left', clickCount: 1 });
};
const click = async (x, y) => { for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await mouse(type, x, y); };
const type = async letters => {                                // all at once: nobody waits for the Pi between two keys
  const all = [];
  for (const c of letters) for (const type of ['keyDown', 'keyUp']) all.push(send('Input.dispatchKeyEvent', { type, code: c === ' ' ? 'Space' : 'Key' + c.toUpperCase(), key: c }));
  await Promise.all(all);
};
const colours = `new Set(new Uint32Array(document.getElementById('screen').getContext('2d').getImageData(0, 0, 1280, 720).data.buffer)).size`;
const remote = `(() => {                                       // how much of the monitor is, to the pixel, the screen of the demo computer
  const pi = new Uint32Array(document.getElementById('screen').getContext('2d').getImageData(0, 0, 1280, 720).data.buffer);
  const demo = cable.demo.desktop.pixels({ x: 0, y: 0, w: 1280, h: 720 });
  let same = 0;
  for (let i = 0; i < pi.length; i++) same += !((pi[i] ^ demo[i]) & 0xffffff);
  return same / pi.length;
})()`;

async function visit() {
  await send('Page.navigate', { url });
  check(await until('crossOriginIsolated && document.readyState !== "loading" && getComputedStyle(document.getElementById("first")).backgroundImage !== "none"', 5)
    && await ask('(async () => { const i = new Image(); i.src = getComputedStyle(document.getElementById("first")).backgroundImage.slice(5, -2); await i.decode(); return i.width + "x" + i.height; })()') === '1280x720',
    'the kitten is there at once', passed());
  await shot('1-kitten');
  if (how === 'broken') check(await until('/: \\d+ MB$/.test(state.textContent)', 40), 'it says how much is there, when the server does not say how much will come', await ask('state.textContent'));
  await need(await until('document.getElementById("first").hidden && window.measured.picture', 60), 'the Pi draws its own picture', passed());
  const many = await ask(colours);
  check(many > 5000, 'and that is its desktop', `${many} colours; the kitten in ink has some hundred`);
  await shot('2-desktop');
  await need(await until('measured.ready', 120), 'it finds the demo computer and gets its picture', passed());
  check(await until('state.textContent.includes("Show it")', 10), 'the page says how to open it', await ask('state.textContent'));
  check(!await ask('measured.shown'), 'its own desktop stays until then');
  await shot('3-ready');
  let from = performance.now();
  await ask('{ const d = cable.demo.desktop, real = d.pointer; window.clicks = 0; d.pointer = (buttons, x, y) => { clicks += !!buttons; real.call(d, buttons, x, y); }; }');
  for (const _ of [1, 2]) await click(284 / 1280, 294 / 720);  // as many people do it
  await need(await until('measured.shown', 60), '"Show it" opens the screen of the demo computer', `${((performance.now() - from) / 1000).toFixed(1)} s after the click`);
  let most = 0;
  for (let i = 0; i < 100 && most < 0.97; i++) { most = Math.max(most, await ask(remote)); await sleep(100); }
  check(most >= 0.97, 'the same picture, pixel by pixel', `${(most * 100).toFixed(2)} % of the monitor; a clock and a curve go on`);
  await sleep(600);                                            // for the first half second nothing counts there
  check(await ask('clicks') === 0, 'a second click on "Show it" is not one on the demo computer', `${await ask('clicks')} came`);
  await click(0.3, 0.2);
  from = performance.now();
  await type('a');
  check(await until('cable.demo.desktop.text === "a"', 60), 'a letter gets there', `${((performance.now() - from) / 1000).toFixed(1)} s`);
  from = performance.now();
  await type(' cat in a browser');
  check(await until('cable.demo.desktop.text === "a cat in a browser"', 60), 'and 17 more, typed at once', `${((performance.now() - from) / 1000).toFixed(1)} s`);
  await sleep(3000);
  check(await ask('cable.demo.desktop.text') === 'a cat in a browser', 'no key hangs', JSON.stringify(await ask('cable.demo.desktop.text')));
  await shot('4-typed');
}

async function from_zero() {
  await send('Page.navigate', { url: `${url}?start=zero` });
  await need(await until('window.measured?.picture', 240), 'Linux draws the kitten', passed());
  await shot('zero-kitten');
  await need(await until('measured.desktop', 400), 'the desktop comes', passed());
  await shot('zero-desktop');
}

await (zero ? from_zero() : visit());
console.log(`      ${await ask('state.textContent')}`);
check(await ask('document.getElementById("off").hidden'), 'the emulator runs', await ask('JSON.stringify(measured)'));
if (how === 'broken') {
  const times = ['pi.gz', 'qemu-system-aarch64.wasm.gz', 'start.txt'].map(f => asked.filter(u => u.endsWith(`/${f}`)).length);
  check(times.join() === '4,2,2', 'a download that breaks off, gets no answer or falls silent goes on', `asked ${times.join(', ')} times`);
  await send('Page.navigate', { url });
  check(await until('state.textContent === "Loading a whole Raspberry Pi"', 2), 'the page says what it does before the server has answered', await ask('state.textContent'));
  await until('/404/.test(state.textContent)', 20);
  await sleep(5000);                                           // the emulator still comes in
  check(await ask('state.textContent') === 'This did not work: pi.gz: 404', 'when a file is gone, the page says so, and that stays', await ask('state.textContent'));
  await send('Page.navigate', { url });
  await until('/did not work/.test(state.textContent)', 20);   // the browser compiles this file while it comes in, and would only say "network error"
  check(await ask('state.textContent') === 'This did not work: qemu-system-aarch64.wasm.gz: 404', 'and it says which file, also when that is the emulator', await ask('state.textContent'));
  for (const w of wrong) if (w.startsWith('Failed to load resource')) wrong.delete(w);     // the bad day of the server, not of the page
}
const others = asked.filter(u => !u.startsWith(new URL(url).origin) && !/^(data|blob):/.test(u));
check(!others.length, 'no request to another host', others.length ? others.join(' ') : `${asked.length} requests`);
check(!wrong.size, 'no mistake in the program of the page', [...wrong].join(' | '));
console.log(bad ? `${bad} WRONG` : 'all well');
await end(bad ? 1 : 0);
