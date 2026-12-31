// Opens the page in a Chrome of its own, switches the Pi on, and writes down what happens (node 20 needs --experimental-websocket):
// node try.mjs FOLDER URL SECONDS [STEP ...]
// A step is SECOND:what, as 40:shot  50:type=hello  52:click=0.5,0.3  55:down=0.2,0.2  56:move=0.3,0.2  57:up=0.3,0.2 . It ends with a picture, the numbers and the serial log.
import { spawn } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';

const [folder, url, seconds, ...steps] = process.argv.slice(2);
mkdirSync(`${folder}/profile`, { recursive: true });
const chrome = spawn('google-chrome', ['--headless=new', `--user-data-dir=${folder}/profile`, '--remote-debugging-port=0', '--no-first-run',
  '--disable-background-networking', '--disable-gpu', '--window-size=1200,1330', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
process.on('exit', () => chrome.kill());
const address = await new Promise((yes, no) => {
  let said = '';
  chrome.stderr.on('data', d => { said += d; const m = said.match(/ws:\/\/\S+/); if (m) yes(m[0]); });
  chrome.on('exit', () => no(new Error(said)));
});
const page = (await (await fetch(`http://${new URL(address).host}/json`)).json()).find(t => t.type === 'page');
const line = new WebSocket(page.webSocketDebuggerUrl), waiting = new Map();
await new Promise(r => { line.onopen = r; });
let id = 0;
const send = (method, params = {}) => new Promise(r => { waiting.set(++id, r); line.send(JSON.stringify({ id, method, params })); });
line.onmessage = e => {
  const m = JSON.parse(e.data);
  if (m.id) waiting.get(m.id)(m.result ?? m.error);
  if (m.method === 'Runtime.exceptionThrown') console.log('exception:', m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
  if (m.method === 'Runtime.consoleAPICalled' && m.params.type !== 'log') console.log(`${m.params.type}:`, ...m.params.args.map(a => a.value ?? a.description));
  if (m.method === 'Network.requestWillBeSent' && !m.params.request.url.startsWith(new URL(url).origin) && !/^(data|blob):/.test(m.params.request.url)) console.log('OUTSIDE:', m.params.request.url);
};
const ask = async expression => (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true })).result?.value;
const shot = async name => {
  const { data } = await send('Page.captureScreenshot', { format: 'png' });
  writeFileSync(`${folder}/${name}.png`, Buffer.from(data, 'base64'));
};
const place = async at => {
  const [x, y] = at.split(',').map(Number), r = JSON.parse(await ask('JSON.stringify(document.getElementById("screen").getBoundingClientRect())'));
  return { x: r.x + x * r.width, y: r.y + y * r.height };
};
const does = {
  shot: () => {},
  move: async at => send('Input.dispatchMouseEvent', { type: 'mouseMoved', ...await place(at) }),
  down: async at => send('Input.dispatchMouseEvent', { type: 'mousePressed', ...await place(at), button: 'left', clickCount: 1 }),
  up: async at => send('Input.dispatchMouseEvent', { type: 'mouseReleased', ...await place(at), button: 'left', clickCount: 1 }),
  click: async at => { await does.move(at); await does.down(at); await does.up(at); },
  type: async text => {
    for (const c of text) {
      const code = c === ' ' ? 'Space' : 'Key' + c.toUpperCase();
      for (const type of ['keyDown', 'keyUp']) { await send('Input.dispatchKeyEvent', { type, code, key: c }); await new Promise(r => setTimeout(r, 60)); }
    }
  },
};
for (const domain of ['Runtime', 'Page', 'Network']) await send(`${domain}.enable`);
await send('Page.navigate', { url });
await new Promise(r => setTimeout(r, 1500));
await shot('before');
const start = performance.now(), passed = () => (performance.now() - start) / 1000;
await ask('document.getElementById("power").click()');
let last = '';
while (passed() < Number(seconds)) {
  await new Promise(r => setTimeout(r, 100));
  while (steps.length && passed() >= Number(steps[0].split(':')[0])) {
    const step = steps.shift(), [what, value] = step.slice(step.indexOf(':') + 1).split('=');
    await does[what](value);
    if (what === 'shot') await shot(`at-${step.split(':')[0]}`);
  }
  const now = await ask('document.getElementById("state").textContent.replace(/[0-9.]+ each/, "n each").replace(/[0-9]+ of/, "n of")');
  if (now !== last) console.log(passed().toFixed(1), last = now);
}
await shot('end');
console.log(await ask('JSON.stringify({ ...measured, frames: window.cable?.frames })'));
console.log(await ask('document.getElementById("log").textContent'));
process.exit();
