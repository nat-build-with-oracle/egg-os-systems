// The short version of test.mjs in Firefox: node test-firefox.mjs. It needs geckodriver, which gives Firefox a profile of its own
import { spawn } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const work = fileURLToPath(new URL('../../.work/', import.meta.url)), shots = work + 'viewer/shots/', port = 6494;
mkdirSync(shots, { recursive: true });
const server = spawn('python3', ['-I', '-m', 'http.server', '-b', '127.0.0.1', '-d', work + 'web-out/viewer', port], { stdio: 'ignore' });
const driver = spawn('geckodriver', ['--host', '127.0.0.1', '--port', '6495'], { stdio: 'ignore' });
const sleep = ms => new Promise(r => setTimeout(r, ms));
const ask = async (method, path, body) => {
  const r = await fetch('http://127.0.0.1:6495' + path, { method, headers: { 'Content-Type': 'application/json' }, body: body && JSON.stringify(body) });
  const { value } = await r.json();
  if (value?.error) throw Error(value.message);
  return value;
};
let id, bad = 0;
try {
  for (let i = 0; !await ask('GET', '/status').catch(() => null) && i < 100; i++) await sleep(200);
  const made = await ask('POST', '/session', { capabilities: { alwaysMatch: { 'moz:firefoxOptions': { args: ['-headless', '--width=1280', '--height=1100'] } } } });
  id = `/session/${made.sessionId}`;
  console.log(`     ${made.capabilities.browserName} ${made.capabilities.browserVersion}`);
  const run = script => ask('POST', id + '/execute/sync', { script: `return ${script}`, args: [] });
  const until = async text => {
    for (let i = 0; i < 300; i++, await sleep(100)) if ((await run(`document.getElementById('log').textContent`)).includes(text)) return;
    throw Error(`"${text}" never came:\n` + await run(`document.getElementById('log').textContent`));
  };
  const shot = async name => writeFileSync(`${shots}firefox-${name}.png`, Buffer.from(await ask('GET', id + '/screenshot'), 'base64'));
  await ask('POST', id + '/url', { url: `http://127.0.0.1:${port}/` });
  await until('Waiting for the remote screen');
  await shot('waiting');
  await until('is ready,');                                    // the desktop stays until somebody asks for the picture
  await run(`document.getElementById('desk').click()`);
  await until('PICTURE on the screen');
  await sleep(600);                                            // what goes down in the first half second does not count
  const screen = Object.values(await ask('POST', id + '/element', { using: 'css selector', value: '#screen' }))[0];
  await ask('POST', `${id}/element/${screen}/click`, {});
  const keys = [...'Hello from Firefox'].flatMap(c => {        // with the Shift key, as a hand does it
    const key = [{ type: 'keyDown', value: c }, { type: 'keyUp', value: c }];
    return /[A-Z]/.test(c) ? [{ type: 'keyDown', value: '\uE008' }, ...key, { type: 'keyUp', value: '\uE008' }] : key;
  });
  await ask('POST', id + '/actions', { actions: [{ type: 'key', id: 'keyboard', actions: keys }] });
  await sleep(700);
  const text = await run('catlab.demo.desktop.text');
  if (text !== 'Hello from Firefox') bad = 1;
  console.log(bad ? 'BAD ' : 'ok  ', 'typing arrives', JSON.stringify(text));
  const u = await run('catlab.demo.updates');
  await sleep(5000);
  console.log(`     ${((await run('catlab.demo.updates') - u) / 5).toFixed(1)} new pictures/s from the server`);
  await shot('picture');
} catch (e) {
  bad = 1;
  console.log('BAD ', e.message);
}
if (id) await ask('DELETE', id).catch(() => { });
driver.kill();
server.kill();
process.exit(bad);
