// What is at the other end of the network cable: a whole network, played by the page. It gets and gives real Ethernet frames, as the
// emulated network card of the Pi makes them. A router hands out the address (DHCP), and one computer answers when the Pi looks for VNC
// servers (mDNS) and takes its connection (TCP). What that computer says and shows comes from the demo of the other page: demo.js.

const PI = [192, 0, 2, 10], ROUTER = [192, 0, 2, 1], HERE = [2, 0, 0, 0, 0, 1];                // 192.0.2.x is for documentation
const FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16;
const VNC = 5900, MDNS = 5353, SEGMENT = 1460;
const AGAIN = 8000;                                            // ms until something is sent again: a slow Pi thinks for seconds

const be16 = n => [n >> 8 & 255, n & 255];
const be32 = n => [...be16(n >>> 16), ...be16(n)];
const get16 = (b, at) => b[at] << 8 | b[at + 1];
const get32 = (b, at) => (get16(b, at) << 16 | get16(b, at + 2)) >>> 0;
const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

function sum(bytes, start, end, from = 0) {                    // the checksum of the internet
  let s = from;
  for (let i = start; i < end; i += 2) s += bytes[i] << 8 | (i + 1 < end ? bytes[i + 1] : 0);
  while (s > 0xffff) s = (s & 0xffff) + (s >>> 16);
  return s;
}

export class Cable {
  frames = { from: 0, to: 0 };                                 // for whoever wants to count
  #mac = [255, 255, 255, 255, 255, 255];
  #line = null;
  #id = 0;

  // give(frame): false when the Pi's card has no room now
  constructor(demo, give) {
    this.demo = demo;
    this.give = give;
    this.own = demo.address.split('.').map(Number);
  }

  take(f) {                                                    // a frame from the Pi
    this.frames.from++;
    this.#mac = [...f.subarray(6, 12)];
    const type = get16(f, 12);
    if (type === 0x0806 && get16(f, 20) === 1) this.#arp(f);
    if (type !== 0x0800) return;
    const head = (f[14] & 15) * 4, ip = f.subarray(14, 14 + get16(f, 16)), body = ip.subarray(head);
    const from = [...ip.subarray(12, 16)], to = [...ip.subarray(16, 20)];
    if (ip[9] === 17) this.#udp(from, to, body);
    if (ip[9] === 6 && same(to, this.own)) this.#tcp(from, body);
  }

  #frame(type, bytes) {
    const f = new Uint8Array(Math.max(60, 14 + bytes.length));
    f.set([...this.#mac, ...HERE, ...be16(type)]);
    f.set(bytes, 14);
    const sent = this.give(f);
    if (sent) this.frames.to++;
    return sent;
  }

  #packet(protocol, from, to, body, checksum) {                // "checksum": where in the body it goes
    const p = new Uint8Array(20 + body.length);
    p.set([0x45, 0, ...be16(p.length), ...be16(this.#id++), 0x40, 0, 64, protocol, 0, 0, ...from, ...to]);
    p.set(be16(~sum(p, 0, 20)), 10);
    p.set(body, 20);
    p.set(be16(~sum(p, 12, p.length, protocol + body.length)), 20 + checksum);
    return this.#frame(0x0800, p);
  }

  #arp(f) {
    const asked = [...f.subarray(38, 42)];
    if (!same(asked, this.own) && !same(asked, ROUTER)) return;
    this.#frame(0x0806, [0, 1, 8, 0, 6, 4, 0, 2, ...HERE, ...asked, ...f.subarray(22, 32)]);
  }

  // ---- UDP: an address, and names

  #udp(from, to, body) {
    const port = get16(body, 0), data = body.subarray(8, get16(body, 4));
    const answer = (who, source, target, bytes) =>
      this.#packet(17, who, target, [...be16(source), ...be16(port), ...be16(8 + bytes.length), 0, 0, ...bytes], 6);
    if (get16(body, 2) === 67) {
      const reply = this.#dhcp(data);
      if (reply) answer(ROUTER, 67, [255, 255, 255, 255], reply);
    }
    // names() puts the address of who answers in front of its packet
    if (get16(body, 2) === MDNS && this.demo.on) answer(this.own, MDNS, from, this.demo.names(data).subarray(4));
  }

  #dhcp(q) {
    let kind = 0;
    for (let i = 240; i < q.length && q[i] !== 255; i += q[i] ? 2 + q[i + 1] : 1) if (q[i] === 53) kind = q[i + 2];
    if (kind !== 1 && kind !== 3) return null;                 // "is there an address?", "I take it"
    const r = new Uint8Array(300);
    r.set([2, 1, 6, 0, ...q.subarray(4, 8), 0, 0, 0x80, 0, 0, 0, 0, 0, ...PI, ...ROUTER]);
    r.set(q.subarray(28, 44), 28);
    r.set([99, 130, 83, 99, 53, 1, kind === 1 ? 2 : 5, 54, 4, ...ROUTER, 51, 4, ...be32(86400), 1, 4, 255, 255, 255, 0,
      3, 4, ...ROUTER, 6, 4, ...ROUTER, 255], 236);
    return r;
  }

  // ---- TCP: one connection. Nothing gets lost on this cable, except when the Pi is too slow; then it is sent again

  #tcp(from, s) {
    const port = get16(s, 0), to = get16(s, 2), number = get32(s, 4), ack = get32(s, 8), flags = s[13], data = s.subarray((s[12] >> 4) * 4);
    let l = this.#line;
    if (flags & RST) {
      if (l?.port === port) this.#over();
      return;
    }
    if (flags & SYN) {
      if (to !== VNC || !this.demo.on) return void this.#segment({ to: from, port, ours: 0, next: number + 1 }, to, RST | ACK, []);
      this.#over();
      l = this.#line = { to: from, port, next: number + 1 >>> 0, first: 1, ours: 1, acked: 1, window: get16(s, 14), queue: [], length: 0, moved: 0, repeated: 0 };
      this.#segment({ ...l, ours: 0 }, VNC, SYN | ACK, [2, 4, ...be16(SEGMENT)], true);
      return;
    }
    if (!l || l.port !== port) return;
    l.window = get16(s, 14);
    const news = ack - l.acked | 0;
    if (news > 0 && news <= l.length + 1) { this.#acknowledged(l, news); l.repeated = 0; }
    else if (!data.length && !news && l.ours !== l.acked && ++l.repeated === 3) l.ours = l.acked;            // something in between got lost
    if (!l.peer) {                                             // the third step of the greeting: now the computer talks
      l.peer = this.demo.accept(bytes => { l.queue.push(bytes); l.length += bytes.length; }, () => { l.ending = true; });
    }
    if (number !== l.next) return void this.#segment(l, VNC, ACK, []);
    if (data.length || flags & FIN) {
      l.next = l.next + data.length + (flags & FIN ? 1 : 0) >>> 0;
      if (data.length) l.peer.receive(data.slice());
      this.#segment(l, VNC, ACK, []);
      if (flags & FIN) this.#over(true);
    }
    this.run();
  }

  #over(polite) {
    const l = this.#line;
    this.#line = null;
    l?.peer?.close();
    if (polite) this.#segment(l, VNC, FIN | ACK, []);
  }

  #acknowledged(l, n) {
    l.acked = l.acked + n >>> 0;
    l.moved = performance.now();
    if (l.ours - l.acked << 0 < 0) l.ours = l.acked;
    n = Math.min(n, l.length);
    l.length -= n;
    while (n) {
      const part = l.queue[0];
      if (part.length <= n) { l.queue.shift(); n -= part.length; } else { l.queue[0] = part.subarray(n); n = 0; }
    }
  }

  #segment(l, source, flags, data, options) {
    const body = new Uint8Array(20 + data.length);
    body.set([...be16(source), ...be16(l.port), ...be32(l.ours), ...be32(l.next), (options ? 20 + data.length : 20) << 2, flags, ...be16(65535), 0, 0, 0, 0]);
    body.set(data, 20);
    return this.#packet(6, this.own, l.to, body, 16);
  }

  // Sends as much as the Pi has room for
  run() {
    const l = this.#line;
    if (!l?.peer) return;
    if (l.ours !== l.acked && performance.now() - l.moved > AGAIN) { l.ours = l.acked; l.moved = performance.now(); }
    let done = l.ours - l.acked >>> 0, skip = done;
    if (!done) l.moved = performance.now();
    for (const part of l.queue) {
      if (skip >= part.length) { skip -= part.length; continue; }
      for (let at = skip; at < part.length;) {
        const n = Math.min(SEGMENT, part.length - at, l.window - done);
        if (n <= 0 || !this.#segment(l, VNC, ACK | PSH, part.subarray(at, at + n))) return;
        at += n;
        done += n;
        l.ours = l.ours + n >>> 0;
      }
      skip = 0;
    }
    if (l.ending && !l.length) this.#over(true);
  }

  get waiting() { return this.#line?.length ?? 0; }            // bytes that are still on their way
}
