// The computer at the other end of the cable, played by the page: a small VNC server that speaks the real protocol (RFC 6143) byte for
// byte, and the desktop that it shows. The viewer cannot tell it from a computer in another room.

const ascii = s => Uint8Array.from(s, c => c.charCodeAt(0));
const be16 = n => [n >> 8 & 255, n & 255];
const be32 = n => [...be16(n >>> 16), ...be16(n)];
const get16 = (b, at) => b[at] << 8 | b[at + 1];
const get32 = (b, at) => (get16(b, at) << 16 | get16(b, at + 2)) >>> 0;

export class Demo {
  address = '192.0.2.20';                                      // for documentation: nobody has it
  desktop = new Desktop();
  #on = true;
  #session = null;

  get on() { return this.#on; }
  set on(on) {
    this.#on = on;
    if (!on) this.#session?.close(true);
  }

  accept(send, end) {
    this.#session?.close(true);
    return this.#session = new Session(this.desktop, send, end);
  }
  get watched() { return !!this.#session?.ready; }
  get updates() { return this.#session?.updates ?? 0; }

  tick() { this.#session?.update(performance.now()); }         // once for each picture of the page

  names() { return names('Demo computer', 'demo', this.address); }
}

// The answer of a computer to any mDNS question: its address, for who opens the packet, and the packet
export function names(title, hostname, address) {
  const name = (...labels) => labels.flatMap(l => [l.length, ...ascii(l)]).concat(0);
  const service = name('_rfb', '_tcp', 'local'), me = name(title, '_rfb', '_tcp', 'local'), host = name(hostname, 'local');
  const record = (who, type, data) => [...who, ...be16(type), 0, 1, ...be32(120), ...be16(data.length), ...data];
  const ip = address.split('.').map(Number);
  return Uint8Array.from([...ip, 0, 0, 0x84, 0, 0, 0, 0, 3, 0, 0, 0, 0,
    ...record(service, 12, me), ...record(me, 33, [0, 0, 0, 0, ...be16(5900), ...host]), ...record(host, 1, ip)]);
}

// ---- the VNC server

const RAW = 0, COPY = 1, ZRLE = 16;

class Session {
  ready = false;
  updates = 0;
  #parts = [];                                                 // what the viewer sent and we have not read yet
  #length = 0;
  #talk = this.#run();
  #needs;
  #wanted = null;                                              // the viewer waits for a picture: which part, and only what is new?
  #from = 0;                                                   // not before
  #open = true;
  #zlib = new Stored();

  constructor(desktop, send, end) {
    this.desktop = desktop;
    this.send = bytes => { if (this.#open) send(Uint8Array.from(bytes)); };
    this.end = end;
    this.#needs = this.#talk.next().value;
  }

  close(ours) {
    if (!this.#open) return;
    this.#open = this.ready = false;
    this.desktop.release();
    if (ours) this.end();
  }

  receive(bytes) {
    this.#parts.push(bytes);
    this.#length += bytes.length;
    while (this.#open && this.#length >= this.#needs) {
      const all = new Uint8Array(this.#length);
      let at = 0;
      for (const p of this.#parts) { all.set(p, at); at += p.length; }
      const n = this.#needs;
      this.#parts = [all.subarray(n)];
      this.#length -= n;
      const step = this.#talk.next(all.subarray(0, n));
      if (step.done) return this.close(true);
      this.#needs = step.value;
    }
  }

  *#run() {                                                    // "yield n": wait for the next n bytes. The end of it hangs up
    this.send(ascii('RFB 003.008\n'));
    const version = String.fromCharCode(...yield 12);
    if (version !== 'RFB 003.008\n') return;
    this.send([1, 1]);                                         // one kind of login: none
    if ((yield 1)[0] !== 1) return;
    this.send(be32(0));                                        // all is well
    yield 1;                                                   // may others look, too?
    const { w, h } = this.desktop, name = ascii('Demo computer');
    this.send([...be16(w), ...be16(h), 32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0, ...be32(name.length), ...name]);
    this.#from = performance.now() + 1500;                     // so that somebody can read "its first picture is on the way"
    this.ready = true;
    for (;;) {
      const kind = (yield 1)[0];
      if (kind === 0) {                                        // the pixels that it wants
        const f = (yield 19).subarray(3);
        if (f[0] !== 32 || f[2] || !f[3] || f[10] !== 16 || f[11] !== 8 || f[12]) return;                    // we can only do 0x00RRGGBB
      } else if (kind === 2) {
        const list = yield 4 * get16((yield 3), 1);
        this.kinds = new Set();
        for (let i = 0; i < list.length; i += 4) this.kinds.add(get32(list, i));
      } else if (kind === 3) {
        const m = yield 9;
        this.#wanted = { only: m[0], x: get16(m, 1), y: get16(m, 3), w: get16(m, 5), h: get16(m, 7) };
      } else if (kind === 4) {
        const m = yield 7;
        if (m[0]) this.desktop.key(get32(m, 3));
      } else if (kind === 5) {
        const m = yield 5;
        this.desktop.pointer(m[0], get16(m, 1), get16(m, 3));
      } else if (kind === 6) {                                 // its clipboard
        yield get32((yield 7), 3);
      } else {
        return;
      }
    }
  }

  update(now) {
    if (!this.ready || !this.#wanted || now < this.#from) return;
    const { only, ...area } = this.#wanted, { copy, rects } = this.desktop.changes(now, !only && area, this.kinds.has(COPY));
    if (!rects.length && !copy) return;
    this.#wanted = null;
    this.updates++;
    const out = [Uint8Array.from([0, 0, ...be16(rects.length + (copy ? 1 : 0))])];
    const head = (r, kind) => Uint8Array.from([...be16(r.x), ...be16(r.y), ...be16(r.w), ...be16(r.h), ...be32(kind)]);
    if (copy) out.push(head(copy, COPY), Uint8Array.from([...be16(copy.from.x), ...be16(copy.from.y)]));
    for (const r of rects) {
      const px = this.desktop.pixels(r);
      if (r.w * r.h < 256 || !this.kinds.has(ZRLE)) {
        out.push(head(r, RAW), raw(px));
      } else {
        const data = this.#zlib.pack(zrle(px, r.w, r.h));
        out.push(head(r, ZRLE), Uint8Array.from(be32(data.length)), data);
      }
    }
    out.forEach(this.send);
  }
}

// px here: 0xffBBGGRR, as a canvas has them. VNC wants blue, green, red
function raw(px) {
  const out = new Uint32Array(px.length);
  for (let i = 0; i < px.length; i++) out[i] = px[i] & 0xff00 | px[i] >>> 16 & 0xff | (px[i] & 0xff) << 16;
  return new Uint8Array(out.buffer);
}

const room = new Uint8Array(1280 * 720 * 4 + 65536);

function zrle(px, w, h) {                                      // RFC 6143, 7.7.6: tiles of 64x64, each in the shortest way that we know
  let n = 0;
  const colour = c => { room[n++] = c >> 16; room[n++] = c >> 8; room[n++] = c; };
  const palette = [];
  for (let top = 0; top < h; top += 64) {
    for (let left = 0; left < w; left += 64) {
      const tw = Math.min(64, w - left), th = Math.min(64, h - top);
      palette.length = 0;
      let last = -1, runs = 0, few = true;
      for (let y = 0; y < th; y++) {
        for (let x = 0, at = (top + y) * w + left; x < tw; x++, at++) {
          if (px[at] === last) continue;
          last = px[at];
          runs++;
          if (few && !palette.includes(last)) few = palette.push(last) <= 16;
        }
      }
      if (few && palette.length === 1) {
        room[n++] = 1;
        colour(palette[0]);
      } else if (few) {                                        // 1, 2 or 4 bits for each pixel
        const bits = palette.length === 2 ? 1 : palette.length <= 4 ? 2 : 4;
        room[n++] = palette.length;
        palette.forEach(colour);
        for (let y = 0; y < th; y++) {
          let byte = 0, free = 8;
          for (let x = 0, at = (top + y) * w + left; x < tw; x++, at++) {
            free -= bits;
            byte |= palette.indexOf(px[at]) << free;
            if (!free) { room[n++] = byte; byte = 0; free = 8; }
          }
          if (free < 8) room[n++] = byte;
        }
      } else if (runs * 4 < tw * th * 3) {                     // each colour with its length
        room[n++] = 128;
        let run = 0;
        const flush = () => {
          colour(last);
          for (run--; run >= 255; run -= 255) room[n++] = 255;
          room[n++] = run;
        };
        last = px[top * w + left];
        for (let y = 0; y < th; y++) {
          for (let x = 0, at = (top + y) * w + left; x < tw; x++, at++) {
            if (px[at] === last) { run++; continue; }
            flush();
            last = px[at];
            run = 1;
          }
        }
        flush();
      } else {
        room[n++] = 0;
        for (let y = 0; y < th; y++) for (let x = 0, at = (top + y) * w + left; x < tw; x++, at++) colour(px[at]);
      }
    }
  }
  return room.subarray(0, n);
}

class Stored {                                                 // a zlib stream that packs nothing: we sit in the same page
  #first = true;
  pack(data) {
    const blocks = Math.ceil(data.length / 65535), out = new Uint8Array(data.length + 5 * blocks + (this.#first ? 2 : 0));
    let n = 0;
    if (this.#first) { out[n++] = 0x78; out[n++] = 1; }
    this.#first = false;
    for (let at = 0; at < data.length; at += 65535) {
      const part = data.subarray(at, at + 65535), size = part.length;
      out.set([0, size & 255, size >> 8, ~size & 255, ~size >> 8 & 255], n);
      out.set(part, n + 5);
      n += 5 + size;
    }
    return out;
  }
}

// ---- the desktop

const FONT = 'system-ui, -apple-system, "Segoe UI", Roboto, sans-serif';
const COLOURS = ['#22313f', '#e5533d', '#f0a030', '#3fa66b', '#3b82c4', '#8d5fc0'];
const BAR = 30;                                                // the height of a window's title

const NOTES = { x: 40, y: 104, w: 580, h: 250 }, PAINT = { x: 40, y: 384, w: 580, h: 300 };
const TANK = { x: 660, y: 104, w: 580, h: 290 }, CLOCK = { x: 660, y: 424, w: 250, h: 260 }, PULSE = { x: 940, y: 424, w: 300, h: 260 };
const inside = r => ({ x: r.x, y: r.y + BAR, w: r.w, h: r.h - BAR });
const SHEET = { x: PAINT.x, y: PAINT.y + BAR + 44, w: PAINT.w, h: PAINT.h - BAR - 44 };
const WAVE = { x: PULSE.x + 16, y: PULSE.y + BAR + 16, w: PULSE.w - 32, h: PULSE.h - BAR - 60 };
const contains = (r, x, y) => x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
const touch = (a, b) => a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;

function canvas(w, h) {
  const c = document.createElement('canvas');
  c.width = w;
  c.height = h;
  return c.getContext('2d', { alpha: false, willReadFrequently: true });
}

class Desktop {
  w = 1280;
  h = 720;
  text = '';
  #under = canvas(1280, 720);                                  // without the pointer
  #small = canvas(20, 29);
  #new = new Map();                                            // what has changed since the last picture, by its name
  #mouse = { x: 640, y: 60, buttons: 0 };
  #seen = { x: 640, y: 60 };                                   // where the pointer was in the last picture
  #pen = { colour: 0, width: 5, on: false };
  #heat = 0;                                                   // how busy the hands of the visitor are
  #wave = 0;                                                   // the height of the end of the curve
  #times = {};

  constructor() { this.#all(); }

  #change(name, r) {
    const old = this.#new.get(name);
    if (!old) return void this.#new.set(name, { ...r });
    const x = Math.min(old.x, r.x), y = Math.min(old.y, r.y);
    this.#new.set(name, { x, y, w: Math.max(old.x + old.w, r.x + r.w) - x, h: Math.max(old.y + old.h, r.y + r.h) - y });
  }

  // ---- what the viewer sends

  release() { this.#mouse.buttons = 0; this.#pen.on = false; }

  key(symbol) {                                                // the numbers of X11's keysyms
    const unicode = symbol >= 0x1000000 ? symbol - 0x1000000
      : (symbol >= 0x20 && symbol < 0x7f) || (symbol >= 0xa0 && symbol < 0x100) ? symbol
      : symbol >= 0xda1 && symbol <= 0xdf9 ? symbol - 0xda1 + 0xe01 : 0;                  // Thai
    if (symbol === 0xff08) this.text = [...this.text].slice(0, -1).join('');
    else if (symbol === 0xff0d || symbol === 0xff8d) this.text += '\n';
    else if (symbol >= 0xffaa && symbol <= 0xffb9) this.text += String.fromCharCode(symbol - 0xff80);         // the number pad
    else if (unicode) this.text += String.fromCodePoint(unicode);
    else return;
    this.text = this.text.slice(-400);
    this.#heat = Math.min(1, this.#heat + 0.35);
    this.#notes();
  }

  pointer(buttons, x, y) {
    const old = this.#mouse, down = buttons & ~old.buttons, pen = this.#pen;
    this.#heat = Math.min(1, this.#heat + Math.hypot(x - old.x, y - old.y) / 1500);
    this.#mouse = { x, y, buttons };
    if (down & 1) {
      const swatch = COLOURS.findIndex((_, i) => contains(this.#swatch(i), x, y));
      if (swatch >= 0) { pen.colour = swatch; this.#tools(); }
      if (contains(this.#clear, x, y)) this.#sheet();
      pen.on = contains(SHEET, x, y);
      if (pen.on) this.#line(x, y, x, y);
    } else if (pen.on && buttons & 1) {
      this.#line(old.x, old.y, x, y);
    }
    if (!(buttons & 1)) pen.on = false;
    if (down & 24) {                                           // the wheel: a thicker or a thinner pen
      pen.width = Math.max(2, Math.min(24, pen.width + (down & 8 ? 2 : -2)));
      this.#tools();
    }
  }

  // ---- what is new. "all": an area that is sent whether it is new or not

  changes(now, all, mayCopy) {
    const pulse = now - (this.#times.pulse ?? 0) >= 30, busy = this.#mouse;
    if (now - (this.#times.tank ?? 0) >= 30) { this.#times.tank = now; this.#tank(now); }
    const second = Math.floor(Date.now() / 1000), blink = Math.floor(now / 530);
    if (this.#times.second !== second) { this.#times.second = second; this.#clock(); }
    if (this.#times.blink !== blink) { this.#times.blink = blink; this.#notes(); }

    // The curve runs to the left: the viewer moves its own pixels (CopyRect) and gets only the new end. Not under the pointer
    const step = 2, from = { ...WAVE, x: WAVE.x + step, w: WAVE.w - step };
    const near = p => touch(this.#arrow(p), WAVE);
    let copy = null;
    if (pulse) {
      this.#times.pulse = now;
      this.#pulse(now, step);
      if (!all && mayCopy && !near(busy) && !near(this.#seen) && !this.#new.has('wave'))
        copy = { ...from, x: WAVE.x, from };
      this.#change('wave', copy ? { ...WAVE, x: WAVE.x + WAVE.w - step - 4, w: step + 4 } : WAVE);
    }
    if (busy.x !== this.#seen.x || busy.y !== this.#seen.y) {
      this.#change('old arrow', this.#arrow(this.#seen));
      this.#change('arrow', this.#arrow(busy));
      this.#seen = { x: busy.x, y: busy.y };
    }
    const whole = all && all.w === this.w && all.h === this.h;
    const rects = whole ? [] : [...this.#new.values()];
    this.#new.clear();
    if (all) rects.push(all);
    return { copy, rects: rects.map(r => this.#cut(r)).filter(r => r.w > 0 && r.h > 0) };
  }
  #cut(r) {
    const x = Math.max(0, Math.floor(r.x)), y = Math.max(0, Math.floor(r.y));
    return { x, y, w: Math.min(this.w, Math.ceil(r.x + r.w)) - x, h: Math.min(this.h, Math.ceil(r.y + r.h)) - y };
  }

  // The desktop with the pointer on it, which has a small canvas of its own: to draw one large canvas on another costs a copy of all of it
  pixels(r) {
    const px = new Uint32Array(this.#under.getImageData(r.x, r.y, r.w, r.h).data.buffer), a = this.#arrow(this.#seen);
    if (!touch(r, a)) return px;
    const c = this.#small;
    c.putImageData(this.#under.getImageData(a.x, a.y, a.w, a.h), 0, 0);
    c.beginPath();
    for (const [x, y] of [[0, 0], [0, 19], [4.5, 15], [8, 22.5], [11.5, 21], [8, 13.5], [14, 13.5]]) c.lineTo(3 + x, 3 + y);
    c.closePath();
    c.lineWidth = 2.5;
    c.strokeStyle = '#ffffff';
    c.stroke();
    c.fillStyle = '#111111';
    c.fill();
    const arrow = new Uint32Array(c.getImageData(0, 0, a.w, a.h).data.buffer);
    for (let y = Math.max(r.y, a.y); y < Math.min(r.y + r.h, a.y + a.h); y++)
      for (let x = Math.max(r.x, a.x); x < Math.min(r.x + r.w, a.x + a.w); x++)
        px[(y - r.y) * r.w + x - r.x] = arrow[(y - a.y) * a.w + x - a.x];
    return px;
  }
  #arrow(p) { return { x: p.x - 3, y: p.y - 3, w: 20, h: 29 }; }

  // ---- drawing

  #all() {
    const c = this.#under, sky = c.createLinearGradient(0, 0, 0, this.h);
    sky.addColorStop(0, '#1f5f6b');
    sky.addColorStop(1, '#123640');
    c.fillStyle = sky;
    c.fillRect(0, 0, this.w, this.h);
    c.fillStyle = '#ffffff';
    c.font = `600 30px ${FONT}`;
    c.fillText('Hello from the demo computer', 40, 54);
    c.fillStyle = '#c4dde1';
    c.font = `17px ${FONT}`;
    c.fillText('This desktop is played by the web page and sent to the viewer through VNC.', 40, 82);
    this.#window(NOTES, 'Notes');
    this.#window(PAINT, 'Paint');
    this.#window(TANK, 'Aquarium');
    this.#window(CLOCK, 'Clock');
    this.#window(PULSE, 'Your hands');
    c.fillStyle = '#5a6a70';
    c.font = `15px ${FONT}`;
    c.fillText('It rises when you type or move.', PULSE.x + 16, PULSE.y + PULSE.h - 18);
    c.fillStyle = '#eef4f2';
    c.fillRect(WAVE.x, WAVE.y, WAVE.w, WAVE.h);
    this.#sheet();
    this.#tools();
    this.#notes();
    this.#clock();
    this.#tank(0);
  }

  #window(r, title) {
    const c = this.#under;
    c.fillStyle = '#0c2830';
    c.fillRect(r.x + 5, r.y + 5, r.w, r.h);
    c.fillStyle = '#ffffff';
    c.fillRect(r.x, r.y, r.w, r.h);
    c.fillStyle = '#d5e4e4';
    c.fillRect(r.x, r.y, r.w, BAR);
    c.fillStyle = '#22313f';
    c.font = `600 15px ${FONT}`;
    c.fillText(title, r.x + 12, r.y + 20);
  }

  #notes() {
    const c = this.#under, r = inside(NOTES), room = r.w - 40;
    c.fillStyle = '#fffdf4';
    c.fillRect(r.x, r.y, r.w, r.h);
    c.font = `24px ${FONT}`;
    const lines = [''];
    for (const letter of this.text) {
      if (letter === '\n') { lines.push(''); continue; }
      const line = lines.at(-1);
      if (c.measureText(line + letter).width <= room) { lines[lines.length - 1] += letter; continue; }
      const blank = line.lastIndexOf(' ') + 1;                 // the last word moves to the next line
      lines[lines.length - 1] = blank ? line.slice(0, blank) : line;
      lines.push((blank ? line.slice(blank) : '') + letter);
    }
    const shown = lines.slice(-6);
    if (!this.text) {
      c.fillStyle = '#6b6f73';
      c.fillText(matchMedia('(any-pointer: coarse) and (hover: none)').matches ? 'Tap Keyboard, under the screen, to type.' : 'Click the screen and type.', r.x + 24, r.y + 40);
    }
    c.fillStyle = '#22313f';
    shown.forEach((line, i) => c.fillText(line, r.x + 20, r.y + 40 + i * 32));
    if (Math.floor(performance.now() / 530) % 2 === 0) {
      const x = r.x + 20 + c.measureText(shown.at(-1)).width;
      c.fillRect(Math.round(x) + 1, r.y + 18 + (shown.length - 1) * 32, 2, 28);
    }
    this.#change('notes', r);
  }

  #swatch(i) { return { x: PAINT.x + 14 + i * 40, y: PAINT.y + BAR + 7, w: 30, h: 30 }; }
  #clear = { x: PAINT.x + PAINT.w - 94, y: PAINT.y + BAR + 7, w: 80, h: 30 };

  #tools() {
    const c = this.#under, r = { x: PAINT.x, y: PAINT.y + BAR, w: PAINT.w, h: 43 }, pen = this.#pen;
    c.fillStyle = '#ffffff';
    c.fillRect(r.x, r.y, r.w, r.h);
    c.fillStyle = '#d5e4e4';
    c.fillRect(r.x, r.y + r.h, r.w, 1);
    COLOURS.forEach((colour, i) => {
      const s = this.#swatch(i);
      c.fillStyle = colour;
      c.fillRect(s.x, s.y, s.w, s.h);
      if (i !== pen.colour) return;
      c.strokeStyle = '#ffffff';
      c.lineWidth = 3;
      c.strokeRect(s.x + 4, s.y + 4, s.w - 8, s.h - 8);
    });
    c.fillStyle = COLOURS[pen.colour];
    c.beginPath();
    c.arc(PAINT.x + 290, r.y + 22, pen.width / 2, 0, 7);
    c.fill();
    c.fillStyle = '#5a6a70';
    c.font = `15px ${FONT}`;
    c.fillText('Wheel: size of the pen', PAINT.x + 312, r.y + 27);
    c.fillStyle = '#d5e4e4';
    c.fillRect(this.#clear.x, this.#clear.y, this.#clear.w, this.#clear.h);
    c.fillStyle = '#22313f';
    c.fillText('Clear', this.#clear.x + 22, this.#clear.y + 20);
    this.#change('tools', { ...r, h: 44 });
  }

  #sheet() {
    this.#under.fillStyle = '#ffffff';
    this.#under.fillRect(SHEET.x, SHEET.y, SHEET.w, SHEET.h);
    this.#change('pen', SHEET);
  }

  #line(x1, y1, x2, y2) {
    const c = this.#under, w = this.#pen.width;
    c.save();
    c.beginPath();
    c.rect(SHEET.x, SHEET.y, SHEET.w, SHEET.h);
    c.clip();
    c.strokeStyle = COLOURS[this.#pen.colour];
    c.lineWidth = w;
    c.lineCap = 'round';
    c.beginPath();
    c.moveTo(x1, y1);
    c.lineTo(x2 + 0.01, y2);
    c.stroke();
    c.restore();
    const x = Math.min(x1, x2) - w, y = Math.min(y1, y2) - w;
    this.#change('pen', { x, y, w: Math.abs(x1 - x2) + 2 * w, h: Math.abs(y1 - y2) + 2 * w });
  }

  #clock() {
    const c = this.#under, r = inside(CLOCK), now = new Date(), x = r.x + r.w / 2, y = r.y + 96;
    c.fillStyle = '#ffffff';
    c.fillRect(r.x, r.y, r.w, r.h);
    c.lineCap = 'round';
    const hand = (part, from, to, width, colour) => {
      const a = part * 2 * Math.PI;
      c.strokeStyle = colour;
      c.lineWidth = width;
      c.beginPath();
      c.moveTo(x + Math.sin(a) * from, y - Math.cos(a) * from);
      c.lineTo(x + Math.sin(a) * to, y - Math.cos(a) * to);
      c.stroke();
    };
    for (let i = 0; i < 12; i++) hand(i / 12, 72, 80, 3, '#9db4b8');
    const s = now.getSeconds(), m = now.getMinutes() + s / 60, h = now.getHours() + m / 60;
    hand(h / 12, 0, 44, 6, '#22313f');
    hand(m / 60, 0, 64, 4, '#22313f');
    hand(s / 60, 0, 70, 2, '#e5533d');
    c.fillStyle = '#22313f';
    c.font = `600 22px ${FONT}`;
    c.textAlign = 'center';
    c.fillText([now.getHours(), now.getMinutes(), s].map(n => String(n).padStart(2, '0')).join(':'), x, r.y + 214);
    c.textAlign = 'left';
    this.#change('clock', r);
  }

  #tank(now) {
    const c = this.#under, r = inside(TANK), t = now / 1000;
    c.save();
    c.beginPath();
    c.rect(r.x, r.y, r.w, r.h);
    c.clip();
    c.translate(r.x, r.y);
    c.fillStyle = '#bfe3ea';
    c.fillRect(0, 0, r.w, r.h);
    c.fillStyle = '#e8d6a8';
    c.fillRect(0, r.h - 26, r.w, 26);
    c.lineCap = 'round';
    c.strokeStyle = '#3f8f6b';
    c.lineWidth = 9;
    for (const x of [60, 84, 470, 500, 524]) {                 // plants
      c.beginPath();
      c.moveTo(x, r.h - 20);
      c.quadraticCurveTo(x + 16 * Math.sin(t + x), r.h - 70, x + 22 * Math.sin(t * 0.8 + x), r.h - 100 - x % 30);
      c.stroke();
    }
    c.fillStyle = '#ffffff';
    for (let i = 0; i < 6; i++) {                              // bubbles
      c.beginPath();
      c.arc(300 + 14 * Math.sin(t * 2 + i), r.h - 26 - (t * 46 + i * 40) % (r.h - 26), 3 + i % 3, 0, 7);
      c.fill();
    }
    const fish = [['#e5533d', 1, 62, 64], ['#f0a030', 0.72, 118, 47], ['#8d5fc0', 0.85, 170, -56], ['#3b82c4', 0.6, 38, -38]];
    for (const [colour, size, y, speed] of fish) {
      const way = r.w + 160, x = ((t * speed + y * 7) % way + way) % way - 80;
      c.save();
      c.translate(x, y + 9 * Math.sin(t * 1.7 + y));
      c.scale(speed > 0 ? size : -size, size);
      c.fillStyle = colour;
      c.beginPath();
      c.ellipse(0, 0, 40, 22, 0, 0, 7);
      c.fill();
      const tail = 9 * Math.sin(t * 9 + y);
      c.beginPath();
      c.moveTo(-32, 0);
      c.lineTo(-62, -18 + tail);
      c.lineTo(-62, 18 + tail);
      c.fill();
      c.fillStyle = '#ffffff';
      c.beginPath();
      c.arc(22, -5, 6, 0, 7);
      c.fill();
      c.fillStyle = '#111111';
      c.beginPath();
      c.arc(24, -5, 3, 0, 7);
      c.fill();
      c.restore();
    }
    c.restore();
    this.#change('tank', r);
  }

  #pulse(now, step) {
    const c = this.#under, r = WAVE;
    this.#heat *= 0.97;
    const beat = Math.sin(now / 90) * (0.06 + this.#heat * 0.8), y = r.y + r.h / 2 - beat * (r.h / 2 - 8);
    c.putImageData(c.getImageData(r.x + step, r.y, r.w - step, r.h), r.x, r.y);
    c.fillStyle = '#eef4f2';
    c.fillRect(r.x + r.w - step, r.y, step, r.h);
    c.save();
    c.beginPath();
    c.rect(r.x, r.y, r.w, r.h);
    c.clip();
    c.strokeStyle = '#e5533d';
    c.lineWidth = 3;
    c.lineCap = 'round';
    c.beginPath();
    c.moveTo(r.x + r.w - 2 - step, this.#wave || y);
    c.lineTo(r.x + r.w - 2, y);
    c.stroke();
    c.restore();
    this.#wave = y;
  }
}
