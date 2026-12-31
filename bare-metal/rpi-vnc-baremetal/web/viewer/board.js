// The hardware around the program, as pi.cpp asks for it: clock, serial port, monitor and network port.
import { names } from './demo.js';

const CALLING = 0, OPEN = 1, REFUSED = 2, NO_ANSWER = 3, CLOSED = 4;   // as in pi.cpp

export class Board {
  shown = 0;                                                   // how often something new was put on the monitor
  #lost = performance.now();
  #last = performance.now();
  #context;
  #image;

  constructor(canvas, serial, network) {
    this.canvas = canvas;
    this.serial = serial;
    this.network = network;
    this.#context = canvas.getContext('2d', { alpha: false });
  }

  clock() { return performance.now() - this.#lost; }

  // Around each turn of the program. A page in the background gets no turns: then its clock stands still, too
  before() {
    const gap = performance.now() - this.#last;
    if (gap > 1000) this.#lost += gap;
  }
  after() { this.#last = performance.now(); }

  monitor(memory, at, w, h) {
    this.canvas.width = w;
    this.canvas.height = h;
    this.canvas.parentElement.style.setProperty('--wide', w);
    this.canvas.parentElement.style.setProperty('--high', h);
    this.#image = new ImageData(new Uint8ClampedArray(memory, at, w * h * 4), w, h);
  }
  show(x, y, w, h) {
    this.#context.putImageData(this.#image, 0, 0, x, y, w, h);
    this.shown++;
  }
}

// One cable, and at its other end one computer: the demo, or the real one behind a WebSocket (websockify)
export class Network {
  relay = '';                                                  // the address of that WebSocket; empty: the demo
  complain = () => { };                                        // tells the visitor what the program cannot know: how the WebSocket is
  #cable = true;
  #answers = [];
  #line = null;                                                // { state, input: [Uint8Array], waiting: [Uint8Array], peer }

  constructor(demo) { this.demo = demo; }

  get cable() { return this.#cable; }
  set cable(on) {                                              // what was on its way arrives when the cable is back
    this.#cable = on;
    const line = this.#line;
    if (on && line?.peer) for (const bytes of line.waiting.splice(0)) line.peer.receive(bytes);
  }

  // ---- names: mDNS. Behind the WebSocket is not the demo computer, so it has a name and an address of its own

  restart() { this.#answers = []; }                            // an answer to the program before this one is not for this one
  ask() {
    if (!this.#cable || (!this.relay && !this.demo.on)) return;
    const answers = this.#answers;
    setTimeout(() => answers.push(this.relay ? names('Your WebSocket', 'websocket', '192.0.2.30') : this.demo.names()), 300);
  }
  answer(to) {                                                 // the address of who answers, then the packet
    const packet = this.#cable && this.#answers.shift();
    if (!packet) return 0;
    to.set(packet);
    return packet.length;
  }

  // ---- one connection

  state() { return this.#line.state; }
  get busy() { return this.#line?.state === OPEN; }

  connect(address, port) {
    const line = this.#line = { state: CALLING, input: [], waiting: [], peer: null };
    const later = (ms, state) => setTimeout(() => { if (line.state === CALLING) line.state = state; }, ms);
    const deliver = bytes => line.input.push(bytes);
    const end = () => { line.state = line.state === CALLING ? REFUSED : CLOSED; };
    if (!this.#cable) return later(3000, NO_ANSWER);
    if (this.relay) return this.#call(line, deliver, end);
    if (address !== this.demo.address) return later(3000, NO_ANSWER);
    if (!this.demo.on || port !== 5900) return later(300, REFUSED);
    setTimeout(() => {
      if (line !== this.#line || line.state !== CALLING) return;
      if (!this.demo.on) return end();
      line.state = OPEN;
      line.peer = this.demo.accept(deliver, end);
    }, 900);
  }

  #call(line, deliver, end) {
    const relay = this.relay;
    let socket, came = false;
    try {
      socket = new WebSocket(relay, 'binary');
    } catch (e) {
      line.state = NO_ANSWER;
      this.complain(`The browser does not open the WebSocket ${relay}: ${e.message}`);
      return;
    }
    socket.binaryType = 'arraybuffer';
    socket.onopen = () => {
      line.state = OPEN;
      line.peer = { receive: bytes => socket.send(bytes), close: () => socket.close() };
    };
    socket.onmessage = e => { came = true; deliver(new Uint8Array(e.data)); };
    socket.onclose = () => {
      const opened = line.state !== CALLING;
      if (!opened) this.complain(`The WebSocket ${relay} did not open. Does websockify run there?`);
      else if (!came && line.state === OPEN) this.complain(`The WebSocket ${relay} opened, but no VNC server answers behind it`);
      line.state = opened ? CLOSED : NO_ANSWER;
    };
  }

  receive(to) {                                                // how much came; 0: nothing yet; -1: it is over. No room in "to": 1 for "something"
    const { input, state } = this.#line;
    if (!this.#cable) return 0;
    if (!input.length) return state === CLOSED ? -1 : 0;
    if (!to.length) return 1;
    let n = 0;
    while (input.length && n < to.length) {
      const part = input[0].subarray(0, to.length - n);
      to.set(part, n);
      n += part.length;
      if (part.length === input[0].length) input.shift();
      else input[0] = input[0].subarray(part.length);
    }
    return n;
  }
  send(bytes) {
    if (this.#cable) this.#line.peer.receive(bytes);
    else this.#line.waiting.push(bytes);
  }
  hangUp() {
    this.#line.peer?.close();
    this.#line.state = CLOSED;
  }
}
