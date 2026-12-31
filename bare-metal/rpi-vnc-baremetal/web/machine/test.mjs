// Checks the page in a headless Chrome, and says what it saw (node 20 needs --experimental-websocket):
// node test.mjs FOLDER URL [size crash error memory desk touch time run]
// node test.mjs FOLDER URL plain           with "serve.py ... plain" at that address
// node test.mjs FOLDER URL broken          with "serve.py ... broken" at that address, started for this one test: it counts
// Pictures go to FOLDER. "run" takes some minutes: it types faster than the Pi reads, and leaves the page in the background for a while.
import { spawn } from 'node:child_process';
import { mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';

const [folder, url, ...only] = process.argv.slice(2);
mkdirSync(folder, { recursive: true });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let bad = 0;
const check = (ok, what, saw = '') => { if (!ok) bad++; console.log(ok ? 'ok   ' : 'WRONG', what, saw === '' ? '' : `| ${saw}`); };

async function open(at = url, { touch, before, change } = {}) {
  const chrome = spawn('google-chrome', ['--headless=new', `--user-data-dir=${mkdtempSync(`${folder}/profile-`)}`, '--remote-debugging-port=0', '--no-first-run',
    '--disable-background-networking', '--disable-gpu', '--window-size=1200,1330', 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
  process.on('exit', () => chrome.kill());
  const address = await new Promise(yes => { let said = ''; chrome.stderr.on('data', d => { const m = (said += d).match(/ws:\/\/\S+/); if (m) yes(m[0]); }); });
  const line = new WebSocket(address), waiting = new Map();
  await new Promise(r => { line.onopen = r; });
  let id = 0, session;
  const seen = new Set(), asked = [];
  let hurt = false;                                            // crash() has overwritten the emulator's memory: what the emulator itself says then is no news
  const send = (method, params = {}, sessionId = session) => new Promise(r => { waiting.set(++id, r); line.send(JSON.stringify({ id, method, params, sessionId })); });
  line.onmessage = async e => {
    const m = JSON.parse(e.data);
    if (m.id) return waiting.get(m.id)(m.result ?? m.error);
    if (m.method === 'Runtime.exceptionThrown') {              // a mistake in the program of the page, said once
      const [said, at = ''] = (m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text).split('\n');
      if (/^(Reference|Type|Syntax)Error/.test(said) && !seen.has(said) && !(hurt && at.includes('/qemu-system-aarch64.js'))) { seen.add(said); check(false, 'no mistake in the program of the page', said); }
    }
    if (m.method === 'Network.requestWillBeSent') asked.push(m.params.request.url);
    if (m.method === 'Network.requestWillBeSent' && !m.params.request.url.startsWith(new URL(url).origin) && !/^(data|blob):/.test(m.params.request.url)) check(false, 'no request to another host', m.params.request.url);
    if (m.method === 'Fetch.requestPaused') {                  // the page's program, with one thing changed
      const { requestId } = m.params, { body } = await send('Fetch.getResponseBody', { requestId });
      const text = change(Buffer.from(body, 'base64').toString());
      send('Fetch.fulfillRequest', { requestId, responseCode: 200, responseHeaders: m.params.responseHeaders.filter(h => !/length/i.test(h.name)), body: Buffer.from(text).toString('base64') });
    }
  };
  const target = (await send('Target.getTargets')).targetInfos.find(t => t.type === 'page').targetId;
  session = (await send('Target.attachToTarget', { targetId: target, flatten: true })).sessionId;
  for (const domain of ['Page', 'Network', 'Runtime']) await send(`${domain}.enable`);
  if (change) await send('Fetch.enable', { patterns: [{ urlPattern: '*/machine.js', requestStage: 'Response' }] });
  if (before) await send('Page.addScriptToEvaluateOnNewDocument', { source: before });
  if (touch) {
    await send('Emulation.setDeviceMetricsOverride', { width: 820, height: 1180, deviceScaleFactor: 1, mobile: true });
    await send('Emulation.setTouchEmulationEnabled', { enabled: true });
  }
  const p = {
    send, target, asked,
    hurt: () => { hurt = true; return p.ask('pi.HEAPU8.fill(255, 1 << 20, 64 << 20)'); },
    ask: async expression => (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true, userGesture: true })).result?.value,
    state: () => p.ask('state.textContent'),
    button: () => p.ask('power.textContent + (power.disabled ? " (off)" : "")'),
    text: () => p.ask('cable.demo.desktop.text'),
    log: () => p.ask('log.textContent'),
    shot: async name => writeFileSync(`${folder}/${name}.png`, Buffer.from((await send('Page.captureScreenshot', { format: 'png' })).data, 'base64')),
    until: async (what, seconds) => { for (const end = Date.now() + seconds * 1000; Date.now() < end; await sleep(200)) if (await p.ask(what)) return true; return false; },
    mouse: async (type, x, y) => {
      const r = JSON.parse(await p.ask('JSON.stringify(document.getElementById("screen").getBoundingClientRect())'));
      await send('Input.dispatchMouseEvent', { type, x: r.x + x * r.width, y: r.y + y * r.height, button: type === 'mouseMoved' ? 'none' : 'left', clickCount: 1 });
    },
    click: async (x, y) => { for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await p.mouse(type, x, y); },
    type: async letters => {                                   // all at once: nobody waits for the page between two keys
      const all = [];
      for (const c of letters) for (const type of ['keyDown', 'keyUp']) all.push(send('Input.dispatchKeyEvent', { type, code: 'Key' + c.toUpperCase(), key: c }));
      await Promise.all(all);
    },
    arrived: async (want, what) => {                           // the text in the notes gets there within five minutes, and stays so: no key hangs
      const start = Date.now();
      let text;
      while ((text = await p.text()) !== want && Date.now() < start + 300e3) await sleep(200);
      const after = Date.now() - start;
      await sleep(5000);
      text = await p.text();
      check(text === want, what, text === want ? `within ${after} ms` : JSON.stringify(text));
    },
    show: async () => {                                        // the desktop of the Pi stays until somebody clicks on "Show it"
      check(await p.until('measured.ready && log.textContent.includes("points at a place")', 400), 'the Pi has the remote picture and a mouse');
      await sleep(5000);
      check(!await p.ask('measured.desktop'), 'its own desktop stays', await p.state());
      check(await p.until('state.textContent.includes("Show it")', 10), 'the page says how to open the remote screen', await p.state());
      await p.ask('{ const d = cable.demo.desktop, real = d.pointer; window.clicks = 0; d.pointer = (buttons, x, y) => { clicks += !!buttons; real.call(d, buttons, x, y); }; }');
      for (const _ of [1, 2]) await p.click(284 / 1280, 294 / 720);        // as many people do it
      check(await p.until('measured.desktop', 60), '"Show it" opens the remote screen');
      await sleep(600);                                        // for the first half second nothing counts there
      check(await p.ask('clicks') === 0, 'a second click on it is not one on the demo computer', `${await p.ask('clicks')} came`);
    },
    close: () => chrome.kill(),
  };
  await send('Page.navigate', { url: at });
  await sleep(1500);
  await p.until('crossOriginIsolated || state.textContent.includes("no threads")', 30);       // the page may have to load itself once more
  return p;
}

const tests = {
  async size() {
    for (const [size, good] of [['abc', false], ['0x0', false], ['641x361', false], ['4000x3000', false], ['640x360', false], ['640x400', true], ['1920x1080', true]]) {
      const p = await open(`${url}?size=${size}`);
      const ready = await p.button() === 'Power on';
      check(ready === good, `?size=${size} ${good ? 'can' : 'cannot'} be switched on`, await p.state());
      if (good) {
        await p.ask('power.click()');
        await p.until('measured.picture', 90);
        const is = await p.ask('document.getElementById("screen").width + "x" + document.getElementById("screen").height');
        check(is === size, 'the Pi has a picture of that size', `${is} after ${await p.ask('measured.picture')} ms`);
      }
      p.close();
    }
  },

  async error() {                                              // QEMU does not like its command line, and ends
    const p = await open(url, { change: s => s.replace('bcm2835-fb.xres=${w}', 'bcm2835-fb.xres=NaN') });
    await p.ask('power.click()');
    check(await p.until('state.textContent.includes("stopped")', 60), 'the page notices that QEMU has ended', await p.state());
    check(await p.button() === 'Load the page again', 'the button offers a way on', await p.button());
    await p.shot('error');
    p.close();
  },

  async crash() {                                              // in the middle of a run: its memory gets overwritten
    const p = await open();
    await p.ask('power.click()');
    await p.until('measured.picture', 90);
    await sleep(4000);
    await p.hurt();
    check(await p.until('state.textContent.includes("stopped")', 40), 'the page notices a crash', await p.state());
    await sleep(3000);
    check((await p.state()).includes('stopped'), 'and goes on saying so', await p.button());
    await p.shot('crash');
    await p.ask('power.click()');
    await sleep(3000);
    await p.ask('power.click()');
    check(await p.until('measured.picture', 90), 'after "Load the page again" it starts again', await p.state());
    p.close();
  },

  async memory() {                                             // the browser has none left for the page
    const p = await open(url, { before: 'WebAssembly.Memory = function () { throw new RangeError("could not allocate memory"); };' });
    await p.ask('power.click()');
    check(await p.until('state.textContent.includes("did not work")', 40), 'the page says that there is no memory', await p.state());
    check(await p.button() === 'Power on', 'and can be tried again', await p.button());
    p.close();
  },

  async plain() {                                              // a server that only hands out files
    const p = await open();
    check(await p.ask('crossOriginIsolated') && await p.button() === 'Power on', 'the page adds the headers itself that its server does not send', await p.state());
    await p.ask('power.click()');
    await p.show();
    await p.shot('plain');
    p.close();
    const q = await open(url, { before: 'delete Navigator.prototype.serviceWorker' });
    check(await q.button() === 'Power on (off)' && /no threads/.test(await q.state()), 'where that is not possible, the page says so', await q.state());
    q.close();
  },

  async broken() {                                             // downloads that break: what the server does is in serve.py
    const p = await open();
    await p.ask('power.click()');
    check(await p.until('/: \\d+ MB$/.test(state.textContent)', 40), 'it says how much is there, when the server does not say how much will come', await p.state());
    await p.shot('broken');
    const there = await p.until('measured.loaded', 120);
    const times = ['kernel8-rpi4.img.gz', 'qemu-system-aarch64.wasm.gz', 'vnc.txt'].map(f => p.asked.filter(u => u.endsWith(`/${f}`)).length);
    check(there && times.join() === '4,2,2', 'a download that breaks off, gets no answer or falls silent goes on', `asked ${times.join(', ')} times; ${await p.state()}`);
    check(await p.until('measured.picture', 90), 'and the Pi starts', `${await p.ask('measured.picture')} ms after the click`);
    p.close();
    const q = await open();                                    // another visitor
    await q.ask('power.click()');
    check(await q.until('state.textContent === "Loading the emulator and the kernel"', 2), 'the page says what it does before the server has answered', await q.state());
    await q.until('/404/.test(state.textContent)', 20);
    await sleep(5000);                                         // the emulator still comes in
    check(await q.state() === 'This did not work: kernel8-rpi4.img.gz: 404', 'when a file is gone, the page says so, and that stays', await q.state());
    check(await q.button() === 'Power on', 'and can be tried again', await q.button());
    await q.shot('gone');
    await q.ask('power.click()');                              // the file is there again
    check(await q.until('measured.picture', 120), 'that works, when the file is there again', await q.state());
    q.close();
  },

  async desk() {                                               // to the remote screen and back, on one connection
    const p = await open();
    await p.ask('power.click()');
    await p.show();
    await p.shot('desk-remote');
    const keys = [['ControlLeft', 'Control'], ['AltLeft', 'Alt'], ['KeyD', 'd']];
    for (const [code, key] of keys) await p.send('Input.dispatchKeyEvent', { type: 'keyDown', code, key });
    for (const [code, key] of keys.reverse()) await p.send('Input.dispatchKeyEvent', { type: 'keyUp', code, key });
    check(await p.until('log.textContent.includes("back to the desktop")', 60), 'Ctrl+Alt+D goes back');
    check(await p.until('state.textContent.includes("Show it")', 10), 'and the page says so', await p.state());
    await sleep(4000);
    await p.shot('desk-back');
    check(!(await p.log()).includes('ended after'), 'the connection stays');
    p.close();
  },

  async touch() {
    const p = await open(url, { touch: true });
    check(await p.ask('typing.offsetWidth === 0'), 'no Keyboard button while the power is off');
    await p.ask('power.click()');
    await p.show();
    await sleep(3000);
    check(await p.ask('typing.offsetWidth > 0'), 'a Keyboard button, as the demo desktop says');
    await p.shot('touch-hint');
    const at = JSON.parse(await p.ask('typing.scrollIntoView({ block: "center" }), JSON.stringify(typing.getBoundingClientRect())'));
    await p.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: [{ x: at.x + 20, y: at.y + 20 }] });
    await p.send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    await sleep(500);
    check(await p.ask('document.activeElement === soft'), 'a tap on it opens the keyboard of the device');
    for (const c of 'Meow, 7 Cats!') await p.send('Input.insertText', { text: c });
    await p.arrived('Meow, 7 Cats!', 'the text arrives');
    await p.shot('touch-typed');
    p.close();
  },

  async time() {                                               // only how long it takes
    const p = await open();
    await p.ask('power.click()');
    await p.show();
    await sleep(6000);
    check(await p.ask('measured.desktop'), 'the desktop comes', await p.ask('JSON.stringify(measured)'));
    await p.until('log.textContent.includes("points at a place")', 60);
    await p.click(0.3, 0.2);
    await sleep(3000);
    await p.type('a');
    await p.arrived('a', 'one letter');
    await p.type('thequickbrownfoxjumps');
    await p.arrived('athequickbrownfoxjumps', '21 letters at once');
    console.log(await p.state());
    console.log(await p.log());
    await p.shot('time');
    p.close();
  },

  async run() {
    const p = await open();
    // Keeps all that the page says once it has a picture, and looks at the canvas itself in the moment when the page says that there is one.
    // The first remote picture takes less than a second, and the page looks at it once a second: here the cable is a slow one until then, 200 kB a second
    await p.ask(`window.said = new Set(); window.parts = new Set();
    new MutationObserver(() => {
      if (!measured.picture) return;
      said.add(state.textContent.replace(/\\d+ of/, 'n of'));
      const part = state.textContent.match(/demo computer: (\\d+) of/);
      if (part) parts.add(+part[1]);
    }).observe(state, { childList: true });
    const plug = setInterval(() => {
      if (!window.cable) return;
      clearInterval(plug);
      const real = pi._page_frame_to_pi;
      let start, sent = 0;
      pi._page_frame_to_pi = () => {
        if (measured.ready || cable.waiting < 1e5) return real();
        start ??= performance.now();
        const at = sent < (performance.now() - start) * 200 ? real() : 0;
        if (at) sent += 1514;
        return at;
      };
    }, 5);
    window.black = null; setInterval(() => {
      if (black !== null || !measured.picture) return;
      const c = document.createElement('canvas'); c.width = 64; c.height = 36;
      const x = c.getContext('2d'); x.drawImage(document.getElementById('screen'), 0, 0, 64, 36);
      black = !x.getImageData(0, 0, 64, 36).data.some((v, i) => i % 4 < 3 && v > 64);
    }, 5); power.click()`);
    // the first remote picture may come while this test still moves the mouse: so it looks at the same time
    const progress = p.until('measured.ready || /: [1-9]\\d* of/.test(state.textContent) && measured.picture', 500).then(() => p.shot('run-progress'));
    await sleep(2500);
    await p.shot('run-starting');
    await p.click(0.5, 0.5);                                   // hands on a Pi that does not listen yet
    await p.type('early');
    for (let i = 0; i < 300; i++) await p.mouse('mouseMoved', 0.2 + i / 1000, 0.5);
    check(await p.until('black !== null', 120) && await p.ask('black') === false, 'the first picture is not a black one', `${await p.ask('measured.picture')} ms after the click`);
    await p.shot('run-first');
    await p.until('measured.ready', 400);
    await progress;
    const parts = await p.ask('[...parts]');
    check(parts.length > 1, 'it tells how much of the first remote picture has come', `${parts.join(', ')} kB; ${await p.ask('[...said].join(" / ")')}`);
    await p.show();
    check(await p.ask('measured.desktop'), 'the desktop of the demo computer', `${await p.ask('measured.desktop')} ms after the click`);
    await sleep(5000);
    await p.until('log.textContent.includes("points at a place")', 60);
    let want = '';
    await p.arrived(want, 'what was typed before the Pi had a keyboard does not come later');
    await p.click(0.3, 0.2);
    for (const word of ['thequickbrownfoxjumps', 'overthelazydog', 'thequickbrownfoxjumpsoverthelazydogandawaythequickbrownfoxjumpsoverthelazydogandaway']) {
      await p.type(word);
      want += word;
      await p.arrived(want, `${word.length} letters at once`);
    }
    await p.shot('run-typed');
    // a line with 600 points, and keys behind it
    await p.click(0.137, 0.6);
    await p.ask(`(() => {
      const s = document.getElementById('screen'), r = s.getBoundingClientRect(); s.setPointerCapture = () => { };
      const e = (type, x, y) => s.dispatchEvent(new PointerEvent(type, { clientX: r.left + x * r.width, clientY: r.top + y * r.height, button: 0, pointerId: 1, bubbles: true }));
      e('pointerdown', 0.1, 0.8); for (let i = 0; i < 600; i++) e('pointermove', 0.1 + 0.25 * i / 600, 0.8 + 0.06 * Math.sin(i / 40)); e('pointerup', 0.35, 0.8); e('pointermove', 0.2, 0.95);
    })()`);
    await p.type('meow');
    want += 'meow';
    await p.arrived(want, 'keys behind 600 movements of the mouse');
    await sleep(3000);
    await p.shot('run-drawn');
    const at = (x, y) => p.ask(`[...document.getElementById('screen').getContext('2d').getImageData(${x} * 1280, ${y} * 720, 1, 1).data].slice(0, 3).join()`);
    const line = await at(0.225, 0.8), paper = await at(0.25, 0.9);
    check(line !== '255,255,255' && paper === '255,255,255', 'the line goes from where the button went down to where it came up', `colours ${line} and ${paper}`);
    // in the background
    const { targetId } = await p.send('Target.createTarget', { url: 'about:blank' }, undefined);
    await p.send('Target.activateTarget', { targetId }, undefined);
    await sleep(2000);
    const hidden = await p.ask('document.visibilityState'), frames = await p.ask('cable.frames.to');
    await sleep(120e3);
    check(hidden === 'hidden', 'the page was in the background for two minutes', `${await p.ask('cable.frames.to') - frames} frames to the Pi`);
    await p.send('Target.closeTarget', { targetId }, undefined);
    await p.send('Target.activateTarget', { targetId: p.target }, undefined);
    await sleep(1000);
    await p.click(0.3, 0.2);
    await p.type('back');
    want += 'back';
    await p.arrived(want, 'what is typed right after the return arrives');
    const log = await p.log();
    check(!log.includes('ended after'), 'the connection has held', log.split('\n').filter(l => /ended after|PICTURE/.test(l)).join(' / '));
    await p.shot('run-end');
    console.log(await p.ask('JSON.stringify(measured)'), await p.state());
    console.log(log);
    p.close();
  },
};
for (const name of only.length ? only : Object.keys(tests).filter(t => !['plain', 'broken'].includes(t))) { console.log(`-- ${name}`); await tests[name](); }
console.log(bad ? `${bad} WRONG` : 'all good');
process.exit(bad ? 1 : 0);
