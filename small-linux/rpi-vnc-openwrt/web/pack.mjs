// Makes the large files of the page small for their way to the browser: node pack.mjs OUT.gz FILE...   (one behind the other)
//
// gzip sees only 32 KB back, but the memory of a computer has the same things in places that are far apart: the picture of the monitor is in
// it five times, and parts of the SD card. So long copies are taken out before gzip, and unpack.js puts them back.
//   a packed file, before gzip: size, count, then count times (new bytes, copied bytes, where they are), then all new bytes. All numbers
//   have 32 bits. Where they are: NOWHERE for zeros
import { readFileSync, writeFileSync } from 'node:fs';
import { gzipSync, gunzipSync } from 'node:zlib';
import { Unpack } from './unpack.js';
const BLOCK = 32, LEAST = 64, BITS = 22, NOWHERE = 0xffffffff;

function pack(d) {
  const n = d.length, seen = new Int32Array(1 << BITS).fill(-1), records = [], parts = [];
  const M = 0x01000193;
  let out = 1;                                                 // M to the power of BLOCK: what a byte weighs when it leaves the block
  for (let i = 0; i < BLOCK; i++) out = Math.imul(out, M);
  const place = hash => (hash ^ hash >>> 15) >>> 0 & (1 << BITS) - 1;
  let hash = 0, fresh = 0, next = 0;                           // fresh: from here on nothing is written yet; next: the next block to remember
  const again = i => {                                         // the hash of the block that begins at i; the end of that block
    hash = 0;
    for (let k = 0; k < BLOCK && i < n; k++) hash = Math.imul(hash, M) + d[i++] | 0;
    return i - 1;
  };
  const copied = (to, length, from) => {
    records.push(to - fresh, length, from);
    parts.push(d.subarray(fresh, to));
    fresh = to + length;
  };
  for (let i = 0; i < n; i++) {
    hash = Math.imul(hash, M) + d[i] | 0;
    if (i < BLOCK - 1) continue;
    if (i >= BLOCK) hash = hash - Math.imul(out, d[i - BLOCK]) | 0;
    const at = i - BLOCK + 1, old = seen[place(hash)];
    if (at >= next) { seen[place(hash)] = at; next = at + BLOCK; }
    if (at < fresh) continue;
    if (!hash && !d[at] && !d[i]) {                            // zeros?
      let end = at;
      while (end < n && !d[end]) end++;
      if (end - at < LEAST) continue;
      copied(at, end - at, NOWHERE);
    } else {
      if (old < 0) continue;
      let from = old, to = at, length = 0;
      const room = to - from;                                  // a copy never reaches into itself
      while (length < room && to + length < n && d[from + length] === d[to + length]) length++;
      while (length < room && to > fresh && from > 0 && d[from - 1] === d[to - 1]) { from--; to--; length++; }
      if (length < LEAST) continue;
      copied(to, length, from);
    }
    if (fresh > i) {                                           // go on behind it
      i = again(fresh);
      next = Math.max(next, fresh);
    }
  }
  records.push(n - fresh, 0, 0);
  parts.push(d.subarray(fresh));
  return Buffer.concat([new Uint8Array(new Uint32Array([n, records.length / 3, ...records]).buffer), ...parts]);
}

const [out, ...files] = process.argv.slice(2);
const d = Buffer.concat(files.map(f => readFileSync(f))), packed = gzipSync(pack(d), { level: 9 }), test = new Unpack();
for (let i = 0, all = gunzipSync(packed); i < all.length; i += 65521) test.give(all.subarray(i, i + 65521));
if (Buffer.compare(d, Buffer.from(test.whole.buffer))) throw new Error(`${out}: it does not come back as it was`);
writeFileSync(out, packed);
console.log(`${out.split('/').at(-1)}: ${(packed.length / 1e6).toFixed(1)} MB`);
