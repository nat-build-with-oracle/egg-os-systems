// Switches an emulated Pi 4 on, as the page does it but with a native QEMU, and saves its whole state when it is ready: the page goes
// on from there. The network behind the cable is the one of the page, too: cable.js. Only the demo computer is not there yet.
//   node save-state.mjs QEMU FOLDER WIDTHxHEIGHT
// FOLDER has kernel8.img, tree.dtb, words.txt and card.img, and gets state, start.txt (what came out of the serial port until then) and two
// pictures: first.png with the kitten, and desktop.png.
import { spawn } from 'node:child_process';
import { connect } from 'node:net';
import { existsSync, readFileSync, unlinkSync, writeFileSync } from 'node:fs';
import { Cable } from './cable.js';
import { command, more } from './command.js';

const [qemu, folder, size] = process.argv.slice(2), state = `${folder}/state`;
const KITTEN = 'address 192.0.2.10', READY = 'on the screen: Looking for a screen to show', LIMIT = 120;   // lines on the serial port; seconds
const start = performance.now(), passed = () => ((performance.now() - start) / 1000).toFixed(1);
const sleep = ms => new Promise(r => setTimeout(r, ms));
const say = what => console.log(`${passed().padStart(6)}  ${what}`);
const sockets = { plug: `${state}.plug`, qmp: `${state}.qmp` };
for (const old of [state, ...Object.values(sockets)]) if (existsSync(old)) unlinkSync(old);

const [w, h] = size.split('x').map(Number);
const pi = spawn(qemu, [...command({ w, h, kernel: `${folder}/kernel8.img`, tree: `${folder}/tree.dtb`, card: `${folder}/card.img`,
  words: `${readFileSync(`${folder}/words.txt`, 'utf8').trim()} ${more(w, h)}` }), '-serial', 'stdio',
  '-netdev', `stream,id=wire,server=on,addr.type=unix,addr.path=${sockets.plug}`, '-netdev', 'hubport,id=plug,hubid=0,netdev=wire',
  '-qmp', `unix:${sockets.qmp},server=on,wait=off`], { stdio: ['ignore', 'pipe', 'inherit'] });
pi.on('exit', code => { say(`QEMU has ended: ${code}`); process.exit(code ?? 1); });
setTimeout(() => { say(`the desktop has not come within ${LIMIT} s`); pi.kill(); }, LIMIT * 1000).unref();

const open = async path => {
  for (;;) {
    const s = connect(path);
    if (await new Promise(r => { s.once('connect', () => r(true)); s.once('error', () => r(false)); })) return s;
    await sleep(50);
  }
};

// The cable: each frame with its length in front of it
const wire = await open(sockets.plug);
const cable = new Cable({ address: '192.0.2.20', on: false }, frame => {
  const f = Buffer.alloc(4 + frame.length);
  f.writeUInt32BE(frame.length);
  f.set(frame, 4);
  return wire.write(f) || true;
});
let rest = Buffer.alloc(0);
wire.on('data', d => {
  rest = Buffer.concat([rest, d]);
  while (rest.length >= 4 && rest.length >= 4 + rest.readUInt32BE()) {
    const n = rest.readUInt32BE(), frame = new Uint8Array(rest.subarray(4, 4 + n));
    rest = rest.subarray(4 + n);
    cable.take(frame);
  }
});

const talk = await open(sockets.qmp);
let heard = '';
const answers = [];
talk.on('data', d => {
  heard += d;
  for (let end; (end = heard.indexOf('\n')) >= 0;) {
    const m = JSON.parse(heard.slice(0, end));
    heard = heard.slice(end + 1);
    if ('return' in m || 'error' in m) answers.shift()(m);
  }
});
const ask = (execute, args) => new Promise((yes, no) => {
  answers.push(m => m.error ? no(new Error(`${execute}: ${m.error.desc}`)) : yes(m.return));
  talk.write(JSON.stringify({ execute, arguments: args }) + '\n');
});
await ask('qmp_capabilities');
const picture = name => ask('screendump', { filename: `${folder}/${name}.png`, format: 'png' });

// The serial port
let text = '';
const come = async line => { while (!text.includes(line)) await new Promise(r => pi.stdout.once('data', r)); };
pi.stdout.on('data', d => { text += d; process.stdout.write(d); });
await come(KITTEN);
await picture('first');
await come(READY);
say('that is the desktop: now its state');
await picture('desktop');
await ask('migrate-set-parameters', { 'max-bandwidth': 4e9 });
await ask('migrate', { uri: `file:${state}` });                // it is not stopped before: a machine that was saved while it stood still would not go on
for (let s; (s = await ask('query-migrate')).status !== 'completed'; await sleep(100)) if (s.status === 'failed') throw new Error(s['error-desc']);
writeFileSync(`${folder}/start.txt`, text.replace(/\r/g, ''));
say(`frames of the cable: ${JSON.stringify(cable.frames)}`);
await ask('quit').catch(() => {});
